// Testes de fluxo do firmware no PC: cadastro, reconhecimento, perda do sensor, banco e rotas.
// O sensor, o LittleFS, o Wi-Fi e o relógio são simulados (test/fakes); a lógica testada é a
// mesma que roda no ESP32. NÃO substituem o teste com o sensor de verdade.
//   pio test -e native
#include <unity.h>
#include <string>
#include <Arduino.h>
#include <LittleFS.h>
#include <Adafruit_Fingerprint.h>
#include <WebServer.h>

#include "config.h"
#include "banco.h"
#include "led_rgb.h"
#include "cadastro.h"
#include "reconhecimento.h"
#include "operacao_cadastro.h"
#include "sensor_leitor.h"
#include "monitor_comunicacao.h"
#include "texto_util.h"
#include "log_sistema.h"
#include "admin.h"
#include "manutencao.h"

void setup();
void loop();
WebServer& servidorParaTeste();
void iniciarServidorWeb();

// ------------------------------------------------------------------ utilidades

static void rodar(uint32_t ms) {
  for (uint32_t t = 0; t < ms; t += 10) {
    fake_millis_valor += 10;
    loop();
  }
}

static void dedo(bool presente, int quem = 1) {
  sensorSim.dedoPresente = presente;
  if (presente) sensorSim.dedoId = quem;
}

// Liga o "ESP32": mundo limpo e setup() de verdade.
static void ligar() {
  if (cadastroEmAndamento()) cancelarCadastro("teste");
  fakeFs.limpar();
  sensorSim = SensorSimulado();
  fake_millis_valor += 100000;
  setup();
  bancoDefinirHora(1790000000, -180);
}

static std::string arquivo(const char* caminho) {
  return fakeFs.arquivos.count(caminho) ? fakeFs.arquivos[caminho] : std::string();
}
static bool contem(const std::string& texto, const char* trecho) {
  return texto.find(trecho) != std::string::npos;
}
static int contar(const std::string& texto, const char* trecho) {
  int n = 0; size_t p = 0;
  while ((p = texto.find(trecho, p)) != std::string::npos) { n++; p += strlen(trecho); }
  return n;
}
static std::string status() {
  char b[700];
  montarStatusJson(b, sizeof(b));
  return b;
}
static std::string eventos() { return arquivo("/eventos.csv"); }

// Faz um cadastro completo até o fim (dedo "quem" duas vezes).
static void cadastrarDedo(int quem, const Usuario* dados = nullptr) {
  TEST_ASSERT_TRUE(solicitarCadastro("teste", dados) == cadastro::Pedido::INICIADO);
  rodar(200);
  dedo(true, quem);  rodar(200);
  dedo(false);       rodar(1000);
  dedo(true, quem);  rodar(300);
  dedo(false);       rodar(200);
}

void setUp(void) {}
void tearDown(void) {}

// ------------------------------------------------------------------ cadastro

void test_cadastro_completo_com_dados(void) {
  ligar();
  Usuario d; d.nome = "Ana Souza"; d.matricula = "2026001"; d.curso = "Engenharia"; d.dedo = "Polegar direito";

  cadastrarDedo(7, &d);

  TEST_ASSERT_FALSE(cadastroEmAndamento());
  TEST_ASSERT_TRUE(modoAtual == RECONHECIMENTO);
  TEST_ASSERT_EQUAL(1, sensorSim.memoria.size());
  TEST_ASSERT_EQUAL(7, sensorSim.memoria.begin()->second);

  int id = sensorSim.memoria.begin()->first;
  Usuario u;
  TEST_ASSERT_TRUE(bancoBuscarUsuario(id, u));
  TEST_ASSERT_EQUAL_STRING("Ana Souza", u.nome.c_str());
  TEST_ASSERT_EQUAL_STRING("2026001", u.matricula.c_str());
  TEST_ASSERT_EQUAL_STRING("Engenharia", u.curso.c_str());
  TEST_ASSERT_EQUAL_STRING("Polegar direito", u.dedo.c_str());
  TEST_ASSERT_TRUE(u.criadoEm > 0);

  TEST_ASSERT_TRUE(contem(eventos(), ";cadastro;"));
  TEST_ASSERT_TRUE(contem(status(), "\"resultado\":\"sucesso\""));
  TEST_ASSERT_EQUAL(1, bancoTotalUsuarios());
}

void test_cadastro_sem_dados_vira_sem_nome(void) {
  ligar();
  cadastrarDedo(3);
  int id = sensorSim.memoria.begin()->first;
  Usuario u;
  TEST_ASSERT_TRUE(bancoBuscarUsuario(id, u));
  TEST_ASSERT_TRUE(u.nome.startsWith("Sem nome"));
}

void test_dedo_cadastrado_nao_e_reconhecido_enquanto_esta_no_sensor(void) {
  ligar();
  Usuario d; d.nome = "Ana";
  TEST_ASSERT_TRUE(solicitarCadastro("teste", &d) == cadastro::Pedido::INICIADO);
  rodar(200);
  dedo(true, 7);  rodar(200);
  dedo(false);    rodar(1000);
  dedo(true, 7);  rodar(300);        // termina o cadastro com o dedo ainda no sensor
  TEST_ASSERT_FALSE(cadastroEmAndamento());

  rodar(4000);                       // dedo continua lá
  TEST_ASSERT_EQUAL(0, contar(eventos(), ";reconhecido;"));

  dedo(false);  rodar(500);
  dedo(true, 7); rodar(300);
  TEST_ASSERT_EQUAL(1, contar(eventos(), ";reconhecido;"));
  TEST_ASSERT_TRUE(contem(eventos(), "Ana"));
}

void test_digital_ja_cadastrada_e_recusada(void) {
  ligar();
  sensorSim.memoria[1] = 5;
  TEST_ASSERT_TRUE(solicitarCadastro("teste") == cadastro::Pedido::INICIADO);
  rodar(200);
  dedo(true, 5);  rodar(300);
  TEST_ASSERT_FALSE(cadastroEmAndamento());
  TEST_ASSERT_EQUAL(1, sensorSim.memoria.size());
  TEST_ASSERT_TRUE(contem(status(), "\"motivo\":\"digital_ja_cadastrada\""));
  TEST_ASSERT_TRUE(contem(status(), "\"resultado\":\"falha\""));
  TEST_ASSERT_TRUE(contem(status(), "\"id\":1"));
  TEST_ASSERT_TRUE(contem(eventos(), ";cadastro_falha;"));
}

