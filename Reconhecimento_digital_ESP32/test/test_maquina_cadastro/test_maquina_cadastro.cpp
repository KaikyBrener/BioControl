// Testes da máquina de estados do cadastro (rodam no PC: pio test -e native).
// Cobrem a regra de tempo e de estado. NÃO cobrem o sensor físico.
#include <unity.h>
#include <string.h>
#include "maquina_cadastro.h"

using namespace cadastro;

void setUp(void) {}
void tearDown(void) {}

void test_inicia_em_reconhecimento_sem_tentativa(void) {
  Maquina m;
  TEST_ASSERT_FALSE(m.ativo());
  TEST_ASSERT_EQUAL(Resultado::NENHUM, m.resultado());
  TEST_ASSERT_EQUAL_UINT32(0, m.tentativa());
  TEST_ASSERT_EQUAL_UINT32(0, m.restanteMs(123456));
  // Passar o tempo sem pedido nunca inicia um cadastro.
  TEST_ASSERT_FALSE(m.atualizar(10000000));
  TEST_ASSERT_FALSE(m.ativo());
}

void test_pedido_inicia_uma_unica_tentativa(void) {
  Maquina m;
  TEST_ASSERT_EQUAL(Pedido::INICIADO, m.solicitar(1000, true));
  TEST_ASSERT_TRUE(m.ativo());
  TEST_ASSERT_EQUAL_UINT32(1, m.tentativa());
  TEST_ASSERT_EQUAL_UINT32(PRAZO_MS, m.restanteMs(1000));
}

void test_pedido_repetido_nao_reinicia_prazo_nem_cria_tentativa(void) {
  Maquina m;
  m.solicitar(1000, true);
  TEST_ASSERT_EQUAL(Pedido::EM_ANDAMENTO, m.solicitar(15000, true));
  TEST_ASSERT_EQUAL(Pedido::EM_ANDAMENTO, m.solicitar(25000, true));
  TEST_ASSERT_EQUAL_UINT32(1, m.tentativa());
  // O prazo continua contado desde o primeiro pedido (t=1000).
  TEST_ASSERT_EQUAL_UINT32(PRAZO_MS - 24000, m.restanteMs(25000));
  TEST_ASSERT_TRUE(m.atualizar(1000 + PRAZO_MS));
  TEST_ASSERT_FALSE(m.ativo());
}

void test_expira_em_exatamente_30_segundos(void) {
  Maquina m;
  m.solicitar(5000, true);
  TEST_ASSERT_FALSE(m.atualizar(5000 + PRAZO_MS - 1));
  TEST_ASSERT_TRUE(m.ativo());
  TEST_ASSERT_EQUAL_UINT32(1, m.restanteMs(5000 + PRAZO_MS - 1));
  TEST_ASSERT_TRUE(m.atualizar(5000 + PRAZO_MS));
  TEST_ASSERT_FALSE(m.ativo());
  TEST_ASSERT_EQUAL(Resultado::EXPIRADO, m.resultado());
  TEST_ASSERT_EQUAL_STRING("tempo", m.motivo());
  TEST_ASSERT_EQUAL_UINT32(0, m.restanteMs(5000 + PRAZO_MS));
}

void test_expiracao_e_avisada_uma_unica_vez(void) {
  Maquina m;
  m.solicitar(0, true);
  TEST_ASSERT_TRUE(m.atualizar(PRAZO_MS));
  TEST_ASSERT_FALSE(m.atualizar(PRAZO_MS + 1));
  TEST_ASSERT_FALSE(m.atualizar(PRAZO_MS * 5));
}

void test_prazo_correto_quando_millis_estoura(void) {
  Maquina m;
  const uint32_t inicio = 0xFFFFFFFFu - 9999u;       // faltam 10 s para o contador zerar
  m.solicitar(inicio, true);
  TEST_ASSERT_EQUAL_UINT32(PRAZO_MS, m.restanteMs(inicio));
  TEST_ASSERT_FALSE(m.atualizar(inicio + 20000u));   // depois de zerar, passaram 20 s
  TEST_ASSERT_TRUE(m.ativo());
  TEST_ASSERT_EQUAL_UINT32(10000, m.restanteMs(inicio + 20000u));
  TEST_ASSERT_TRUE(m.atualizar(inicio + PRAZO_MS));  // 30 s depois, já com o contador reiniciado
  TEST_ASSERT_EQUAL(Resultado::EXPIRADO, m.resultado());
}

