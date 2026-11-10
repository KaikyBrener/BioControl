
#include <Arduino.h>
#include "config.h"
#include "reconhecimento.h"
#include "led_rgb.h"
#include "log_sistema.h"
#include "banco.h"
#include "sensor_leitor.h"
#include "monitor_comunicacao.h"

namespace {
  // Sem resposta do sensor por este tempo = sensor perdido (o loop tenta reconectar).
  constexpr uint32_t LIMITE_SENSOR_PERDIDO_MS = 5000;

  enum class Fase : uint8_t {
    AGUARDANDO_DEDO,        // esperando alguém encostar o dedo
    MOSTRANDO_RESULTADO,    // LED de resultado aceso (mínimo DURACAO_RESULTADO_MS)
    AGUARDANDO_RETIRADA     // só volta a ler quando o dedo sair do sensor
  };

  Fase fase = Fase::AGUARDANDO_RETIRADA;
  uint32_t inicioResultado = 0;
  uint32_t proximaAcao = 0;
  MonitorComunicacao monitor;

  bool chegouHora() { return (int32_t)(millis() - proximaAcao) >= 0; }
  void esperar(uint32_t ms) { proximaAcao = millis() + ms; }

  // true = o sensor ficou mudo e foi marcado como perdido.
  bool sensorMudo(uint8_t resposta) {
    if (!monitor.registrar(codigoComunicacao(resposta), millis(), LIMITE_SENSOR_PERDIDO_MS)) {
      return false;
    }
    sensorPerdido("sem resposta");
    return true;
  }

  void mostrarResultado(EstadoLed led) {
    ledEstado(led);
    inicioResultado = millis();
    fase = Fase::MOSTRANDO_RESULTADO;
  }

  void passoAguardandoDedo() {
    if (!chegouHora()) return;
    esperar(INTERVALO_LEITURA_MS);

    uint8_t r = finger.getImage();

    if (sensorMudo(r)) return;
    if (r != FINGERPRINT_OK) return;                  // sem dedo, ou erro passageiro

    r = finger.image2Tz();

    if (sensorMudo(r)) return;
    if (r != FINGERPRINT_OK) {
      if (!codigoComunicacao(r)) {
        logSistema("Falha ao processar a digital.");
        esperar(300);
      }
      return;
    }

    r = finger.fingerFastSearch();

    if (r == FINGERPRINT_OK) {
      const uint16_t id = finger.fingerID;
      const uint16_t confianca = finger.confidence;
      const String nome = bancoNomeDoUsuario(id);

      logSistema("DIGITAL RECONHECIDA!");
      logSistema("ID: " + String(id));
      logSistema("Confianca: " + String(confianca));
      logSistema("Pessoa: " + nome);

      // Entrada ou saída ("" = leitura repetida ou relógio sem ajuste: conta só como acesso)
      const char* presenca = bancoRegistrarPresenca(id);
      if (presenca[0]) logSistema(String("Presenca: ") + presenca);

      bancoRegistrarEvento("reconhecido", id, nome, confianca, presenca);
      mostrarResultado(String(presenca) == "saida" ? EstadoLed::REC_SAIDA : EstadoLed::REC_SUCESSO);

    } else if (r == FINGERPRINT_NOTFOUND) {
      logSistema("Digital nao cadastrada.");

      bancoRegistrarEvento("negado", 0, "", 0);
      mostrarResultado(EstadoLed::REC_NEGADO);

    } else if (!sensorMudo(r)) {
      if (!codigoComunicacao(r)) {
        logSistema("Erro na busca da digital: " + String(r));
        esperar(300);
      }
    }
  }

  void passoAguardandoRetirada() {
    if (!chegouHora()) return;
    esperar(INTERVALO_LEITURA_MS);

    uint8_t r = finger.getImage();

    if (sensorMudo(r)) return;
    if (r != FINGERPRINT_NOFINGER) return;

    fase = Fase::AGUARDANDO_DEDO;
    if (ledEstadoAtual() != EstadoLed::REC_AGUARDANDO) ledEstado(EstadoLed::REC_AGUARDANDO);
  }
}

void reconhecimentoReiniciar() {
  monitor.zerar();
  proximaAcao = millis();

  // Se um cadastro acabou de terminar, o LED de sucesso/falha fica aceso um instante.
  // Em qualquer caso, só lê de novo depois que o dedo sair (senão a digital que acabou
  // de ser cadastrada seria "reconhecida" na mesma hora).
  EstadoLed led = ledEstadoAtual();

  if (led == EstadoLed::CAD_SUCESSO || led == EstadoLed::CAD_FALHA) {
    inicioResultado = millis();
    fase = Fase::MOSTRANDO_RESULTADO;
  } else {
    fase = Fase::AGUARDANDO_RETIRADA;
    ledEstado(EstadoLed::REC_AGUARDANDO);
  }

  logSistema("Modo RECONHECIMENTO ativo.");
}

void executarReconhecimento() {
  switch (fase) {
    case Fase::AGUARDANDO_DEDO:
      passoAguardandoDedo();
      break;

    case Fase::MOSTRANDO_RESULTADO:
      if (millis() - inicioResultado >= DURACAO_RESULTADO_MS) {
        fase = Fase::AGUARDANDO_RETIRADA;
      }
      break;

    case Fase::AGUARDANDO_RETIRADA:
      passoAguardandoRetirada();
      break;
  }
}