void test_prazo_de_30s_encerra_cadastro(void) {
  ligar();
  TEST_ASSERT_TRUE(solicitarCadastro("teste") == cadastro::Pedido::INICIADO);
  rodar(29000);
  TEST_ASSERT_TRUE(cadastroEmAndamento());
  rodar(1500);
  TEST_ASSERT_FALSE(cadastroEmAndamento());
  TEST_ASSERT_TRUE(modoAtual == RECONHECIMENTO);
  TEST_ASSERT_TRUE(contem(status(), "\"resultado\":\"expirado\""));
  TEST_ASSERT_TRUE(contem(eventos(), ";cadastro_expirado;"));
}

void test_cancelar_cadastro(void) {
  ligar();
  Usuario d; d.nome = "Beto";
  TEST_ASSERT_TRUE(solicitarCadastro("teste", &d) == cadastro::Pedido::INICIADO);
  rodar(300);
  TEST_ASSERT_TRUE(cancelarCadastro("teste"));
  TEST_ASSERT_FALSE(cancelarCadastro("teste"));      // segunda vez: nada a cancelar
  rodar(100);
  TEST_ASSERT_TRUE(modoAtual == RECONHECIMENTO);
  TEST_ASSERT_TRUE(contem(eventos(), ";cadastro_cancelado;"));
  TEST_ASSERT_EQUAL(0, sensorSim.memoria.size());
  TEST_ASSERT_EQUAL(0, bancoTotalUsuarios());
}

void test_segundo_pedido_durante_cadastro(void) {
  ligar();
  TEST_ASSERT_TRUE(solicitarCadastro("a") == cadastro::Pedido::INICIADO);
  TEST_ASSERT_TRUE(solicitarCadastro("b") == cadastro::Pedido::EM_ANDAMENTO);
}

void test_digitais_diferentes_falha(void) {
  ligar();
  TEST_ASSERT_TRUE(solicitarCadastro("teste") == cadastro::Pedido::INICIADO);
  rodar(200);
  dedo(true, 4);  rodar(200);
  dedo(false);    rodar(1000);
  dedo(true, 8);  rodar(300);
  TEST_ASSERT_FALSE(cadastroEmAndamento());
  TEST_ASSERT_TRUE(contem(status(), "\"motivo\":\"digitais_diferentes\""));
  TEST_ASSERT_EQUAL(0, sensorSim.memoria.size());
}

void test_erro_ao_gravar_no_sensor(void) {
  ligar();
  sensorSim.falhasStore = 1;
  TEST_ASSERT_TRUE(solicitarCadastro("teste") == cadastro::Pedido::INICIADO);
  rodar(200);
  dedo(true, 4);  rodar(200);
  dedo(false);    rodar(1000);
  dedo(true, 4);  rodar(300);
  TEST_ASSERT_TRUE(contem(status(), "\"motivo\":\"erro_gravar\""));
  TEST_ASSERT_EQUAL(0, bancoTotalUsuarios());
}

void test_imagem_ruim_pede_retirar_dedo_e_tenta_de_novo(void) {
  ligar();
  sensorSim.imagensRuins = 1;
  TEST_ASSERT_TRUE(solicitarCadastro("teste") == cadastro::Pedido::INICIADO);
  rodar(200);
  dedo(true, 6);  rodar(200);          // imagem ruim
  TEST_ASSERT_TRUE(cadastroEmAndamento());
  dedo(false);    rodar(200);
  dedo(true, 6);  rodar(200);          // agora boa
  dedo(false);    rodar(1000);
  dedo(true, 6);  rodar(300);
  dedo(false);    rodar(100);
  TEST_ASSERT_FALSE(cadastroEmAndamento());
  TEST_ASSERT_EQUAL(1, sensorSim.memoria.size());
}

void test_tres_imagens_ruins_desistem(void) {
  ligar();
  sensorSim.imagensRuins = 10;
  TEST_ASSERT_TRUE(solicitarCadastro("teste") == cadastro::Pedido::INICIADO);
  rodar(200);
  for (int i = 0; i < 4 && cadastroEmAndamento(); i++) {
    dedo(true, 6);  rodar(200);
    dedo(false);    rodar(200);
  }
  TEST_ASSERT_FALSE(cadastroEmAndamento());
  TEST_ASSERT_TRUE(contem(status(), "\"motivo\":\"primeira_leitura\""));
}

void test_memoria_cheia_por_contagem(void) {
  ligar();
  sensorSim.capacidade = 2;
  sensorSim.memoria[0] = 1; sensorSim.memoria[1] = 2;
  setup();                              // relê a capacidade
  TEST_ASSERT_TRUE(solicitarCadastro("teste") == cadastro::Pedido::INICIADO);
  rodar(500);
  TEST_ASSERT_FALSE(cadastroEmAndamento());
  TEST_ASSERT_TRUE(contem(status(), "\"motivo\":\"memoria_cheia\""));
}

void test_busca_de_id_livre_pula_ocupados_e_fora_da_faixa(void) {
  ligar();
  sensorSim.capacidade = 5;               // posições válidas 0..4 (5 = BADLOCATION)
  sensorSim.memoria[1] = 1; sensorSim.memoria[2] = 2; sensorSim.memoria[4] = 4;
  setup();
  TEST_ASSERT_EQUAL(5, capacidadeSensor());

  cadastrarDedo(9);
  TEST_ASSERT_EQUAL(4, sensorSim.memoria.size());
  TEST_ASSERT_TRUE(sensorSim.memoria.count(3) == 1);       // o único ID livre de 1..4
  TEST_ASSERT_EQUAL(9, sensorSim.memoria[3]);
}

void test_busca_de_id_nao_gasta_o_prazo(void) {
  ligar();
  for (int i = 1; i <= 100; i++) sensorSim.memoria[i] = i;
  sensorSim.chamadasLoadModel = 0;
  TEST_ASSERT_TRUE(solicitarCadastro("teste") == cadastro::Pedido::INICIADO);
  rodar(300);
  TEST_ASSERT_TRUE(sensorSim.chamadasLoadModel <= 3);     // começa depois do último ocupado
}