void test_cancelar_volta_ao_reconhecimento(void) {
  Maquina m;
  TEST_ASSERT_FALSE(m.cancelar(0, "painel"));        // sem tentativa: nada a cancelar
  m.solicitar(0, true);
  TEST_ASSERT_TRUE(m.cancelar(4000, "painel"));
  TEST_ASSERT_FALSE(m.ativo());
  TEST_ASSERT_EQUAL(Resultado::CANCELADO, m.resultado());
  TEST_ASSERT_EQUAL_STRING("painel", m.motivo());
  TEST_ASSERT_FALSE(m.cancelar(5000, "painel"));
}

void test_sucesso_do_sensor_encerra_e_guarda_o_id(void) {
  Maquina m;
  m.solicitar(0, true);
  m.definirEtapa(Etapa::GRAVANDO);
  TEST_ASSERT_TRUE(m.concluir(Resultado::SUCESSO, 12000, "", 7));
  TEST_ASSERT_FALSE(m.ativo());
  TEST_ASSERT_EQUAL(Resultado::SUCESSO, m.resultado());
  TEST_ASSERT_EQUAL_UINT16(7, m.idCadastrado());
  TEST_ASSERT_EQUAL_UINT32(3000, m.encerradoHaMs(15000));
}

void test_falha_do_sensor_encerra_com_motivo(void) {
  Maquina m;
  m.solicitar(0, true);
  TEST_ASSERT_TRUE(m.concluir(Resultado::FALHA, 8000, "digitais_diferentes", 0));
  TEST_ASSERT_EQUAL(Resultado::FALHA, m.resultado());
  TEST_ASSERT_EQUAL_STRING("digitais_diferentes", m.motivo());
  TEST_ASSERT_EQUAL_UINT16(0, m.idCadastrado());
}

void test_resultado_depois_de_expirar_nao_vira_sucesso(void) {
  Maquina m;
  m.solicitar(0, true);
  m.atualizar(PRAZO_MS);
  TEST_ASSERT_FALSE(m.concluir(Resultado::SUCESSO, PRAZO_MS + 10, "", 3));
  TEST_ASSERT_EQUAL(Resultado::EXPIRADO, m.resultado());
}

void test_sensor_indisponivel_recusa_o_pedido(void) {
  Maquina m;
  TEST_ASSERT_EQUAL(Pedido::SENSOR_INDISPONIVEL, m.solicitar(0, false));
  TEST_ASSERT_FALSE(m.ativo());
  TEST_ASSERT_EQUAL_UINT32(0, m.tentativa());
}

void test_nova_tentativa_depois_do_fim_limpa_o_resultado(void) {
  Maquina m;
  m.solicitar(0, true);
  m.concluir(Resultado::SUCESSO, 5000, "", 4);
  TEST_ASSERT_EQUAL(Pedido::INICIADO, m.solicitar(6000, true));
  TEST_ASSERT_EQUAL(Resultado::NENHUM, m.resultado());
  TEST_ASSERT_EQUAL_UINT16(0, m.idCadastrado());
  TEST_ASSERT_EQUAL_UINT32(2, m.tentativa());
  TEST_ASSERT_EQUAL_UINT32(PRAZO_MS, m.restanteMs(6000));
  TEST_ASSERT_EQUAL_UINT32(0, m.encerradoHaMs(7000));   // há uma tentativa ativa
}

void test_etapa_final_fica_registrada_depois_da_falha(void) {
  Maquina m;
  m.solicitar(0, true);
  m.definirEtapa(Etapa::SEGUNDA_LEITURA);
  m.concluir(Resultado::FALHA, 9000, "segunda_leitura", 0);
  TEST_ASSERT_EQUAL(Etapa::SEGUNDA_LEITURA, m.etapa());   // o painel mostra onde falhou
  m.solicitar(10000, true);
  TEST_ASSERT_EQUAL(Etapa::PREPARANDO, m.etapa());         // nova tentativa recomeça
}

