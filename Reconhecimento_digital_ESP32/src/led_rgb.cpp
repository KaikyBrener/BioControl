
#include <Arduino.h>
#include <LittleFS.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "led_rgb.h"
#include "led_config.h"
#include "texto_util.h"

namespace {
  constexpr size_t N = static_cast<size_t>(EstadoLed::TOTAL);
  static_assert(sizeof(LED_PADRAO) / sizeof(LED_PADRAO[0]) == N,
                "led_config.h: a tabela precisa ter uma linha por EstadoLed");

  constexpr const char* ARQ_LED = "/led.cfg";
  constexpr int PWM_FREQ = 5000;
  constexpr int PWM_BITS = 8;
  constexpr uint32_t DURACAO_PREVIEW_MS = 3000;

  const int PINOS[3] = { LED_R_PIN, LED_G_PIN, LED_B_PIN };   // índice 0=R 1=G 2=B

  struct Ativo {
    uint32_t cor;
    Efeito efeito;
    uint16_t intervaloMs;
  };

  Ativo config[N];                                  // configuração vigente de cada situação
  Ativo ativo = { 0, Efeito::FIXO, 0 };             // o que está aceso agora
  EstadoLed estado = EstadoLed::REC_AGUARDANDO;

  bool ligado = true;
  uint32_t ultimaTroca = 0;
  uint32_t previewAte = 0;

  // ---- PWM (a API do ledc mudou entre as versões 2.x e 3.x do core Arduino-ESP32) ----
  void pwmIniciar() {
    for (int i = 0; i < 3; i++) {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
      ledcAttach(PINOS[i], PWM_FREQ, PWM_BITS);
#else
      ledcSetup(i, PWM_FREQ, PWM_BITS);
      ledcAttachPin(PINOS[i], i);
#endif
    }
  }

  void pwmEscrever(int i, uint8_t duty) {
    if (LED_ANODO_COMUM) duty = 255 - duty;
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcWrite(PINOS[i], duty);
#else
    ledcWrite(i, duty);
#endif
  }

  void escreverCor(uint32_t cor) {
    uint8_t r = (cor >> 16) & 0xFF;
    uint8_t g = (cor >> 8) & 0xFF;
    uint8_t b = cor & 0xFF;

    pwmEscrever(0, (r * LED_BRILHO) / 255);
    pwmEscrever(1, (g * LED_BRILHO) / 255);
    pwmEscrever(2, (b * LED_BRILHO) / 255);
  }

  void aplicar(const Ativo& a) {
    ativo = a;
    ligado = true;
    ultimaTroca = millis();
    escreverCor(a.cor);
  }

  // Reaplica o que a situação atual pede (estado TOTAL = LED apagado).
  void aplicarEstadoAtual() {
    if (estado == EstadoLed::TOTAL) {
      Ativo apagado = { 0, Efeito::FIXO, 0 };
      aplicar(apagado);
    } else {
      aplicar(config[static_cast<size_t>(estado)]);
    }
  }

  // ---- conversões de cor ----
  String corParaHex(uint32_t cor) {
    char buf[8];
    snprintf(buf, sizeof(buf), "#%06X", (unsigned)(cor & 0xFFFFFF));
    return String(buf);
  }

  // Aceita "#RRGGBB" ou "RRGGBB". false se não for exatamente 6 dígitos hexadecimais.
  bool hexParaCor(const String& texto, uint32_t& cor) {
    const char* p = texto.c_str();
    if (*p == '#') p++;
    if (strlen(p) != 6) return false;

    for (int i = 0; i < 6; i++) {
      if (!isxdigit((unsigned char)p[i])) return false;
    }

    cor = (uint32_t)strtoul(p, nullptr, 16) & 0xFFFFFF;
    return true;
  }

  int indiceDaChave(const String& chave) {
    for (size_t i = 0; i < N; i++) {
      if (chave == LED_PADRAO[i].chave) return (int)i;
    }
    return -1;
  }

  void carregarPadroes() {
    for (size_t i = 0; i < N; i++) {
      config[i].cor = LED_PADRAO[i].cor;
      config[i].efeito = LED_PADRAO[i].efeito;
      config[i].intervaloMs = LED_PADRAO[i].intervaloMs;
    }
  }

