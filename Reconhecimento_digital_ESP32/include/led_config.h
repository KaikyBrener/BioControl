
#pragma once

// ============================================================
//  CONFIGURAÇÃO DOS LEDs  -  edite SÓ este arquivo
//  (incluído apenas por src/led_rgb.cpp)
//
//  Também dá para ajustar pelo painel (Configurações > LED do leitor):
//  o que for salvo lá fica em /led.cfg e vale mais que esta tabela.
//  O botão "Restaurar padrão" do painel volta para os valores daqui.
// ============================================================

#include "led_rgb.h"

// false = LED de catodo comum (pino comum no GND)
// true  = LED de anodo comum  (pino comum no 3V3)
static const bool LED_ANODO_COMUM = false;

// Brilho geral, de 0 (apagado) a 255 (máximo)
static const uint8_t LED_BRILHO = 255;

// true = ao ligar, acende vermelho, verde e azul por 300 ms cada (teste de ligação)
static const bool LED_TESTE_NO_BOOT = true;

// Cores: 0xRRGGBB   (ex.: 0xFF0000 vermelho, 0x00FF00 verde, 0x0000FF azul,
//                         0xFFB400 amarelo, 0xFFFFFF branco, 0x000000 apagado)
// Efeito: Efeito::FIXO ou Efeito::PISCA (no PISCA o intervalo é em milissegundos)
//
// A ordem das linhas precisa seguir o enum EstadoLed (led_rgb.h).
static const ConfigLed LED_PADRAO[] = {
  // chave             descrição                              cor       efeito         intervalo
  { "rec_aguardando", "Reconhecimento: aguardando o dedo",   0x0000FF, Efeito::FIXO,  0   },
  { "rec_sucesso",    "Digital reconhecida (entrada)",       0x00FF00, Efeito::FIXO,  0   },
  { "rec_saida",      "Digital reconhecida (saída)",         0x00FFFF, Efeito::FIXO,  0   },
  { "rec_negado",     "Digital NÃO cadastrada",              0xFF0000, Efeito::FIXO,  0   },
  { "cad_aguardando", "Cadastro: aguardando o dedo",         0xFFB400, Efeito::PISCA, 700 },
  { "cad_retire",     "Cadastro: retire o dedo",             0x000000, Efeito::FIXO,  0   },
  { "cad_sucesso",    "Cadastro concluído",                  0x00FF00, Efeito::FIXO,  0   },
  { "cad_falha",      "Cadastro falhou",                     0xFF0000, Efeito::FIXO,  0   },
  { "erro_sensor",    "Leitor biométrico indisponível",      0xFF0000, Efeito::PISCA, 250 },
};