void test_etapa_so_muda_com_tentativa_ativa(void) {
  Maquina m;
  m.definirEtapa(Etapa::SEGUNDA_LEITURA);
  TEST_ASSERT_EQUAL(Etapa::PREPARANDO, m.etapa());
  m.solicitar(0, true);
  m.definirEtapa(Etapa::SEGUNDA_LEITURA);
  TEST_ASSERT_EQUAL(Etapa::SEGUNDA_LEITURA, m.etapa());
}

// ---- Condições de corrida: só uma transição final pode prevalecer ----

void test_cancelar_nao_vence_prazo_vencido(void) {
  Maquina m;
  m.solicitar(0, true);
  // O cancelamento chega depois dos 30 s, mas antes de atualizar() rodar.
  TEST_ASSERT_FALSE(m.cancelar(PRAZO_MS + 5, "painel"));
  TEST_ASSERT_TRUE(m.ativo());                          // ainda não encerrou
  TEST_ASSERT_TRUE(m.atualizar(PRAZO_MS + 5));          // a expiração é que encerra
  TEST_ASSERT_EQUAL(Resultado::EXPIRADO, m.resultado());
  TEST_ASSERT_EQUAL_STRING("tempo", m.motivo());
}

void test_cancelar_logo_antes_do_prazo_vale(void) {
  Maquina m;
  m.solicitar(0, true);
  TEST_ASSERT_TRUE(m.cancelar(PRAZO_MS - 1, "painel"));
  TEST_ASSERT_EQUAL(Resultado::CANCELADO, m.resultado());
  TEST_ASSERT_FALSE(m.atualizar(PRAZO_MS + 1));         // a expiração não sobrescreve
  TEST_ASSERT_EQUAL(Resultado::CANCELADO, m.resultado());
}

void test_falha_nao_vence_prazo_vencido(void) {
  Maquina m;
  m.solicitar(0, true);
  TEST_ASSERT_FALSE(m.concluir(Resultado::FALHA, PRAZO_MS, "digitais_diferentes", 0));
  TEST_ASSERT_TRUE(m.atualizar(PRAZO_MS));
  TEST_ASSERT_EQUAL(Resultado::EXPIRADO, m.resultado());
}

void test_sucesso_gravado_no_sensor_prevalece_sobre_prazo_ainda_nao_verificado(void) {
  Maquina m;
  m.solicitar(0, true);
  TEST_ASSERT_TRUE(m.concluir(Resultado::SUCESSO, PRAZO_MS + 20, "", 9));   // o sensor já gravou
  TEST_ASSERT_EQUAL(Resultado::SUCESSO, m.resultado());
  TEST_ASSERT_FALSE(m.atualizar(PRAZO_MS + 21));                              // nada a expirar
  TEST_ASSERT_EQUAL(Resultado::SUCESSO, m.resultado());
  TEST_ASSERT_EQUAL_UINT16(9, m.idCadastrado());
}

void test_sucesso_depois_de_expirar_ou_cancelar_e_recusado(void) {
  Maquina a;
  a.solicitar(0, true);
  a.cancelar(1000, "painel");
  TEST_ASSERT_FALSE(a.concluir(Resultado::SUCESSO, 2000, "", 5));
  TEST_ASSERT_EQUAL(Resultado::CANCELADO, a.resultado());

  Maquina b;
  b.solicitar(0, true);
  b.atualizar(PRAZO_MS);
  TEST_ASSERT_FALSE(b.concluir(Resultado::SUCESSO, PRAZO_MS + 1, "", 5));
  TEST_ASSERT_EQUAL(Resultado::EXPIRADO, b.resultado());
}

