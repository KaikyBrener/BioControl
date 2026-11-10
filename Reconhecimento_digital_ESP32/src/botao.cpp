
#include <Arduino.h>
#include "config.h"
#include "botao.h"
#include "led_rgb.h"
#include "log_sistema.h"
#include "operacao_cadastro.h"

static bool ultimaLeitura = HIGH;
static bool estadoEstavel = HIGH;
static unsigned long ultimaMudanca = 0;

void inicializarBotao() {
  pinMode(BOTAO_PIN, INPUT_PULLUP);
}

bool verificarBotao() {
  bool leitura = digitalRead(BOTAO_PIN);

  if (leitura != ultimaLeitura) {
    ultimaMudanca = millis();
    ultimaLeitura = leitura;
  }

  if (millis() - ultimaMudanca >= 50 &&
      leitura != estadoEstavel) {

    estadoEstavel = leitura;

    if (estadoEstavel == LOW) {
      // Em reconhecimento, o botão pede um cadastro de até 30 s (como o painel).
      // Durante o cadastro ele é ignorado: a tentativa só termina por sucesso, falha,
      // prazo de 30 s ou pelo comando explícito "Cancelar cadastro" do painel.
      if (modoAtual != RECONHECIMENTO) {
        logSistema("[BOTAO] Ignorado: cadastro em andamento. Use Cancelar cadastro no painel");
        return false;
      }

      bool mudou = (solicitarCadastro("botao") == cadastro::Pedido::INICIADO);

      if (mudou) {
        logSistema("[BOTAO] Modo alterado pelo botão físico");
        Serial.println();
        Serial.println("Modo alterado para: CADASTRO");
        ledApagado();
      }

      return mudou;
    }
  }

  return false;
}
