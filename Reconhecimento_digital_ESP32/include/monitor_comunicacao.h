
#pragma once

// Detecta quando o sensor fica tempo demais sem responder.
//
// C++ puro, sem Arduino: o tempo entra como parâmetro, então a mesma lógica roda no
// ESP32 (millis()) e nos testes no PC. A subtração sem sinal continua certa quando
// millis() estoura (a cada ~49,7 dias).

#include <stdint.h>

class MonitorComunicacao {
 public:
  void zerar() { ativo_ = false; }

  // "erro" = a chamada ao sensor falhou por falta de resposta (não é "sem dedo").
  // Retorna true quando os erros seguidos já duram pelo menos "limiteMs".
  bool registrar(bool erro, uint32_t agora, uint32_t limiteMs) {
    if (!erro) {
      ativo_ = false;
      return false;
    }

    if (!ativo_) {
      ativo_ = true;
      desde_ = agora;
      return false;
    }

    return (uint32_t)(agora - desde_) >= limiteMs;
  }

  bool emErro() const { return ativo_; }

 private:
  bool ativo_ = false;
  uint32_t desde_ = 0;
};
