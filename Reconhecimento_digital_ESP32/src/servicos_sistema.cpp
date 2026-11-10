#include "servidor_web.h"
#include "botao.h"
#include "led_rgb.h"
#include "servicos_sistema.h"
#include "operacao_cadastro.h"

// Tudo que precisa rodar a cada volta do loop(), sem bloquear.
void processarServicosSistema() {
    // Prazo do cadastro primeiro: se acabou, um pedido novo já encontra o estado certo.
    atualizarOperacao();
    processarServidorWeb();
    verificarBotao();
    atualizarLED();
}
