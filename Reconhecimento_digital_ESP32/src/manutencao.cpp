#include <Arduino.h>
#include "config.h"
#include "manutencao.h"
#include "banco.h"
#include "log_sistema.h"
#include "sensor_leitor.h"
#include "monitor_comunicacao.h"
#include "operacao_cadastro.h"

namespace {
  constexpr uint32_t PASSO_MS = 25;            // um acesso ao sensor a cada 25 ms
  constexpr uint32_t LIMITE_MUDO_MS = 3000;

  Manutencao tarefa = Manutencao::NENHUMA;
  ResultadoManutencao resultado = ResultadoManutencao::NENHUM;
  uint16_t feitos = 0, total = 0, novas = 0, achadas = 0;
  uint16_t lista[MAX_LISTA_EXCLUSAO];
  uint32_t proximo = 0;
  MonitorComunicacao monitor;

  bool chegouHora() { return (int32_t)(millis() - proximo) >= 0; }

  void iniciar(Manutencao t, uint16_t quantos) {
    tarefa = t;
    resultado = ResultadoManutencao::NENHUM;
    feitos = 0; total = quantos; novas = 0; achadas = 0;
    monitor.zerar();
    proximo = millis();
  }

  void terminar(ResultadoManutencao r) {
    const Manutencao era = tarefa;
    tarefa = Manutencao::NENHUMA;
    resultado = r;
    sensorAtualizarContagem();

    if (era == Manutencao::SINCRONIZAR) {
      if (r == ResultadoManutencao::OK) {
        logSistema("[SENSOR] Sincronizacao concluida: " + String(achadas) + " digitais, " +
                   String(novas) + " novas");
        bancoRegistrarEvento("sincronizacao", 0, "", novas, "achadas=" + String(achadas));
      } else {
        logSistema("[ERRO] Sincronizacao interrompida: o leitor nao respondeu");
      }
    } else if (era == Manutencao::EXCLUIR) {
      if (r == ResultadoManutencao::OK) logSistema("[SENSOR] Exclusao concluida: " + String(novas) + " digitais");
      else logSistema("[ERRO] Exclusao interrompida: o leitor nao respondeu");
    }
  }

  void passoSincronizar() {
    const uint16_t capacidade = capacidadeSensor();
    const uint16_t id = feitos + 1;            // o firmware usa os IDs 1..capacidade

    if (id > capacidade) { terminar(ResultadoManutencao::OK); return; }

    uint8_t r = finger.loadModel(id);

    if (monitor.registrar(codigoComunicacao(r), millis(), LIMITE_MUDO_MS)) {
      terminar(ResultadoManutencao::ERRO);
      return;
    }
    if (codigoComunicacao(r)) return;          // erro passageiro: repete o mesmo ID

    feitos++;
    if (r == FINGERPRINT_OK) {                 // posição ocupada
      achadas++;
      if (bancoGarantirUsuario(id)) novas++;
    }
    // qualquer outra resposta (vazia, fora da faixa) = nada a fazer
  }

  void passoExcluir() {
    if (feitos >= total) { terminar(ResultadoManutencao::OK); return; }

    const uint16_t id = lista[feitos];
    uint8_t r = finger.deleteModel(id);

    if (monitor.registrar(codigoComunicacao(r), millis(), LIMITE_MUDO_MS)) {
      terminar(ResultadoManutencao::ERRO);
      return;
    }
    if (codigoComunicacao(r)) return;

    feitos++;
    if (r == FINGERPRINT_OK) {
      Usuario u;
      String nome = bancoBuscarUsuario(id, u) ? u.nome : String("");
      bancoRemoverUsuario(id);
      bancoRegistrarEvento("exclusao", id, nome, 0, "lote");
      novas++;
    }
  }
}

bool manutencaoSincronizar() {
  if (tarefa != Manutencao::NENHUMA || !sensorDisponivel()) return false;
  iniciar(Manutencao::SINCRONIZAR, capacidadeSensor());
  logSistema("[SENSOR] Sincronizando digitais do leitor com o banco");
  return true;
}

bool manutencaoExcluir(const uint16_t* ids, size_t n) {
  if (tarefa != Manutencao::NENHUMA || !sensorDisponivel()) return false;
  if (n == 0 || n > MAX_LISTA_EXCLUSAO) return false;

  for (size_t i = 0; i < n; i++) lista[i] = ids[i];
  iniciar(Manutencao::EXCLUIR, (uint16_t)n);
  logSistema("[SENSOR] Excluindo " + String((unsigned)n) + " digitais");
  return true;
}

void manutencaoPasso() {
  if (tarefa == Manutencao::NENHUMA || !sensorDisponivel() || !chegouHora()) return;
  proximo = millis() + PASSO_MS;

  if (tarefa == Manutencao::SINCRONIZAR) passoSincronizar();
  else passoExcluir();
}

bool manutencaoApagarTudo() {
  if (tarefa != Manutencao::NENHUMA || !sensorDisponivel()) return false;

  if (finger.emptyDatabase() != FINGERPRINT_OK) return false;

  const uint16_t quantas = bancoTotalUsuarios();
  bancoRemoverTodosUsuarios();
  bancoRegistrarEvento("exclusao", 0, "", quantas, "todas");
  sensorAtualizarContagem();
  logSistema("[SENSOR] Todas as digitais foram apagadas do leitor");
  return true;
}

Manutencao manutencaoAtual() { return tarefa; }
uint16_t manutencaoFeitos() { return feitos; }
uint16_t manutencaoTotal() { return total; }
uint16_t manutencaoNovas() { return novas; }
ResultadoManutencao manutencaoResultado() { return resultado; }