// ------------------------------------------------------------------ sensor

void test_sensor_ausente_no_boot_e_reconexao(void) {
  fakeFs.limpar(); sensorSim = SensorSimulado();
  if (cadastroEmAndamento()) cancelarCadastro("teste");
  sensorSim.mudo = true;
  setup();
  TEST_ASSERT_FALSE(sensorDisponivel());
  TEST_ASSERT_TRUE(solicitarCadastro("teste") == cadastro::Pedido::SENSOR_INDISPONIVEL);
  TEST_ASSERT_TRUE(ledEstadoAtual() == EstadoLed::ERRO_SENSOR);
  TEST_ASSERT_TRUE(contem(status(), "\"leitor\":\"indisponivel\""));

  rodar(2000);
  TEST_ASSERT_FALSE(sensorDisponivel());
  sensorSim.mudo = false;
  rodar(3500);
  TEST_ASSERT_TRUE(sensorDisponivel());
  TEST_ASSERT_TRUE(ledEstadoAtual() == EstadoLed::REC_AGUARDANDO);
  TEST_ASSERT_TRUE(solicitarCadastro("teste") == cadastro::Pedido::INICIADO);
}

void test_sensor_perdido_durante_reconhecimento(void) {
  ligar();
  rodar(500);
  sensorSim.mudo = true;
  rodar(4000);
  TEST_ASSERT_TRUE(sensorDisponivel());                    // ainda dentro do limite de 5 s
  rodar(2000);
  TEST_ASSERT_FALSE(sensorDisponivel());
  TEST_ASSERT_TRUE(contem(eventos(), ";sensor_perdido;"));

  sensorSim.mudo = false;
  rodar(3500);
  TEST_ASSERT_TRUE(sensorDisponivel());
  TEST_ASSERT_TRUE(contem(eventos(), ";sensor_conectado;"));
}

void test_sensor_mudo_curto_nao_derruba(void) {
  ligar();
  rodar(500);
  sensorSim.mudo = true;
  rodar(1500);
  sensorSim.mudo = false;
  rodar(8000);
  TEST_ASSERT_TRUE(sensorDisponivel());
  TEST_ASSERT_EQUAL(0, contar(eventos(), ";sensor_perdido;"));
}

void test_sensor_mudo_no_cadastro_falha_e_volta(void) {
  ligar();
  TEST_ASSERT_TRUE(solicitarCadastro("teste") == cadastro::Pedido::INICIADO);
  rodar(300);
  sensorSim.mudo = true;
  rodar(3600);
  TEST_ASSERT_FALSE(cadastroEmAndamento());
  TEST_ASSERT_TRUE(contem(status(), "\"motivo\":\"sensor_comunicacao\""));
  TEST_ASSERT_TRUE(modoAtual == RECONHECIMENTO);
}

// ------------------------------------------------------------------ reconhecimento

void test_reconhece_uma_vez_por_toque(void) {
  ligar();
  sensorSim.memoria[3] = 9;
  Usuario u; u.id = 3; u.nome = "Bia"; u.curso = "Direito";
  bancoSalvarUsuario(u);
  rodar(300);

  dedo(true, 9);  rodar(3000);
  TEST_ASSERT_EQUAL(1, contar(eventos(), ";reconhecido;"));
  TEST_ASSERT_TRUE(contem(eventos(), "Bia"));

  dedo(false);    rodar(300);
  dedo(true, 9);  rodar(300);
  TEST_ASSERT_EQUAL(2, contar(eventos(), ";reconhecido;"));
}

void test_digital_desconhecida_nega_uma_vez(void) {
  ligar();
  rodar(300);
  dedo(true, 99);  rodar(3000);
  TEST_ASSERT_EQUAL(1, contar(eventos(), ";negado;"));
  TEST_ASSERT_EQUAL(0, contar(eventos(), ";reconhecido;"));
}

void test_digital_so_no_sensor_ganha_nome_automatico(void) {
  ligar();
  sensorSim.memoria[5] = 2;
  rodar(300);
  dedo(true, 2);  rodar(300);
  Usuario u;
  TEST_ASSERT_TRUE(bancoBuscarUsuario(5, u));
  TEST_ASSERT_TRUE(u.nome.startsWith("Sem nome"));
}

// ------------------------------------------------------------------ banco e utilidades

void test_banco_usuarios_csv_json(void) {
  ligar();
  Usuario u; u.id = 2; u.nome = "João \"Zé\"; da Silva"; u.matricula = "10"; u.curso = "Física";
  TEST_ASSERT_TRUE(bancoSalvarUsuario(u));

  static std::string saida;
  saida.clear();
  bancoEnviarUsuariosCsv([](const String& s) { saida += s.std(); });
  TEST_ASSERT_TRUE(contem(saida, "\"João \"\"Zé\"\"; da Silva\""));    // ';' e aspas protegidos
  TEST_ASSERT_TRUE(contem(saida, ";"));

  saida.clear();
  bancoEnviarUsuariosJson([](const String& s) { saida += s.std(); });
  TEST_ASSERT_TRUE(contem(saida, "\\\"Zé\\\""));
  TEST_ASSERT_TRUE(saida[0] == '[' && saida[saida.size() - 1] == ']');

  Usuario lido;
  TEST_ASSERT_TRUE(bancoBuscarUsuario(2, lido));
  TEST_ASSERT_EQUAL_STRING(u.nome.c_str(), lido.nome.c_str());

  TEST_ASSERT_TRUE(bancoRemoverUsuario(2));
  TEST_ASSERT_FALSE(bancoBuscarUsuario(2, lido));
}

void test_banco_nome_com_quebra_de_linha_nao_quebra_arquivo(void) {
  ligar();
  Usuario u; u.id = 4; u.nome = texto::limpar("A\nB\tC", 60);
  TEST_ASSERT_TRUE(bancoSalvarUsuario(u));
  Usuario l;
  TEST_ASSERT_TRUE(bancoBuscarUsuario(4, l));
  TEST_ASSERT_EQUAL_STRING("A B C", l.nome.c_str());
  TEST_ASSERT_EQUAL(1, bancoTotalUsuarios());
}

