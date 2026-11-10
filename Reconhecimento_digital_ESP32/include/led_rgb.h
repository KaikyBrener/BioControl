
#pragma once

#include <Arduino.h>

// Efeito de cada situação: cor fixa ou piscando.
enum class Efeito : uint8_t { FIXO, PISCA };

// Situações em que o LED muda. Para trocar a cor/efeito de uma delas, edite
// include/led_config.h ou use a tela Configurações do painel.
// A ORDEM daqui precisa ser a mesma da tabela em led_config.h.
enum class EstadoLed : uint8_t {
  REC_AGUARDANDO,        // reconhecimento esperando um dedo
  REC_SUCESSO,           // digital reconhecida (entrada)
  REC_SAIDA,             // digital reconhecida (saída)
  REC_NEGADO,            // digital não cadastrada
  CAD_AGUARDANDO_DEDO,   // cadastro esperando o dedo
  CAD_RETIRE_DEDO,       // cadastro pedindo para retirar o dedo
  CAD_SUCESSO,           // cadastro concluído
  CAD_FALHA,             // cadastro falhou
  ERRO_SENSOR,           // leitor biométrico indisponível
  TOTAL
};

struct ConfigLed {
  const char* chave;       // nome usado na API e no arquivo salvo
  const char* descricao;   // texto mostrado no painel
  uint32_t cor;            // 0xRRGGBB
  Efeito efeito;
  uint16_t intervaloMs;    // só vale para PISCA
};

void inicializarLED();
void ledTesteInicial();              // acende R, G e B rapidamente (ver led_config.h)

void ledEstado(EstadoLed estado);    // aplica a configuração daquela situação
EstadoLed ledEstadoAtual();          // última situação pedida
void ledApagado();
void atualizarLED();                 // chamar a cada volta do loop()

// Configuração pelo painel (salva em /led.cfg; sobrevive a reinicializações)
String ledConfigJson();
size_t ledQuantidade();                          // quantas situações existem
const char* ledChaveDe(size_t indice);           // chave da situação n (0 a ledQuantidade()-1)
bool ledValido(const String& corHex, const String& efeito);   // cor "#RRGGBB" e efeito "fixo"|"pisca"
// Altera uma situação em memória. false se a chave não existe ou os valores são inválidos.
bool ledDefinir(const String& chave, const String& corHex, const String& efeito, int intervaloMs);
bool ledSalvar();
void ledRestaurarPadrao();
void ledPreview(const String& corHex, bool pisca, uint16_t intervaloMs);  // ~3 s, sem salvar
