
#pragma once

#include <Arduino.h>

// Saúde e dados do leitor biométrico.

// Testa a senha do sensor e lê capacidade e quantidade de digitais. false = não respondeu.
bool sensorConectar();

// O sensor parou de responder durante o uso: marca como indisponível, acende o LED de erro
// e registra no log e no histórico. O loop passa a tentar reconectar sozinho.
void sensorPerdido(const char* motivo);

// Chamar a cada volta do loop() enquanto o sensor estiver indisponível (tenta a cada 3 s).
void sensorTentarReconectar();

// Quantas digitais o sensor guarda agora (-1 = desconhecido).
int sensorTemplates();
void sensorAtualizarContagem();

// Classificação das respostas do sensor.
bool codigoComunicacao(uint8_t resposta);   // sem resposta / pacote inválido (sensor mudo)