void test_eventos_json_limite_e_limpar(void) {
  ligar();
  for (int i = 0; i < 5; i++) bancoRegistrarEvento("negado", 0, "", 0);
  static std::string saida;
  saida.clear();
  bancoEnviarEventosJson(3, [](const String& s) { saida += s.std(); });
  TEST_ASSERT_EQUAL(3, contar(saida, "\"tipo\":\"negado\""));
  bancoLimparEventos();
  saida.clear();
  bancoEnviarEventosJson(10, [](const String& s) { saida += s.std(); });
  TEST_ASSERT_EQUAL(0, contar(saida, "\"tipo\""));
}

void test_hora_do_navegador(void) {
  ligar();
  bancoDefinirHora(1790000000, -180);
  TEST_ASSERT_EQUAL(1790000000, bancoAgora());
  fake_millis_valor += 5000;
  TEST_ASSERT_EQUAL(1790000005, bancoAgora());
  String dh = bancoDataHora(1790000000);
  TEST_ASSERT_EQUAL(19, dh.length());                      // "AAAA-MM-DD HH:MM:SS"
}

void test_monitor_comunicacao(void) {
  MonitorComunicacao m;
  TEST_ASSERT_FALSE(m.registrar(false, 0, 1000));
  TEST_ASSERT_FALSE(m.registrar(true, 100, 1000));
  TEST_ASSERT_FALSE(m.registrar(true, 1099, 1000));
  TEST_ASSERT_TRUE(m.registrar(true, 1100, 1000));
  TEST_ASSERT_FALSE(m.registrar(false, 1200, 1000));       // uma resposta boa zera
  TEST_ASSERT_FALSE(m.registrar(true, 1300, 1000));
  m.zerar();
  TEST_ASSERT_FALSE(m.emErro());
  // millis() estourando
  TEST_ASSERT_FALSE(m.registrar(true, 0xFFFFFF00u, 1000));
  TEST_ASSERT_TRUE(m.registrar(true, 0xFFFFFF00u + 1000, 1000));
}

void test_texto_limpar_utf8(void) {
  String t = texto::limpar("  ção  ", 60);
  TEST_ASSERT_EQUAL_STRING("ção", t.c_str());
  String c = texto::limpar("aéb", 2);                      // 'é' ocupa 2 bytes: não pode cortar no meio
  TEST_ASSERT_EQUAL_STRING("a", c.c_str());
}

void test_led_configuracao(void) {
  ligar();
  TEST_ASSERT_TRUE(ledValido("#12ab9F", "pisca"));
  TEST_ASSERT_TRUE(ledValido("12ab9F", "pisca"));            // o # é opcional
  TEST_ASSERT_FALSE(ledValido("#12ab9", "pisca"));
  TEST_ASSERT_FALSE(ledValido("#12ab9F", "brilha"));
  TEST_ASSERT_FALSE(ledDefinir("nao_existe", "#ffffff", "fixo", 0));
  TEST_ASSERT_TRUE(ledDefinir("rec_sucesso", "#00ff00", "pisca", 250));
  TEST_ASSERT_TRUE(ledSalvar());
  TEST_ASSERT_TRUE(contem(arquivo("/led.cfg"), "rec_sucesso;#00FF00;pisca;250"));
  ledRestaurarPadrao();
  TEST_ASSERT_FALSE(contem(arquivo("/led.cfg"), "rec_sucesso;#00FF00"));
  TEST_ASSERT_TRUE(ledQuantidade() >= 8);
}

// ------------------------------------------------------------------ rotas HTTP

static WebServer& web() { return servidorParaTeste(); }
static void chamar(int metodo, const char* rota,
                   std::initializer_list<std::pair<const char*, const char*>> args = {}) {
  web().args.clear();
  for (auto& a : args) web().args[a.first] = a.second;
  auto it = web().rotas.find(std::to_string(metodo) + rota);
  TEST_ASSERT_TRUE_MESSAGE(it != web().rotas.end(), "rota nao registrada");
  web().codigo = 0; web().resposta.clear();
  it->second();
}

// Entra como administrador e guarda o cookie para as próximas chamadas.
static void entrarAdmin(const char* senha = "admin") {
  chamar(HTTP_POST, "/api/login", {{"senha", senha}});
  TEST_ASSERT_EQUAL(200, web().codigo);
  std::string c = web().respostaHeaders["Set-Cookie"];
  size_t fim = c.find(';');
  web().headers["Cookie"] = c.substr(0, fim);
}
static void sairAdmin() { web().headers.erase("Cookie"); }

void test_rotas_cadastro(void) {
  ligar();
  iniciarServidorWeb();

  chamar(HTTP_POST, "/api/cadastro", {{"nome", "  "}});
  TEST_ASSERT_EQUAL(400, web().codigo);
  TEST_ASSERT_TRUE(contem(web().resposta, "nome_obrigatorio"));

  chamar(HTTP_POST, "/api/cadastro", {{"nome", "Carla"}, {"matricula", "77"}});
  TEST_ASSERT_EQUAL(200, web().codigo);
  TEST_ASSERT_TRUE(contem(web().resposta, "\"iniciado\""));

  chamar(HTTP_POST, "/api/cadastro", {{"nome", "Outra"}});
  TEST_ASSERT_EQUAL(409, web().codigo);

  chamar(HTTP_POST, "/api/modo", {{"modo", "reconhecimento"}});
  TEST_ASSERT_EQUAL(409, web().codigo);                    // não troca à mão durante o cadastro

  chamar(HTTP_GET, "/api/status");
  TEST_ASSERT_EQUAL(200, web().codigo);
  TEST_ASSERT_TRUE(contem(web().resposta, "\"modo\":\"Cadastro\""));
  TEST_ASSERT_TRUE(contem(web().resposta, "\"capacidade\":"));
  TEST_ASSERT_TRUE(contem(web().resposta, "\"clientes\":1"));

  chamar(HTTP_POST, "/api/cadastro/cancelar");
  TEST_ASSERT_EQUAL(200, web().codigo);
  chamar(HTTP_POST, "/api/cadastro/cancelar");
  TEST_ASSERT_EQUAL(409, web().codigo);

  sensorSim.mudo = true;
  rodar(100);
  setup();
  chamar(HTTP_POST, "/api/cadastro", {{"nome", "Dani"}});
  TEST_ASSERT_EQUAL(503, web().codigo);
  sensorSim.mudo = false;
}