  // /led.cfg: uma linha por situação -> chave;#RRGGBB;fixo|pisca;intervalo_ms
  void carregarSalvos() {
    File f = LittleFS.open(ARQ_LED, "r");
    if (!f) return;

    while (f.available()) {
      String linha = f.readStringUntil('\n');
      String c[4];
      if (texto::csvDividir(linha, c, 4) < 4) continue;

      int i = indiceDaChave(c[0]);
      uint32_t cor;
      if (i < 0 || !hexParaCor(c[1], cor)) continue;

      config[i].cor = cor;
      config[i].efeito = (c[2] == "pisca") ? Efeito::PISCA : Efeito::FIXO;
      config[i].intervaloMs = (uint16_t)constrain((int)c[3].toInt(), 50, 5000);
    }
    f.close();
  }
}

void inicializarLED() {
  pwmIniciar();
  carregarPadroes();
  carregarSalvos();
  ledApagado();
}

void ledTesteInicial() {
  if (!LED_TESTE_NO_BOOT) return;

  const uint32_t cores[3] = { 0xFF0000, 0x00FF00, 0x0000FF };
  for (int i = 0; i < 3; i++) {
    escreverCor(cores[i]);
    delay(300);
  }
  ledApagado();
}

void ledApagado() {
  estado = EstadoLed::TOTAL;   // "nenhuma situação": LED apagado
  previewAte = 0;
  aplicarEstadoAtual();
}

void ledEstado(EstadoLed novo) {
  estado = novo;
  previewAte = 0;
  aplicar(config[static_cast<size_t>(novo)]);
}

EstadoLed ledEstadoAtual() {
  return estado;
}

void atualizarLED() {
  // Fim do teste feito pelo painel: volta ao que a situação atual pede.
  if (previewAte != 0 && (int32_t)(millis() - previewAte) >= 0) {
    previewAte = 0;
    aplicarEstadoAtual();
  }

  if (ativo.efeito != Efeito::PISCA) return;

  uint16_t intervalo = ativo.intervaloMs < 50 ? 50 : ativo.intervaloMs;

  if (millis() - ultimaTroca >= intervalo) {
    ultimaTroca = millis();
    ligado = !ligado;
    escreverCor(ligado ? ativo.cor : 0);
  }
}

String ledConfigJson() {
  String s = "[";

  for (size_t i = 0; i < N; i++) {
    if (i) s += ',';
    s += "{\"chave\":";      texto::jsonTexto(s, LED_PADRAO[i].chave);
    s += ",\"descricao\":";  texto::jsonTexto(s, LED_PADRAO[i].descricao);
    s += ",\"cor\":\"";      s += corParaHex(config[i].cor); s += '"';
    s += ",\"efeito\":\"";   s += (config[i].efeito == Efeito::PISCA ? "pisca" : "fixo"); s += '"';
    s += ",\"intervaloMs\":"; s += String(config[i].intervaloMs);
    s += '}';
  }

  s += ']';
  return s;
}

size_t ledQuantidade() {
  return N;
}

const char* ledChaveDe(size_t indice) {
  return indice < N ? LED_PADRAO[indice].chave : "";
}

bool ledValido(const String& corHex, const String& efeito) {
  uint32_t cor;
  return hexParaCor(corHex, cor) && (efeito == "fixo" || efeito == "pisca");
}

bool ledDefinir(const String& chave, const String& corHex, const String& efeito, int intervaloMs) {
  int i = indiceDaChave(chave);
  uint32_t cor;

  if (i < 0 || !hexParaCor(corHex, cor)) return false;
  if (efeito != "fixo" && efeito != "pisca") return false;

  config[i].cor = cor;
  config[i].efeito = (efeito == "pisca") ? Efeito::PISCA : Efeito::FIXO;
  config[i].intervaloMs = (uint16_t)constrain(intervaloMs, 50, 5000);
  return true;
}

bool ledSalvar() {
  File f = LittleFS.open(ARQ_LED, "w");
  if (!f) return false;

  for (size_t i = 0; i < N; i++) {
    String linha = String(LED_PADRAO[i].chave) + ";" + corParaHex(config[i].cor) + ";" +
                   (config[i].efeito == Efeito::PISCA ? "pisca" : "fixo") + ";" +
                   String(config[i].intervaloMs) + "\n";
    f.print(linha);
  }
  f.close();

  aplicarEstadoAtual();   // o novo ajuste vale já
  return true;
}

void ledRestaurarPadrao() {
  LittleFS.remove(ARQ_LED);
  carregarPadroes();
  aplicarEstadoAtual();
}

void ledPreview(const String& corHex, bool pisca, uint16_t intervaloMs) {
  Ativo teste;
  if (!hexParaCor(corHex, teste.cor)) return;

  teste.efeito = pisca ? Efeito::PISCA : Efeito::FIXO;
  teste.intervaloMs = intervaloMs;

  aplicar(teste);
  previewAte = millis() + DURACAO_PREVIEW_MS;
}
