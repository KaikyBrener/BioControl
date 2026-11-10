
#include <Arduino.h>
#include "config.h"
#include "cadastro.h"
#include "led_rgb.h"
#include "log_sistema.h"
#include "operacao_cadastro.h"
#include "sensor_leitor.h"
#include "monitor_comunicacao.h"

using cadastro::Etapa;
using cadastro::Resultado;

// O cadastro é uma máquina de estados: cada chamada de executarCadastro() faz UM pequeno
// passo e retorna. Assim o servidor web, o botão, o LED e o prazo de 30 s continuam sendo
// atendidos o tempo todo.
//
//   PROCURANDO_ID -> PRIMEIRA_LEITURA -> RETIRAR_DEDO -> SEGUNDA_LEITURA -> GRAVANDO
//
// O fim da tentativa (sucesso, falha, cancelamento ou prazo) é sempre registrado por
// operacao_cadastro.cpp; quando o modo volta para RECONHECIMENTO, este arquivo para.

namespace {
  // Leituras ruins seguidas (imagem borrada, dedo mal posicionado) antes de desistir.
  constexpr uint8_t MAX_IMAGENS_RUINS = 3;

  // Pausa depois que o dedo sai, para o sensor assentar antes da segunda leitura.
  constexpr uint32_t ASSENTAR_MS = 400;

  enum class Fase : uint8_t {
    PROCURANDO_ID,
    PRIMEIRA_LEITURA,
    RETIRAR_DEDO,
    SEGUNDA_LEITURA,
    GRAVANDO
  };

  Fase fase = Fase::PROCURANDO_ID;
  uint32_t tentativaVista = 0;     // tentativa para a qual o estado abaixo foi preparado

  uint16_t ocupados = 0;           // digitais guardadas no sensor quando o cadastro começou
  bool contagemLida = false;
  uint16_t inicioBusca = 1;
  uint16_t testados = 0;
  uint16_t idNovo = 0;

  uint8_t imagensRuins = 0;
  bool precisaRetirar = false;     // imagem ruim: pede para tirar o dedo antes de tentar de novo
  bool conferirDuplicata = false;  // primeira leitura pronta, falta checar se já existe

  uint32_t proximaAcao = 0;        // "não faça nada antes deste instante" (millis)
  MonitorComunicacao monitor;

  bool chegouHora() { return (int32_t)(millis() - proximaAcao) >= 0; }
  void esperar(uint32_t ms) { proximaAcao = millis() + ms; }

  void iniciarTentativa() {
    tentativaVista = tentativaCadastro();
    fase = Fase::PROCURANDO_ID;
    ocupados = 0;
    contagemLida = false;
    testados = 0;
    idNovo = 0;
    imagensRuins = 0;
    precisaRetirar = false;
    conferirDuplicata = false;
    monitor.zerar();
    proximaAcao = millis();

    definirEtapaCadastro(Etapa::PREPARANDO);
    ledApagado();
    logSistema("Modo CADASTRO ativo.");
  }

  void falhar(const char* motivo, const String& mensagem, uint16_t id = 0) {
    logSistema(mensagem);
    ledEstado(EstadoLed::CAD_FALHA);
    concluirCadastro(Resultado::FALHA, motivo, id);
  }

  // true = o sensor ficou mudo por tempo demais e a tentativa foi encerrada.
  bool sensorMudo(uint8_t resposta) {
    if (!monitor.registrar(codigoComunicacao(resposta), millis(), LIMITE_SENSOR_MUDO_MS)) {
      return false;
    }
    falhar("sensor_comunicacao", "Erro de comunicacao com o sensor.");
    return true;
  }

  // Resultado de uma tentativa de ler o dedo.
  enum class Leitura { AGUARDANDO, PRONTA, FALHOU };

  // Lê o dedo e converte a imagem para o buffer "slot" (1 ou 2).
  Leitura lerDedo(uint8_t slot, const char* motivoFalha, const char* logFalha) {
    if (!chegouHora()) return Leitura::AGUARDANDO;
    esperar(INTERVALO_LEITURA_MS);

    uint8_t r = finger.getImage();

    if (sensorMudo(r)) return Leitura::FALHOU;
    if (codigoComunicacao(r)) return Leitura::AGUARDANDO;   // erro passageiro: tenta de novo

    if (precisaRetirar) {                                   // espera o dedo sair
      if (r == FINGERPRINT_NOFINGER) precisaRetirar = false;
      return Leitura::AGUARDANDO;
    }

    if (r == FINGERPRINT_NOFINGER) return Leitura::AGUARDANDO;

    if (r != FINGERPRINT_OK) {                              // ex.: imagem falhou
      logSistema("Erro de leitura: " + String(r));
      esperar(300);
      return Leitura::AGUARDANDO;
    }

    r = finger.image2Tz(slot);

    if (sensorMudo(r)) return Leitura::FALHOU;
    if (codigoComunicacao(r)) return Leitura::AGUARDANDO;

    if (r != FINGERPRINT_OK) {                              // imagem ruim
      if (++imagensRuins >= MAX_IMAGENS_RUINS) {
        falhar(motivoFalha, logFalha);
        return Leitura::FALHOU;
      }
      logSistema("Imagem ruim: tire o dedo e posicione de novo.");
      precisaRetirar = true;
      return Leitura::AGUARDANDO;
    }

    imagensRuins = 0;
    return Leitura::PRONTA;
  }