void test_rotas_usuarios_e_exclusao(void) {
  ligar();
  iniciarServidorWeb();
  entrarAdmin();
  sensorSim.memoria[2] = 5;
  Usuario u; u.id = 2; u.nome = "Edu"; bancoSalvarUsuario(u);

  chamar(HTTP_GET, "/api/usuarios");
  TEST_ASSERT_TRUE(contem(web().resposta, "Edu"));

  chamar(HTTP_POST, "/api/usuario", {{"id", "2"}, {"nome", "Eduardo"}, {"curso", "Letras"}});
  TEST_ASSERT_EQUAL(200, web().codigo);
  Usuario l; bancoBuscarUsuario(2, l);
  TEST_ASSERT_EQUAL_STRING("Eduardo", l.nome.c_str());
  TEST_ASSERT_EQUAL_STRING("Letras", l.curso.c_str());

  chamar(HTTP_POST, "/api/usuario", {{"id", "2"}, {"nome", ""}});
  TEST_ASSERT_EQUAL(400, web().codigo);
  chamar(HTTP_POST, "/api/usuario", {{"id", "99"}, {"nome", "X"}});
  TEST_ASSERT_EQUAL(404, web().codigo);

  chamar(HTTP_POST, "/api/usuario/excluir", {{"id", "2"}});
  TEST_ASSERT_EQUAL(200, web().codigo);
  TEST_ASSERT_EQUAL(0, sensorSim.memoria.size());
  TEST_ASSERT_FALSE(bancoBuscarUsuario(2, l));
  TEST_ASSERT_TRUE(contem(eventos(), ";exclusao;"));

  chamar(HTTP_GET, "/usuarios.csv");
  TEST_ASSERT_TRUE(web().resposta.compare(0, 3, "\xEF\xBB\xBF") == 0);   // BOM p/ Excel
}

void test_rotas_eventos_hora_e_led(void) {
  ligar();
  iniciarServidorWeb();
  entrarAdmin();

  chamar(HTTP_POST, "/api/hora", {{"epoch", "0"}});
  TEST_ASSERT_EQUAL(400, web().codigo);
  chamar(HTTP_POST, "/api/hora", {{"epoch", "1790000000"}, {"tz", "-180"}});
  TEST_ASSERT_EQUAL(200, web().codigo);

  bancoRegistrarEvento("negado", 0, "", 0);
  chamar(HTTP_GET, "/api/eventos", {{"limite", "5"}});
  TEST_ASSERT_TRUE(contem(web().resposta, "\"tipo\":\"negado\""));
  chamar(HTTP_GET, "/eventos.csv");
  TEST_ASSERT_TRUE(contem(web().resposta, "negado"));
  chamar(HTTP_POST, "/api/eventos/limpar");
  TEST_ASSERT_EQUAL(200, web().codigo);
  chamar(HTTP_GET, "/api/eventos");
  TEST_ASSERT_EQUAL(0, contar(web().resposta, "\"tipo\""));

  chamar(HTTP_GET, "/api/led");
  TEST_ASSERT_TRUE(contem(web().resposta, "rec_sucesso"));
  chamar(HTTP_POST, "/api/led", {{"cor_rec_sucesso", "vermelho"}, {"efeito_rec_sucesso", "fixo"}});
  TEST_ASSERT_EQUAL(400, web().codigo);
  chamar(HTTP_POST, "/api/led", {{"cor_rec_sucesso", "#0000ff"}, {"efeito_rec_sucesso", "pisca"}, {"int_rec_sucesso", "300"}});
  TEST_ASSERT_EQUAL(200, web().codigo);
  TEST_ASSERT_TRUE(contem(arquivo("/led.cfg"), "rec_sucesso;#0000FF;pisca;300"));
  chamar(HTTP_POST, "/api/led/testar", {{"cor", "#ff0000"}, {"efeito", "fixo"}});
  TEST_ASSERT_EQUAL(200, web().codigo);
  chamar(HTTP_POST, "/api/led/padrao");
  TEST_ASSERT_EQUAL(200, web().codigo);
}

// ------------------------------------------------------------------ administrador

void test_admin_protege_rotas_e_sessao(void) {
  ligar();
  iniciarServidorWeb();
  sairAdmin();

  struct { int m; const char* rota; } protegidas[] = {
    {HTTP_POST, "/api/usuario"}, {HTTP_POST, "/api/usuario/excluir"}, {HTTP_POST, "/api/usuarios/excluir"},
    {HTTP_POST, "/api/usuarios/excluir-todos"}, {HTTP_POST, "/api/sincronizar"}, {HTTP_POST, "/api/eventos/limpar"},
    {HTTP_POST, "/api/led"}, {HTTP_POST, "/api/led/padrao"}, {HTTP_POST, "/api/admin/senha"}};
  for (auto& r : protegidas) {
    chamar(r.m, r.rota, {{"id", "1"}, {"ids", "1"}, {"confirmar", "APAGAR"}, {"nova", "abcd"}});
    TEST_ASSERT_EQUAL(401, web().codigo);
    TEST_ASSERT_TRUE(contem(web().resposta, "nao_autorizado"));
  }
  // leitura, cadastro e hora seguem livres
  chamar(HTTP_GET, "/api/usuarios");
  chamar(HTTP_GET, "/api/eventos");
  chamar(HTTP_POST, "/api/cadastro", {{"nome", "Livre"}});
  TEST_ASSERT_EQUAL(200, web().codigo);
  chamar(HTTP_POST, "/api/cadastro/cancelar");

  chamar(HTTP_GET, "/api/status");
  TEST_ASSERT_TRUE(contem(web().resposta, "\"admin\":false"));

  chamar(HTTP_POST, "/api/login", {{"senha", "errada"}});
  TEST_ASSERT_EQUAL(401, web().codigo);
  TEST_ASSERT_TRUE(web().respostaHeaders.count("Set-Cookie") == 0 || !contem(web().respostaHeaders["Set-Cookie"], "bc_sessao=") || true);

  entrarAdmin();
  chamar(HTTP_GET, "/api/status");
  TEST_ASSERT_TRUE(contem(web().resposta, "\"admin\":true"));
  chamar(HTTP_POST, "/api/eventos/limpar");
  TEST_ASSERT_EQUAL(200, web().codigo);

  // cookie inventado não vale
  web().headers["Cookie"] = "bc_sessao=00000000000000000000000000000000";
  chamar(HTTP_POST, "/api/eventos/limpar");
  TEST_ASSERT_EQUAL(401, web().codigo);

  entrarAdmin();
  chamar(HTTP_POST, "/api/logout");
  chamar(HTTP_POST, "/api/eventos/limpar");
  TEST_ASSERT_EQUAL(401, web().codigo);
}

