
#pragma once

#include <Arduino.h>
#include <Adafruit_Fingerprint.h>

// Pinos do hardware
constexpr int SENSOR_RX = 16;
constexpr int SENSOR_TX = 17;
constexpr int BOTAO_PIN = 25;

constexpr int LED_G_PIN = 12;
constexpr int LED_B_PIN = 14;
constexpr int LED_R_PIN = 27;

// Usado só se o sensor não informar a própria capacidade (o valor real é lido do sensor
// ao ligar; veja capacidadeSensor()). tools/gerar_web.py lê esta linha para o painel.
constexpr uint16_t CAPACIDADE_SENSOR = 162;

// Tempos do sistema (ms)
constexpr uint32_t DURACAO_RESULTADO_MS = 1500;   // quanto tempo o LED de resultado fica aceso
constexpr uint32_t INTERVALO_LEITURA_MS = 30;     // intervalo entre leituras do sensor
constexpr uint32_t LIMITE_SENSOR_MUDO_MS = 3000;  // sensor sem responder por este tempo = problema

// Presença: a mesma pessoa lida de novo em menos de PRESENCA_INTERVALO_S segundos não conta.
// PRESENCA_ALTERNA = true: 1ª leitura do dia = entrada, 2ª = saída, 3ª = entrada...
//                  false: só a 1ª leitura do dia é registrada (como entrada).
constexpr uint32_t PRESENCA_INTERVALO_S = 60;
constexpr bool PRESENCA_ALTERNA = true;

// Senha do painel para editar/excluir, até a primeira troca pelo próprio painel.
#define SENHA_ADMIN_PADRAO "admin"

// Códigos de resposta do sensor que nem toda versão da biblioteca define.
#ifndef FINGERPRINT_BADLOCATION
#define FINGERPRINT_BADLOCATION 0x0B
#endif
#ifndef FINGERPRINT_BADPACKET
#define FINGERPRINT_BADPACKET 0xFE
#endif
#ifndef FINGERPRINT_TIMEOUT
#define FINGERPRINT_TIMEOUT 0xFF
#endif

enum Modo {
  RECONHECIMENTO,
  CADASTRO
};

extern Modo modoAtual;

extern HardwareSerial sensorSerial;
extern Adafruit_Fingerprint finger;

// Capacidade real do sensor (lida ao ligar) ou CAPACIDADE_SENSOR se ele não informou.
uint16_t capacidadeSensor();