void test_so_uma_transicao_final_entre_todas_as_saidas(void) {
  // Tenta todas as saídas, em todas as ordens: a primeira vence e as outras são recusadas.
  for (int primeira = 0; primeira < 4; primeira++) {
    Maquina m;
    m.solicitar(0, true);
    const uint32_t t = 1000;
    int aceitas = 0;
    Resultado esperado = Resultado::NENHUM;

    for (int k = 0; k < 4; k++) {
      int qual = (primeira + k) % 4;
      bool aceita = false;
      Resultado r = Resultado::NENHUM;
      if (qual == 0) { aceita = m.cancelar(t, "painel"); r = Resultado::CANCELADO; }
      if (qual == 1) { aceita = m.concluir(Resultado::SUCESSO, t, "", 1); r = Resultado::SUCESSO; }
      if (qual == 2) { aceita = m.concluir(Resultado::FALHA, t, "erro_gravar", 0); r = Resultado::FALHA; }
      if (qual == 3) { aceita = m.atualizar(t + PRAZO_MS); r = Resultado::EXPIRADO; }
      if (aceita) { aceitas++; if (esperado == Resultado::NENHUM) esperado = r; }
    }

    TEST_ASSERT_EQUAL_INT(1, aceitas);
    TEST_ASSERT_EQUAL(esperado, m.resultado());
    TEST_ASSERT_FALSE(m.ativo());
  }
}

void test_concluir_so_aceita_resultados_do_sensor(void) {
  Maquina m;
  m.solicitar(0, true);
  TEST_ASSERT_FALSE(m.concluir(Resultado::EXPIRADO, 10, "tempo", 0));
  TEST_ASSERT_FALSE(m.concluir(Resultado::CANCELADO, 10, "painel", 0));
  TEST_ASSERT_FALSE(m.concluir(Resultado::NENHUM, 10, "", 0));
  TEST_ASSERT_TRUE(m.ativo());
}

void test_pedido_com_prazo_vencido_nao_verificado_nao_reinicia(void) {
  Maquina m;
  m.solicitar(0, true);
  TEST_ASSERT_EQUAL(Pedido::EM_ANDAMENTO, m.solicitar(PRAZO_MS + 1, true));
  TEST_ASSERT_EQUAL_UINT32(1, m.tentativa());
  m.atualizar(PRAZO_MS + 1);
  TEST_ASSERT_EQUAL(Pedido::INICIADO, m.solicitar(PRAZO_MS + 2, true));   // agora sim, nova tentativa
  TEST_ASSERT_EQUAL_UINT32(2, m.tentativa());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_inicia_em_reconhecimento_sem_tentativa);
  RUN_TEST(test_pedido_inicia_uma_unica_tentativa);
  RUN_TEST(test_pedido_repetido_nao_reinicia_prazo_nem_cria_tentativa);
  RUN_TEST(test_expira_em_exatamente_30_segundos);
  RUN_TEST(test_expiracao_e_avisada_uma_unica_vez);
  RUN_TEST(test_prazo_correto_quando_millis_estoura);
  RUN_TEST(test_cancelar_volta_ao_reconhecimento);
  RUN_TEST(test_sucesso_do_sensor_encerra_e_guarda_o_id);
  RUN_TEST(test_falha_do_sensor_encerra_com_motivo);
  RUN_TEST(test_resultado_depois_de_expirar_nao_vira_sucesso);
  RUN_TEST(test_sensor_indisponivel_recusa_o_pedido);
  RUN_TEST(test_nova_tentativa_depois_do_fim_limpa_o_resultado);
  RUN_TEST(test_etapa_final_fica_registrada_depois_da_falha);
  RUN_TEST(test_etapa_so_muda_com_tentativa_ativa);
  RUN_TEST(test_cancelar_nao_vence_prazo_vencido);
  RUN_TEST(test_cancelar_logo_antes_do_prazo_vale);
  RUN_TEST(test_falha_nao_vence_prazo_vencido);
  RUN_TEST(test_sucesso_gravado_no_sensor_prevalece_sobre_prazo_ainda_nao_verificado);
  RUN_TEST(test_sucesso_depois_de_expirar_ou_cancelar_e_recusado);
  RUN_TEST(test_so_uma_transicao_final_entre_todas_as_saidas);
  RUN_TEST(test_concluir_so_aceita_resultados_do_sensor);
  RUN_TEST(test_pedido_com_prazo_vencido_nao_verificado_nao_reinicia);
  return UNITY_END();
}