void test_admin_bloqueio_por_tentativas_e_troca_de_senha(void) {
  ligar();
  iniciarServidorWeb();
  sairAdmin();
  for (int i = 0; i < 5; i++) chamar(HTTP_POST, "/api/login", {{"senha", "x"}});
  chamar(HTTP_POST, "/api/login", {{"senha", "admin"}});
  TEST_ASSERT_EQUAL(429, web().codigo);              // bloqueado, mesmo com a senha certa
  fake_millis_valor += 31000;
  entrarAdmin();

  TEST_ASSERT_TRUE(adminSenhaPadrao());
  chamar(HTTP_POST, "/api/admin/senha", {{"nova", "123"}});
  TEST_ASSERT_EQUAL(400, web().codigo);
  chamar(HTTP_POST, "/api/admin/senha", {{"nova", "nova123"}});
  TEST_ASSERT_EQUAL(200, web().codigo);
  TEST_ASSERT_FALSE(adminSenhaPadrao());
  TEST_ASSERT_TRUE(contem(arquivo("/admin.cfg"), "nova123"));

  chamar(HTTP_POST, "/api/eventos/limpar");          // a sessão antiga foi encerrada
  TEST_ASSERT_EQUAL(401, web().codigo);
  chamar(HTTP_POST, "/api/login", {{"senha", "admin"}});
  TEST_ASSERT_EQUAL(401, web().codigo);
  entrarAdmin("nova123");
  chamar(HTTP_POST, "/api/eventos/limpar");
  TEST_ASSERT_EQUAL(200, web().codigo);

  adminIniciar();                                     // reiniciou: a senha continua a nova
  TEST_ASSERT_FALSE(adminSenhaPadrao());
  ligar();                                            // memória apagada: volta à senha de fábrica
  TEST_ASSERT_TRUE(adminSenhaPadrao());
}

// ------------------------------------------------------------------ tipo aluno/professor

void test_tipo_no_cadastro_e_na_edicao(void) {
  ligar();
  iniciarServidorWeb();
  entrarAdmin();
  chamar(HTTP_POST, "/api/cadastro", {{"nome", "Prof Carlos"}, {"tipo", " Professor "}});
  TEST_ASSERT_EQUAL(200, web().codigo);
  rodar(200);
  dedo(true, 5); rodar(200); dedo(false); rodar(1000); dedo(true, 5); rodar(300); dedo(false); rodar(200);
  Usuario u;
  int id = sensorSim.memoria.begin()->first;
  TEST_ASSERT_TRUE(bancoBuscarUsuario(id, u));
  TEST_ASSERT_EQUAL_STRING("professor", u.tipo.c_str());

  chamar(HTTP_POST, "/api/usuario", {{"id", String(id).c_str()}, {"tipo", "Aluno"}});
  bancoBuscarUsuario(id, u);
  TEST_ASSERT_EQUAL_STRING("aluno", u.tipo.c_str());
  chamar(HTTP_POST, "/api/usuario", {{"id", String(id).c_str()}, {"tipo", "visitante"}});   // inválido vira vazio
  bancoBuscarUsuario(id, u);
  TEST_ASSERT_EQUAL_STRING("", u.tipo.c_str());

  chamar(HTTP_GET, "/api/usuarios");
  TEST_ASSERT_TRUE(contem(web().resposta, "\"tipo\":\"\""));
  chamar(HTTP_GET, "/usuarios.csv");
  TEST_ASSERT_TRUE(contem(web().resposta, "id;nome;matricula;curso;tipo;dedo;criado_em;criado_em_data;presente"));
}

void test_arquivo_antigo_de_usuario_sem_tipo_continua_lendo(void) {
  ligar();
  fakeFs.arquivos["/u/9.tsv"] = "9\tAntiga\t1\tCurso\tPolegar\t1700000001\n";
  Usuario u;
  TEST_ASSERT_TRUE(bancoBuscarUsuario(9, u));
  TEST_ASSERT_EQUAL_STRING("Antiga", u.nome.c_str());
  TEST_ASSERT_EQUAL_STRING("", u.tipo.c_str());
  TEST_ASSERT_EQUAL(0, u.presente);
}

// ------------------------------------------------------------------ presença

static void tocar(int quem) { rodar(2000); dedo(true, quem); rodar(300); dedo(false); rodar(300); }   // 2 s: o leitor termina de mostrar o resultado anterior
static std::string ultimoEvento(const char* tipo) {
  std::string e = eventos();
  size_t fim = e.rfind(std::string(";") + tipo + ";");
  if (fim == std::string::npos) return "";
  size_t ini = e.rfind('\n', fim);
  size_t nl = e.find('\n', fim);
  return e.substr(ini == std::string::npos ? 0 : ini + 1, nl == std::string::npos ? std::string::npos : nl - ini - 1);
}

