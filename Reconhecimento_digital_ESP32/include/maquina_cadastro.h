
#pragma once

// Máquina de estados do cadastro biométrico.
//
// C++ puro, sem Arduino: o tempo entra como parâmetro. Assim a mesma lógica roda
// no ESP32 (millis()) e nos testes no PC (pio test -e native).
//
// Regras:
//  - o padrão é RECONHECIMENTO; o cadastro só começa com solicitar();
//  - uma tentativa dura no máximo PRAZO_MS e depois volta sozinha ao reconhecimento;
//  - uma segunda solicitação não reinicia o prazo nem cria outra tentativa;
//  - o cálculo do tempo usa subtração sem sinal, então continua certo quando
//    millis() estoura (a cada ~49,7 dias).

#include <stdint.h>

namespace cadastro {

// Tempo máximo de uma tentativa de cadastro.
static const uint32_t PRAZO_MS = 30000;

// Etapa do procedimento do sensor (a mesma ordem de cadastro.cpp).
enum class Etapa : uint8_t {
  PREPARANDO = 0,        // procurando um ID livre na memória do sensor
  PRIMEIRA_LEITURA = 1,  // aguardando o dedo
  RETIRAR_DEDO = 2,
  SEGUNDA_LEITURA = 3,   // aguardando o mesmo dedo de novo
  GRAVANDO = 4           // montando e gravando o modelo
};

enum class Resultado : uint8_t {
  NENHUM = 0,   // ainda não houve tentativa desde que o ESP32 ligou
  SUCESSO,
  FALHA,
  EXPIRADO,
  CANCELADO
};

enum class Pedido : uint8_t {
  INICIADO = 0,
  EM_ANDAMENTO,         // já existe uma tentativa; nada foi alterado
  SENSOR_INDISPONIVEL
};

class Maquina {
 public:
  // Pede um cadastro. Só inicia se não houver outro em andamento e o sensor estiver ok.
  Pedido solicitar(uint32_t agora, bool sensorOk) {
    if (ativo_) return Pedido::EM_ANDAMENTO;       // não mexe no prazo
    if (!sensorOk) return Pedido::SENSOR_INDISPONIVEL;
    ativo_ = true;
    inicio_ = agora;
    etapa_ = Etapa::PREPARANDO;
    resultado_ = Resultado::NENHUM;
    motivo_ = "";
    id_ = 0;
    tentativa_++;
    return Pedido::INICIADO;
  }

  // Deve ser chamada com frequência. Retorna true uma única vez, quando o prazo acaba.
  bool atualizar(uint32_t agora) {
    if (!ativo_) return false;
    if (!prazoVencido(agora)) return false;
    encerrar(Resultado::EXPIRADO, agora, "tempo", 0);
    return true;
  }

  // Cancela a tentativa em andamento. Retorna false se não havia nenhuma ou se o prazo
  // já tinha vencido (nesse caso a expiração prevalece; atualizar() encerra como EXPIRADO).
  bool cancelar(uint32_t agora, const char* motivo) {
    if (!ativo_) return false;
    if (prazoVencido(agora)) return false;
    encerrar(Resultado::CANCELADO, agora, motivo, 0);
    return true;
  }

  // Registra o resultado real do sensor: só SUCESSO ou FALHA.
  // Retorna false se não havia tentativa em andamento (já terminou por cancelamento ou prazo).
  // Uma FALHA que chega depois do prazo perde para a expiração. Um SUCESSO já gravado no
  // sensor é um fato e prevalece, mesmo que o prazo tenha vencido há instantes.
  bool concluir(Resultado resultado, uint32_t agora, const char* motivo, uint16_t id) {
    if (resultado != Resultado::SUCESSO && resultado != Resultado::FALHA) return false;
    if (!ativo_) return false;
    if (resultado == Resultado::FALHA && prazoVencido(agora)) return false;
    encerrar(resultado, agora, motivo, id);
    return true;
  }

  void definirEtapa(Etapa etapa) { if (ativo_) etapa_ = etapa; }

  bool ativo() const { return ativo_; }
  // Etapa atual; depois do fim da tentativa, a última que foi alcançada.
  Etapa etapa() const { return etapa_; }
  Resultado resultado() const { return resultado_; }
  const char* motivo() const { return motivo_; }
  uint16_t idCadastrado() const { return id_; }
  uint32_t tentativa() const { return tentativa_; }

  uint32_t restanteMs(uint32_t agora) const {
    if (!ativo_) return 0;
    return prazoVencido(agora) ? 0 : PRAZO_MS - (uint32_t)(agora - inicio_);
  }

  // Tempo desde o fim da última tentativa (0 se ainda não houve nenhuma ou se há uma ativa).
  uint32_t encerradoHaMs(uint32_t agora) const {
    if (ativo_ || resultado_ == Resultado::NENHUM) return 0;
    return (uint32_t)(agora - fim_);
  }

 private:
  bool prazoVencido(uint32_t agora) const {
    return (uint32_t)(agora - inicio_) >= PRAZO_MS;
  }

  // Única porta de saída de uma tentativa: só age se ela ainda estiver ativa, então
  // cancelamento, conclusão e expiração nunca produzem dois resultados.
  void encerrar(Resultado resultado, uint32_t agora, const char* motivo, uint16_t id) {
    ativo_ = false;
    fim_ = agora;
    resultado_ = resultado;
    motivo_ = motivo ? motivo : "";
    id_ = id;
  }

  bool ativo_ = false;
  uint32_t inicio_ = 0;
  uint32_t fim_ = 0;
  Etapa etapa_ = Etapa::PREPARANDO;
  Resultado resultado_ = Resultado::NENHUM;
  const char* motivo_ = "";   // sempre um texto fixo (literal), nunca dado do usuário
  uint16_t id_ = 0;
  uint32_t tentativa_ = 0;
};

}  // namespace cadastro
