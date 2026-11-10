
#include <Arduino.h>
#include <Adafruit_Fingerprint.h>

#include "config.h"
#include "led_rgb.h"
#include "botao.h"
#include "cadastro.h"
#include "reconhecimento.h"

#include "banco.h"
#include "log_sistema.h"
#include "sensor_leitor.h"
#include "servidor_web.h"
#include "servicos_sistema.h"
#include "operacao_cadastro.h"
#include "manutencao.h"
#include "admin.h"

HardwareSerial sensorSerial(2);
Adafruit_Fingerprint finger(&sensorSerial);

// O ESP32 sempre liga em reconhecimento. O cadastro só começa por pedido explícito
// (painel ou botão) e dura no máximo 30 s; veja operacao_cadastro.h.
Modo modoAtual = RECONHECIMENTO;

// Digitais no sensor sem registro no banco (cadastradas antes do banco existir): cria as
// linhas "Sem nome" em segundo plano para elas aparecerem no painel.
void sincronizarSeFaltar() {
  if (sensorTemplates() > (int)bancoTotalUsuarios()) manutencaoSincronizar();
}

void setup() {
  Serial.begin(115200);
  logSistema("[SISTEMA] Inicializando...");
  delay(500);

  bancoIniciar();        // monta o LittleFS (pessoas, histórico e ajuste dos LEDs)
  adminIniciar();        // senha do painel
  inicializarLED();
  inicializarBotao();
  iniciarServidorWeb();

  Serial.println("Iniciando sistema biometrico...");

  ledTesteInicial();

  sensorSerial.begin(57600, SERIAL_8N1, SENSOR_RX, SENSOR_TX);
  finger.begin(57600);

  if (sensorConectar()) {
    definirSensorDisponivel(true);
    logSistema("[SENSOR] Leitor biometrico conectado");
    Serial.println("Leitor biometrico conectado.");
    Serial.println("Modo inicial: RECONHECIMENTO.");
    Serial.println("Pressione o botao para pedir um cadastro.");
    reconhecimentoReiniciar();
    sincronizarSeFaltar();
  } else {
    // Sem sensor o painel continua no ar para mostrar o estado real ("leitor indisponível")
    // e recusar pedidos de cadastro. O loop() tenta reconectar a cada 3 s.
    definirSensorDisponivel(false);
    Serial.println("ERRO: leitor biometrico nao encontrado!");
    logSistema("[ERRO] Leitor biometrico nao encontrado");
    ledEstado(EstadoLed::ERRO_SENSOR);
  }
}

void loop() {
  // Modo que o loop já tratou: serve para perceber a volta ao reconhecimento.
  static Modo modoVisto = RECONHECIMENTO;

  // Prazo do cadastro, servidor web, botão físico e LED: sempre, a cada volta.
  processarServicosSistema();

  if (!sensorDisponivel()) {
    // Um cadastro não pode continuar sem o sensor.
    if (cadastroEmAndamento()) {
      logSistema("Erro de comunicacao com o sensor.");
      concluirCadastro(cadastro::Resultado::FALHA, "sensor_comunicacao");
    }

    sensorTentarReconectar();   // ao reconectar, já reinicia o reconhecimento
    modoVisto = modoAtual;
    return;
  }

  if (modoAtual != modoVisto) {
    // O cadastro terminou (sucesso, falha, cancelamento ou prazo): o modo voltou sozinho.
    if (modoAtual == RECONHECIMENTO) reconhecimentoReiniciar();
    modoVisto = modoAtual;
  }

  // Um passo do modo atual (nenhum deles trava o loop).
  if (modoAtual == RECONHECIMENTO) {
    executarReconhecimento();
    manutencaoPasso();      // sincronizar / excluir em lote, aos poucos
  } else {
    executarCadastro();
  }
}