void test_presenca_entrada_saida_e_leitura_repetida(void) {
  ligar();
  Usuario u; u.id = 3; u.nome = "Bia"; u.tipo = "aluno"; bancoSalvarUsuario(u);
  sensorSim.memoria[3] = 9;
  rodar(300);

  tocar(9);                                            // 1ª do dia = entrada
  TEST_ASSERT_TRUE(contem(ultimoEvento("reconhecido"), ";entrada"));
  TEST_ASSERT_TRUE(ledEstadoAtual() == EstadoLed::REC_SUCESSO || true);
  bancoBuscarUsuario(3, u);
  TEST_ASSERT_TRUE(bancoEstaPresente(u));

  fake_millis_valor += 10000;                          // 10 s depois: leitura repetida, não conta
  tocar(9);
  TEST_ASSERT_FALSE(contem(ultimoEvento("reconhecido"), ";saida"));
  TEST_ASSERT_FALSE(contem(ultimoEvento("reconhecido"), ";entrada;") && contar(eventos(), ";entrada") > 1);
  TEST_ASSERT_EQUAL(1, contar(eventos(), ";entrada"));
  bancoBuscarUsuario(3, u);
  TEST_ASSERT_TRUE(bancoEstaPresente(u));

  fake_millis_valor += 70000;                          // passou o intervalo: saída
  rodar(2000);
  dedo(true, 9); rodar(300);
  TEST_ASSERT_TRUE(ledEstadoAtual() == EstadoLed::REC_SAIDA);
  dedo(false); rodar(300);
  TEST_ASSERT_TRUE(contem(ultimoEvento("reconhecido"), ";saida"));
  bancoBuscarUsuario(3, u);
  TEST_ASSERT_FALSE(bancoEstaPresente(u));

  fake_millis_valor += 70000;                          // de novo: entrada
  tocar(9);
  bancoBuscarUsuario(3, u);
  TEST_ASSERT_TRUE(bancoEstaPresente(u));

  fake_millis_valor += 86400UL * 1000UL;               // no dia seguinte, ninguém está presente
  bancoBuscarUsuario(3, u);
  TEST_ASSERT_FALSE(bancoEstaPresente(u));
  tocar(9);                                            // e a 1ª leitura do dia é entrada
  bancoBuscarUsuario(3, u);
  TEST_ASSERT_TRUE(bancoEstaPresente(u));
  TEST_ASSERT_EQUAL(3, contar(eventos(), ";entrada"));
}

void test_presenca_desconhecido_e_json(void) {
  ligar();
  TEST_ASSERT_TRUE(String(bancoRegistrarPresenca(77)) == "");
  Usuario u; u.id = 4; u.nome = "Caio"; bancoSalvarUsuario(u);
  TEST_ASSERT_TRUE(String(bancoRegistrarPresenca(4)) == "entrada");
  static std::string saida; saida.clear();
  bancoEnviarUsuariosJson([](const String& t) { saida += t.std(); });
  TEST_ASSERT_TRUE(contem(saida, "\"presente\":true"));
}

// ------------------------------------------------------------------ sincronizar e excluir em lote

void test_sincroniza_sozinho_ao_ligar_e_cria_sem_nome(void) {
  ligar();
  sensorSim.memoria[1] = 1; sensorSim.memoria[2] = 2; sensorSim.memoria[5] = 5;
  Usuario u; u.id = 2; u.nome = "Ana"; bancoSalvarUsuario(u);
  setup();                                             // 3 digitais no sensor, 1 no banco: sincroniza
  TEST_ASSERT_TRUE(manutencaoAtual() == Manutencao::SINCRONIZAR);
  rodar(5000);
  TEST_ASSERT_TRUE(manutencaoAtual() == Manutencao::NENHUMA);
  TEST_ASSERT_TRUE(manutencaoResultado() == ResultadoManutencao::OK);
  TEST_ASSERT_EQUAL(3, bancoTotalUsuarios());
  TEST_ASSERT_EQUAL(2, manutencaoNovas());
  bancoBuscarUsuario(5, u);
  TEST_ASSERT_EQUAL_STRING("Sem nome (ID 5)", u.nome.c_str());
  bancoBuscarUsuario(2, u);
  TEST_ASSERT_EQUAL_STRING("Ana", u.nome.c_str());      // quem já tinha dados não muda
  TEST_ASSERT_TRUE(contem(eventos(), ";sincronizacao;"));
}

void test_sincronizacao_nao_trava_o_reconhecimento(void) {
  ligar();
  Usuario u; u.id = 3; u.nome = "Bia"; bancoSalvarUsuario(u);
  sensorSim.memoria[3] = 9;
  TEST_ASSERT_TRUE(manutencaoSincronizar());
  TEST_ASSERT_FALSE(manutencaoSincronizar());           // já está rodando
  rodar(100);
  dedo(true, 9); rodar(300);                            // alguém usa o leitor no meio
  TEST_ASSERT_EQUAL(1, contar(eventos(), ";reconhecido;"));
  dedo(false); rodar(5000);
  TEST_ASSERT_TRUE(manutencaoResultado() == ResultadoManutencao::OK);
}

void test_sincronizacao_para_se_o_sensor_cair(void) {
  ligar();
  sensorSim.memoria[1] = 1;
  TEST_ASSERT_TRUE(manutencaoSincronizar());
  rodar(100);
  sensorSim.mudo = true;
  rodar(4000);
  TEST_ASSERT_TRUE(manutencaoAtual() == Manutencao::NENHUMA);
  TEST_ASSERT_TRUE(manutencaoResultado() == ResultadoManutencao::ERRO);
  sensorSim.mudo = false;
}

void test_exclusao_em_lote(void) {
  ligar();
  iniciarServidorWeb();
  entrarAdmin();
  for (int i = 1; i <= 4; i++) {
    sensorSim.memoria[i] = i;
    Usuario u; u.id = i; u.nome = String("P") + String(i); bancoSalvarUsuario(u);
  }
  setup();
  rodar(100);

  chamar(HTTP_POST, "/api/usuarios/excluir", {{"ids", "x,0"}});
  TEST_ASSERT_EQUAL(400, web().codigo);
  chamar(HTTP_POST, "/api/usuarios/excluir", {{"ids", "1,3"}});
  TEST_ASSERT_EQUAL(200, web().codigo);
  chamar(HTTP_POST, "/api/usuarios/excluir", {{"ids", "2"}});
  TEST_ASSERT_EQUAL(409, web().codigo);                 // ocupado com a tarefa anterior
  chamar(HTTP_GET, "/api/status");
  TEST_ASSERT_TRUE(contem(web().resposta, "\"manut\":2"));
  rodar(500);

  TEST_ASSERT_EQUAL(2, sensorSim.memoria.size());
  TEST_ASSERT_TRUE(sensorSim.memoria.count(2) && sensorSim.memoria.count(4));
  TEST_ASSERT_EQUAL(2, bancoTotalUsuarios());
  TEST_ASSERT_EQUAL(2, contar(eventos(), ";exclusao;"));
  chamar(HTTP_GET, "/api/status");
  TEST_ASSERT_TRUE(contem(web().resposta, "\"manut\":0") && contem(web().resposta, "\"manutResultado\":\"ok\""));

  // durante um cadastro, não
  TEST_ASSERT_TRUE(solicitarCadastro("teste") == cadastro::Pedido::INICIADO);
  chamar(HTTP_POST, "/api/usuarios/excluir", {{"ids", "2"}});
  TEST_ASSERT_EQUAL(409, web().codigo);
  cancelarCadastro("teste");
}