  void passoProcurandoId() {
    if (!chegouHora()) return;

    const uint16_t capacidade = capacidadeSensor();

    if (!contagemLida) {
      uint8_t r = finger.getTemplateCount();

      if (sensorMudo(r)) return;
      if (r != FINGERPRINT_OK) { esperar(100); return; }

      ocupados = finger.templateCount;
      contagemLida = true;

      if (ocupados >= capacidade) {
        falhar("memoria_cheia", "Memoria cheia!");
        return;
      }

      // Os IDs costumam ser sequenciais: começar logo depois do último ocupado acha
      // uma vaga na primeira consulta, em vez de varrer a memória toda.
      inicioBusca = (ocupados + 1 <= capacidade) ? ocupados + 1 : 1;
      return;
    }

    if (testados >= capacidade) {
      falhar("memoria_cheia", "Memoria cheia!");
      return;
    }

    const uint16_t id = ((inicioBusca - 1 + testados) % capacidade) + 1;
    uint8_t r = finger.loadModel(id);

    if (sensorMudo(r)) return;
    if (codigoComunicacao(r)) { esperar(100); return; }

    testados++;

    // OK = posição ocupada; BADLOCATION = fora da faixa deste sensor. As duas são puladas.
    if (r == FINGERPRINT_OK || r == FINGERPRINT_BADLOCATION) return;

    idNovo = id;
    logSistema("ID escolhido automaticamente: " + String(idNovo));
    logSistema("IDs ocupados: " + String(ocupados));
    logSistema("Vagas antes do cadastro: " + String(capacidade - ocupados));
    logSistema("Coloque o dedo para a primeira leitura.");

    ledEstado(EstadoLed::CAD_AGUARDANDO_DEDO);
    definirEtapaCadastro(Etapa::PRIMEIRA_LEITURA);
    fase = Fase::PRIMEIRA_LEITURA;
  }

  void passoPrimeiraLeitura() {
    if (!conferirDuplicata) {
      Leitura l = lerDedo(1, "primeira_leitura", "Falha na primeira leitura.");
      if (l != Leitura::PRONTA) return;
      conferirDuplicata = true;
    }

    // Esta digital já está no sensor? Cadastrar duas vezes confundiria o reconhecimento.
    uint8_t r = finger.fingerFastSearch();

    if (sensorMudo(r)) return;
    if (codigoComunicacao(r)) return;                       // tenta a conferência de novo

    if (r == FINGERPRINT_OK) {
      uint16_t existente = finger.fingerID;
      falhar("digital_ja_cadastrada",
             "Esta digital ja esta cadastrada (ID " + String(existente) + ").", existente);
      return;
    }

    conferirDuplicata = false;
    logSistema("Retire o dedo.");
    ledEstado(EstadoLed::CAD_RETIRE_DEDO);
    definirEtapaCadastro(Etapa::RETIRAR_DEDO);
    fase = Fase::RETIRAR_DEDO;
  }

  void passoRetirarDedo() {
    if (!chegouHora()) return;
    esperar(INTERVALO_LEITURA_MS);

    uint8_t r = finger.getImage();

    if (sensorMudo(r)) return;
    if (r != FINGERPRINT_NOFINGER) return;

    esperar(ASSENTAR_MS);
    logSistema("Coloque o MESMO dedo novamente.");
    ledEstado(EstadoLed::CAD_AGUARDANDO_DEDO);
    definirEtapaCadastro(Etapa::SEGUNDA_LEITURA);
    fase = Fase::SEGUNDA_LEITURA;
  }

  void passoSegundaLeitura() {
    if (lerDedo(2, "segunda_leitura", "Falha na segunda leitura.") != Leitura::PRONTA) return;

    definirEtapaCadastro(Etapa::GRAVANDO);
    fase = Fase::GRAVANDO;
    esperar(0);
  }

  void passoGravando() {
    uint8_t r = finger.createModel();

    if (sensorMudo(r)) return;
    if (codigoComunicacao(r)) return;

    if (r != FINGERPRINT_OK) {
      falhar("digitais_diferentes", "As digitais nao combinaram.");
      return;
    }

    r = finger.storeModel(idNovo);

    if (sensorMudo(r)) return;
    if (codigoComunicacao(r)) return;

    if (r != FINGERPRINT_OK) {
      falhar("erro_gravar", "Erro ao salvar a digital.");
      return;
    }

    logSistema("CADASTRO CONCLUIDO!");
    logSistema("ID cadastrado: " + String(idNovo));
    logSistema("Vagas restantes: " + String(capacidadeSensor() - ocupados - 1));

    // Sucesso: LED de sucesso e fim da tentativa (grava a pessoa e o evento).
    ledEstado(EstadoLed::CAD_SUCESSO);
    concluirCadastro(Resultado::SUCESSO, "", idNovo);
  }
}

void executarCadastro() {
  if (!cadastroEmAndamento()) return;

  if (tentativaCadastro() != tentativaVista) iniciarTentativa();

  switch (fase) {
    case Fase::PROCURANDO_ID:    passoProcurandoId();    break;
    case Fase::PRIMEIRA_LEITURA: passoPrimeiraLeitura(); break;
    case Fase::RETIRAR_DEDO:     passoRetirarDedo();     break;
    case Fase::SEGUNDA_LEITURA:  passoSegundaLeitura();  break;
    case Fase::GRAVANDO:         passoGravando();        break;
  }
}
