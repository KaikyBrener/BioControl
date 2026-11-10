
#include "operacao_cadastro.h"
#include "config.h"
#include "log_sistema.h"
#include "banco.h"
#include "sensor_leitor.h"

namespace {
  cadastro::Maquina maquina;
  bool sensorOk = false;

  // Quem está sendo cadastrado nesta tentativa (vem do formulário do painel).
  Usuario pendente;
  bool temPendente = false;

  // modoAtual sempre reflete a máquina de estados.
  void sincronizarModo() {
    modoAtual = maquina.ativo() ? CADASTRO : RECONHECIMENTO;
  }

  const char* nomeResultado(cadastro::Resultado r) {
    switch (r) {
      case cadastro::Resultado::SUCESSO:   return "sucesso";
      case cadastro::Resultado::FALHA:     return "falha";
      case cadastro::Resultado::EXPIRADO:  return "expirado";
      case cadastro::Resultado::CANCELADO: return "cancelado";
      default:                             return "nenhum";
    }
  }

  String nomePendente() {
    return temPendente ? pendente.nome : String("");
  }

  void esquecerPendente() {
    pendente = Usuario();
    temPendente = false;
  }
}

void definirSensorDisponivel(bool disponivel) { sensorOk = disponivel; }
bool sensorDisponivel() { return sensorOk; }
bool cadastroEmAndamento() { return maquina.ativo(); }
uint32_t tentativaCadastro() { return maquina.tentativa(); }

cadastro::Pedido solicitarCadastro(const char* origem, const Usuario* dados) {
  // Se o prazo da tentativa anterior já venceu, encerra ela primeiro (e registra no log).
  atualizarOperacao();

  cadastro::Pedido pedido = maquina.solicitar(millis(), sensorOk);

  switch (pedido) {
    case cadastro::Pedido::INICIADO:
      esquecerPendente();
      if (dados) {
        pendente = *dados;
        temPendente = true;
      }
      sincronizarModo();
      logSistema("[CADASTRO] Cadastro iniciado (" + String(origem) +
                 "). Prazo de " + String(cadastro::PRAZO_MS / 1000) + " s");
      break;
    case cadastro::Pedido::EM_ANDAMENTO:
      logSistema("[CADASTRO] Pedido ignorado: ja existe um cadastro em andamento");
      break;
    case cadastro::Pedido::SENSOR_INDISPONIVEL:
      logSistema("[ERRO] Cadastro recusado: leitor biometrico indisponivel");
      break;
  }

  return pedido;
}

bool cancelarCadastro(const char* origem) {
  // O prazo vencido prevalece sobre um cancelamento que chega depois dele.
  atualizarOperacao();

  if (!maquina.cancelar(millis(), origem)) {
    logSistema("[CADASTRO] Cancelamento recusado (" + String(origem) +
               "): nao ha cadastro em andamento");
    return false;
  }

  bancoRegistrarEvento("cadastro_cancelado", 0, nomePendente(), 0, origem);
  esquecerPendente();

  sincronizarModo();
  logSistema("[CADASTRO] Cadastro cancelado (" + String(origem) + "). Voltando ao reconhecimento");
  return true;
}

void concluirCadastro(cadastro::Resultado resultado, const char* motivo, uint16_t id) {
  if (!maquina.concluir(resultado, millis(), motivo, id)) {
    return;   // já tinha terminado (cancelado ou prazo esgotado)
  }

  if (resultado == cadastro::Resultado::SUCESSO) {
    // Grava a pessoa e o evento ANTES de voltar ao reconhecimento.
    Usuario u = temPendente ? pendente : Usuario();
    u.id = id;
    if (u.nome.length() == 0) u.nome = "Sem nome (ID " + String(id) + ")";
    u.criadoEm = bancoAgora();

    if (!bancoSalvarUsuario(u)) {
      logSistema("[ERRO] Digital salva no sensor, mas falhou ao gravar os dados da pessoa");
    }
    bancoRegistrarEvento("cadastro", id, u.nome, 0);
    sensorAtualizarContagem();
  } else {
    bancoRegistrarEvento("cadastro_falha", id, nomePendente(), 0, motivo);
  }

  esquecerPendente();
  sincronizarModo();

  if (resultado == cadastro::Resultado::SUCESSO) {
    logSistema("[CADASTRO] Digital cadastrada (ID " + String(id) + "). Voltando ao reconhecimento");
  } else {
    logSistema("[CADASTRO] Cadastro nao concluido (" + String(motivo) + "). Voltando ao reconhecimento");
  }
}

void definirEtapaCadastro(cadastro::Etapa etapa) {
  maquina.definirEtapa(etapa);
}

void atualizarOperacao() {
  if (!maquina.atualizar(millis())) {
    return;
  }

  bancoRegistrarEvento("cadastro_expirado", 0, nomePendente(), 0, "tempo");
  esquecerPendente();

  sincronizarModo();
  logSistema("[CADASTRO] Prazo de " + String(cadastro::PRAZO_MS / 1000) +
             " s esgotado. Voltando ao reconhecimento");
}

size_t montarStatusJson(char* destino, size_t tamanho, const char* extras) {
  const uint32_t agora = millis();
  const uint32_t restanteMs = maquina.restanteMs(agora);
  const bool temExtras = extras && extras[0];

  int n = snprintf(
    destino, tamanho,
    "{\"modo\":\"%s\","
    "\"leitor\":\"%s\","
    "\"prazoS\":%lu,"
    "\"cadastroRestanteS\":%lu,"
    "\"cadastroRestanteMs\":%lu,"
    "\"etapa\":%u,"
    "\"tentativa\":%lu,"
    "\"resultado\":\"%s\","
    "\"motivo\":\"%s\","
    "\"id\":%u,"
    "\"encerradoHaS\":%lu%s%s}",
    (modoAtual == CADASTRO) ? "Cadastro" : "Reconhecimento",
    sensorOk ? "pronto" : "indisponivel",
    (unsigned long)(cadastro::PRAZO_MS / 1000),
    (unsigned long)((restanteMs + 999) / 1000),
    (unsigned long)restanteMs,
    (unsigned)maquina.etapa(),
    (unsigned long)maquina.tentativa(),
    nomeResultado(maquina.resultado()),
    maquina.motivo(),
    (unsigned)maquina.idCadastrado(),
    (unsigned long)(maquina.encerradoHaMs(agora) / 1000),
    temExtras ? "," : "",
    temExtras ? extras : ""
  );

  if (n < 0 || (size_t)n >= tamanho) {   // não coube: melhor nada do que JSON cortado
    if (tamanho > 0) destino[0] = 0;
    return 0;
  }
  return (size_t)n;
}