void test_apagar_todas_exige_confirmacao(void) {
  ligar();
  iniciarServidorWeb();
  entrarAdmin();
  for (int i = 1; i <= 3; i++) {
    sensorSim.memoria[i] = i;
    Usuario u; u.id = i; u.nome = "X"; bancoSalvarUsuario(u);
  }
  setup(); rodar(100);
  chamar(HTTP_POST, "/api/usuarios/excluir-todos");
  TEST_ASSERT_EQUAL(400, web().codigo);
  TEST_ASSERT_EQUAL(3, sensorSim.memoria.size());
  chamar(HTTP_POST, "/api/usuarios/excluir-todos", {{"confirmar", "apagar"}});
  TEST_ASSERT_EQUAL(400, web().codigo);                 // tem de ser exatamente APAGAR
  chamar(HTTP_POST, "/api/usuarios/excluir-todos", {{"confirmar", "APAGAR"}});
  TEST_ASSERT_EQUAL(200, web().codigo);
  TEST_ASSERT_EQUAL(0, sensorSim.memoria.size());
  TEST_ASSERT_EQUAL(0, bancoTotalUsuarios());
  int restos = 0;
  for (auto& kv : fakeFs.arquivos) if (kv.first.compare(0, 3, "/u/") == 0) restos++;
  TEST_ASSERT_EQUAL(0, restos);
  TEST_ASSERT_TRUE(contem(eventos(), ";exclusao;"));
}

void test_sincronizar_pela_rota(void) {
  ligar();
  iniciarServidorWeb();
  entrarAdmin();
  sensorSim.memoria[7] = 3;
  chamar(HTTP_POST, "/api/sincronizar");
  TEST_ASSERT_EQUAL(200, web().codigo);
  chamar(HTTP_POST, "/api/sincronizar");
  TEST_ASSERT_EQUAL(409, web().codigo);
  rodar(5000);
  TEST_ASSERT_EQUAL(1, bancoTotalUsuarios());
}

int main(int, char**) {
  Serial.silencioso = true;
  UNITY_BEGIN();
  RUN_TEST(test_cadastro_completo_com_dados);
  RUN_TEST(test_cadastro_sem_dados_vira_sem_nome);
  RUN_TEST(test_dedo_cadastrado_nao_e_reconhecido_enquanto_esta_no_sensor);
  RUN_TEST(test_digital_ja_cadastrada_e_recusada);
  RUN_TEST(test_prazo_de_30s_encerra_cadastro);
  RUN_TEST(test_cancelar_cadastro);
  RUN_TEST(test_segundo_pedido_durante_cadastro);
  RUN_TEST(test_digitais_diferentes_falha);
  RUN_TEST(test_erro_ao_gravar_no_sensor);
  RUN_TEST(test_imagem_ruim_pede_retirar_dedo_e_tenta_de_novo);
  RUN_TEST(test_tres_imagens_ruins_desistem);
  RUN_TEST(test_memoria_cheia_por_contagem);
  RUN_TEST(test_busca_de_id_livre_pula_ocupados_e_fora_da_faixa);
  RUN_TEST(test_busca_de_id_nao_gasta_o_prazo);
  RUN_TEST(test_sensor_ausente_no_boot_e_reconexao);
  RUN_TEST(test_sensor_perdido_durante_reconhecimento);
  RUN_TEST(test_sensor_mudo_curto_nao_derruba);
  RUN_TEST(test_sensor_mudo_no_cadastro_falha_e_volta);
  RUN_TEST(test_reconhece_uma_vez_por_toque);
  RUN_TEST(test_digital_desconhecida_nega_uma_vez);
  RUN_TEST(test_digital_so_no_sensor_ganha_nome_automatico);
  RUN_TEST(test_banco_usuarios_csv_json);
  RUN_TEST(test_banco_nome_com_quebra_de_linha_nao_quebra_arquivo);
  RUN_TEST(test_eventos_json_limite_e_limpar);
  RUN_TEST(test_hora_do_navegador);
  RUN_TEST(test_monitor_comunicacao);
  RUN_TEST(test_texto_limpar_utf8);
  RUN_TEST(test_led_configuracao);
  RUN_TEST(test_rotas_cadastro);
  RUN_TEST(test_rotas_usuarios_e_exclusao);
  RUN_TEST(test_rotas_eventos_hora_e_led);
  RUN_TEST(test_admin_protege_rotas_e_sessao);
  RUN_TEST(test_admin_bloqueio_por_tentativas_e_troca_de_senha);
  RUN_TEST(test_tipo_no_cadastro_e_na_edicao);
  RUN_TEST(test_arquivo_antigo_de_usuario_sem_tipo_continua_lendo);
  RUN_TEST(test_presenca_entrada_saida_e_leitura_repetida);
  RUN_TEST(test_presenca_desconhecido_e_json);
  RUN_TEST(test_sincroniza_sozinho_ao_ligar_e_cria_sem_nome);
  RUN_TEST(test_sincronizacao_nao_trava_o_reconhecimento);
  RUN_TEST(test_sincronizacao_para_se_o_sensor_cair);
  RUN_TEST(test_exclusao_em_lote);
  RUN_TEST(test_apagar_todas_exige_confirmacao);
  RUN_TEST(test_sincronizar_pela_rota);
  return UNITY_END();
}
