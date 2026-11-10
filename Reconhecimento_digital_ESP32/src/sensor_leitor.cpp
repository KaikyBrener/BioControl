
#include <Arduino.h>
#include "config.h"
#include "sensor_leitor.h"
#include "operacao_cadastro.h"
#include "reconhecimento.h"
#include "led_rgb.h"
#include "log_sistema.h"
#include "banco.h"
#include "manutencao.h"

namespace {
  constexpr uint32_t INTERVALO_RECONEXAO_MS = 3000;

  uint16_t capacidadeLida = 0;
  int templates = -1;
  uint32_t ultimaTentativa = 0;
}

uint16_t capacidadeSensor() {
  return capacidadeLida > 0 ? capacidadeLida : CAPACIDADE_SENSOR;
}

bool codigoComunicacao(uint8_t resposta) {
  return resposta == FINGERPRINT_PACKETRECIEVEERR ||
         resposta == FINGERPRINT_TIMEOUT ||
         resposta == FINGERPRINT_BADPACKET;
}

int sensorTemplates() {
  return templates;
}

void sensorAtualizarContagem() {
  templates = (finger.getTemplateCount() == FINGERPRINT_OK) ? (int)finger.templateCount : -1;
}

bool sensorConectar() {
  if (!finger.verifyPassword()) return false;

  // Capacidade e contagem vêm do próprio sensor (nada de número fixo no código).
  if (finger.getParameters() == FINGERPRINT_OK && finger.capacity > 0) {
    capacidadeLida = finger.capacity;
  }
  sensorAtualizarContagem();
  return true;
}

void sensorPerdido(const char* motivo) {
  if (!sensorDisponivel()) return;

  definirSensorDisponivel(false);
  ledEstado(EstadoLed::ERRO_SENSOR);
  logSistema(String("[ERRO] Leitor biometrico nao responde (") + motivo + ")");
  bancoRegistrarEvento("sensor_perdido", 0, "", 0, motivo);
  ultimaTentativa = millis();
}

void sensorTentarReconectar() {
  if (millis() - ultimaTentativa < INTERVALO_RECONEXAO_MS) return;
  ultimaTentativa = millis();

  if (!sensorConectar()) return;

  definirSensorDisponivel(true);
  logSistema("[SENSOR] Leitor biometrico conectado");
  bancoRegistrarEvento("sensor_conectado", 0, "", 0);
  reconhecimentoReiniciar();
  if (sensorTemplates() > (int)bancoTotalUsuarios()) manutencaoSincronizar();
}
