
#include <Arduino.h>
#include <LittleFS.h>
#include <time.h>
#include <vector>

#include "banco.h"
#include "config.h"
#include "log_sistema.h"
#include "texto_util.h"

namespace {
  constexpr const char* DIR_USUARIOS = "/u";
  constexpr const char* ARQ_EVENTOS = "/eventos.csv";
  constexpr const char* ARQ_EVENTOS_ANTIGO = "/eventos_antigo.csv";
  constexpr const char* CABECALHO_EVENTOS =
      "epoch;data_hora;uptime_s;tipo;id;nome;confianca;detalhe";

  // Quando o arquivo passa disso, vira "eventos_antigo.csv" e um novo começa.
  constexpr size_t MAX_EVENTOS_BYTES = 200000;

  // Antes disso o relógio não foi ajustado (data de 2023 em diante é "hora válida").
  constexpr uint32_t EPOCH_MINIMO = 1700000000UL;

  bool montado = false;
  uint16_t totalUsuarios = 0;
  uint32_t versaoDados = 0;   // sobe a cada gravação (o painel recarrega só quando muda)

  // Relógio: epoch = baseEpoch + (segundos ligado - baseSegundos).
  bool horaAjustada = false;
  uint32_t baseEpoch = 0;
  uint32_t baseSegundos = 0;
  int deslocamentoHoraMin = 0;

  // Número do dia (no fuso do painel) em que o epoch cai.
  long diaLocal(uint32_t epoch) {
    return ((long)epoch + (long)deslocamentoHoraMin * 60L) / 86400L;
  }

  String caminhoUsuario(uint16_t id) {
    return String(DIR_USUARIOS) + "/" + String(id) + ".tsv";
  }

  // id \t nome \t matricula \t curso \t dedo \t criado_em
  String linhaDoUsuario(const Usuario& u) {
    String s;
    s += String(u.id);            s += '\t';
    s += texto::limpar(u.nome, 60);      s += '\t';
    s += texto::limpar(u.matricula, 30); s += '\t';
    s += texto::limpar(u.curso, 40);     s += '\t';
    s += texto::limpar(u.dedo, 30);      s += '\t';
    s += String((unsigned long)u.criadoEm);      s += '\t';
    s += texto::limpar(u.tipo, 12);              s += '\t';
    s += String((unsigned)(u.presente ? 1 : 0)); s += '\t';
    s += String((unsigned long)u.ultimaMarca);
    s += '\n';
    return s;
  }

  bool usuarioDaLinha(const String& linha, Usuario& u) {
    String c[9];
    if (texto::tsvDividir(linha, c, 9) < 6) return false;

    long id = c[0].toInt();
    if (id <= 0) return false;

    u.id = (uint16_t)id;
    u.nome = c[1];
    u.matricula = c[2];
    u.curso = c[3];
    u.dedo = c[4];
    u.criadoEm = (uint32_t)strtoul(c[5].c_str(), nullptr, 10);
    u.tipo = c[6];   // arquivos antigos (6 colunas) ficam com tipo vazio e sem presença
    u.presente = (c[7].toInt() == 1) ? 1 : 0;
    u.ultimaMarca = (uint32_t)strtoul(c[8].c_str(), nullptr, 10);
    return true;
  }

  bool lerUsuario(const String& caminho, Usuario& u) {
    File f = LittleFS.open(caminho, "r");
    if (!f) return false;

    String linha = f.readStringUntil('\n');
    f.close();
    return usuarioDaLinha(linha, u);
  }

  void jsonUsuario(String& s, const Usuario& u) {
    s += "{\"id\":";            s += String(u.id);
    s += ",\"nome\":";          texto::jsonTexto(s, u.nome);
    s += ",\"matricula\":";     texto::jsonTexto(s, u.matricula);
    s += ",\"curso\":";         texto::jsonTexto(s, u.curso);
    s += ",\"dedo\":";          texto::jsonTexto(s, u.dedo);
    s += ",\"criadoEm\":";      s += String((unsigned long)u.criadoEm);
    s += ",\"tipo\":";          texto::jsonTexto(s, u.tipo);
    s += ",\"presente\":";      s += bancoEstaPresente(u) ? "true" : "false";
    s += ",\"ultimaMarca\":";   s += String((unsigned long)u.ultimaMarca);
    s += '}';
  }

  // Percorre a pasta de pessoas chamando "fazer" para cada uma (ordem qualquer).
  template <typename F>
  void paraCadaUsuario(F fazer) {
    File pasta = LittleFS.open(DIR_USUARIOS);
    if (!pasta || !pasta.isDirectory()) return;

    File arq = pasta.openNextFile();
    while (arq) {
      String linha;
      if (!arq.isDirectory()) linha = arq.readStringUntil('\n');
      arq.close();

      Usuario u;
      if (usuarioDaLinha(linha, u)) fazer(u);

      arq = pasta.openNextFile();
    }
    pasta.close();
  }

  // Conta as linhas de dados (sem o cabeçalho) de um arquivo de eventos.
  size_t contarLinhas(const char* caminho) {
    File f = LittleFS.open(caminho, "r");
    if (!f) return 0;

    size_t linhas = 0;
    uint8_t buf[256];
    int n;
    while ((n = f.read(buf, sizeof(buf))) > 0) {
      for (int i = 0; i < n; i++) if (buf[i] == '\n') linhas++;
    }
    f.close();
    return linhas > 0 ? linhas - 1 : 0;   // menos o cabeçalho
  }
}

bool bancoIniciar() {
  if (!LittleFS.begin(true)) {   // true = formata na primeira vez
    logSistema("[ERRO] Banco: nao foi possivel montar o LittleFS");
    montado = false;
    return false;
  }
  montado = true;

  if (!LittleFS.exists(DIR_USUARIOS)) LittleFS.mkdir(DIR_USUARIOS);

  totalUsuarios = 0;
  paraCadaUsuario([](const Usuario&) { totalUsuarios++; });

  logSistema("[BANCO] Pronto. Pessoas cadastradas: " + String(totalUsuarios));
  return true;
}

// ---------------------------------------------------------------- relógio

uint32_t bancoAgora() {
  if (!horaAjustada) return 0;
  return baseEpoch + (uint32_t)(millis() / 1000 - baseSegundos);
}

void bancoDefinirHora(uint32_t epoch, int deslocamentoMin) {
  if (epoch < EPOCH_MINIMO) return;

  baseEpoch = epoch;
  baseSegundos = millis() / 1000;
  deslocamentoHoraMin = constrain(deslocamentoMin, -14 * 60, 14 * 60);
  horaAjustada = true;
}

String bancoDataHora(uint32_t epoch) {
  if (epoch == 0) return "";

  time_t t = (time_t)((long)epoch + (long)deslocamentoHoraMin * 60L);
  struct tm* p = gmtime(&t);
  if (!p) return "";

  char buf[24];
  strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", p);
  return String(buf);
}

// ---------------------------------------------------------------- pessoas

uint16_t bancoTotalUsuarios() { return totalUsuarios; }
uint32_t bancoVersao() { return versaoDados; }

bool bancoSalvarUsuario(const Usuario& u) {
  if (!montado || u.id == 0) return false;

  String caminho = caminhoUsuario(u.id);
  bool existia = LittleFS.exists(caminho);

  File f = LittleFS.open(caminho, "w");
  if (!f) return false;

  String linha = linhaDoUsuario(u);
  f.print(linha);
  f.close();

  if (!existia) totalUsuarios++;
  versaoDados++;
  return true;
}

bool bancoRemoverUsuario(uint16_t id) {
  if (!montado) return false;

  String caminho = caminhoUsuario(id);
  if (!LittleFS.exists(caminho)) return false;
  if (!LittleFS.remove(caminho)) return false;

  if (totalUsuarios > 0) totalUsuarios--;
  versaoDados++;
  return true;
}

bool bancoBuscarUsuario(uint16_t id, Usuario& u) {
  if (!montado) return false;
  return lerUsuario(caminhoUsuario(id), u);
}

void bancoRemoverTodosUsuarios() {
  if (!montado) return;

  File pasta = LittleFS.open(DIR_USUARIOS);
  std::vector<String> caminhos;
  if (pasta && pasta.isDirectory()) {
    File arq = pasta.openNextFile();
    while (arq) {
      caminhos.push_back(String(arq.name()));
      arq.close();
      arq = pasta.openNextFile();
    }
    pasta.close();
  }

  for (auto& c : caminhos) {
    // name() pode vir com ou sem a pasta, conforme a versão do core.
    LittleFS.remove(c.startsWith("/") ? c : String(DIR_USUARIOS) + "/" + c);
  }
  totalUsuarios = 0;
  versaoDados++;
}

bool bancoGarantirUsuario(uint16_t id) {
  if (!montado || id == 0 || LittleFS.exists(caminhoUsuario(id))) return false;

  Usuario u;
  u.id = id;
  u.nome = "Sem nome (ID " + String(id) + ")";
  return bancoSalvarUsuario(u);
}

bool bancoEstaPresente(const Usuario& u) {
  if (!u.presente || u.ultimaMarca == 0 || !horaAjustada) return false;
  return diaLocal(u.ultimaMarca) == diaLocal(bancoAgora());
}

const char* bancoRegistrarPresenca(uint16_t id) {
  const uint32_t agora = bancoAgora();
  Usuario u;
  if (agora == 0 || !bancoBuscarUsuario(id, u)) return "";

  const bool hoje = u.ultimaMarca != 0 && diaLocal(u.ultimaMarca) == diaLocal(agora);
  if (hoje && agora - u.ultimaMarca < PRESENCA_INTERVALO_S) return "";   // leitura repetida

  const char* r;
  if (!hoje) {
    u.presente = 1;
    r = "entrada";
  } else if (!PRESENCA_ALTERNA) {
    return "";
  } else {
    u.presente = u.presente ? 0 : 1;
    r = u.presente ? "entrada" : "saida";
  }

  u.ultimaMarca = agora;
  bancoSalvarUsuario(u);
  return r;
}

String bancoNomeDoUsuario(uint16_t id) {
  Usuario u;
  if (bancoBuscarUsuario(id, u)) return u.nome;

  // A digital existe no sensor mas não há dados dela (cadastrada antes do banco existir):
  // cria um registro para ela aparecer na lista e poder ser renomeada no painel.
  u.id = id;
  u.nome = "Sem nome (ID " + String(id) + ")";
  bancoSalvarUsuario(u);
  return u.nome;
}

void bancoEnviarUsuariosJson(SaidaTexto saida) {
  saida("[");
  bool primeiro = true;

  paraCadaUsuario([&](const Usuario& u) {
    String s;
    if (!primeiro) s += ',';
    primeiro = false;
    jsonUsuario(s, u);
    saida(s);
  });

  saida("]");
}

void bancoEnviarUsuariosCsv(SaidaTexto saida) {
  saida("id;nome;matricula;curso;tipo;dedo;criado_em;criado_em_data;presente\n");

  paraCadaUsuario([&](const Usuario& u) {
    String s;
    s += String(u.id);                  s += ';';
    s += texto::csvCampo(u.nome);       s += ';';
    s += texto::csvCampo(u.matricula);  s += ';';
    s += texto::csvCampo(u.curso);      s += ';';
    s += texto::csvCampo(u.tipo);       s += ';';
    s += texto::csvCampo(u.dedo);       s += ';';
    s += String((unsigned long)u.criadoEm); s += ';';
    s += bancoDataHora(u.criadoEm);     s += ';';
    s += bancoEstaPresente(u) ? "sim" : "nao";
    s += '\n';
    saida(s);
  });
}

// ---------------------------------------------------------------- eventos

void bancoRegistrarEvento(const char* tipo, uint16_t id, const String& nome,
                          uint16_t confianca, const String& detalhe) {
  if (!montado) return;
  versaoDados++;

  size_t tamanho = 0;
  File atual = LittleFS.open(ARQ_EVENTOS, "r");
  if (atual) {
    tamanho = atual.size();
    atual.close();
  }

  // Arquivo grande demais: guarda como "antigo" e recomeça.
  if (tamanho > MAX_EVENTOS_BYTES) {
    LittleFS.remove(ARQ_EVENTOS_ANTIGO);
    LittleFS.rename(ARQ_EVENTOS, ARQ_EVENTOS_ANTIGO);
    tamanho = 0;
  }

  File f = LittleFS.open(ARQ_EVENTOS, "a");
  if (!f) {
    logSistema("[ERRO] Banco: falha ao gravar evento");
    return;
  }

  if (tamanho == 0) {
    f.print(CABECALHO_EVENTOS);
    f.print('\n');
  }

  uint32_t agora = bancoAgora();

  String linha;
  linha += String((unsigned long)agora);                 linha += ';';
  linha += bancoDataHora(agora);                         linha += ';';
  linha += String((unsigned long)(millis() / 1000));     linha += ';';
  linha += tipo;                                         linha += ';';
  linha += String(id);                                   linha += ';';
  linha += texto::csvCampo(nome);                        linha += ';';
  linha += String(confianca);                            linha += ';';
  linha += texto::csvCampo(detalhe);
  linha += '\n';

  f.print(linha);
  f.close();
}

void bancoEnviarEventosJson(uint16_t limite, SaidaTexto saida) {
  saida("[");

  size_t total = contarLinhas(ARQ_EVENTOS);
  size_t pular = total > limite ? total - limite : 0;

  File f = LittleFS.open(ARQ_EVENTOS, "r");
  if (f) {
    bool primeiro = true;
    size_t indice = 0;

    while (f.available()) {
      String linha = f.readStringUntil('\n');
      if (linha.length() == 0 || linha.startsWith("epoch;")) continue;   // cabeçalho

      if (indice++ < pular) continue;

      // epoch;data_hora;uptime_s;tipo;id;nome;confianca;detalhe
      String c[8];
      if (texto::csvDividir(linha, c, 8) < 7) continue;

      String s;
      if (!primeiro) s += ',';
      primeiro = false;

      s += "{\"t\":";   s += String(c[0].toInt());
      s += ",\"up\":";  s += String(c[2].toInt());
      s += ",\"tipo\":"; texto::jsonTexto(s, c[3]);
      s += ",\"id\":";  s += String(c[4].toInt());
      s += ",\"nome\":"; texto::jsonTexto(s, c[5]);
      s += ",\"c\":";   s += String(c[6].toInt());
      s += ",\"d\":";   texto::jsonTexto(s, c[7]);
      s += '}';
      saida(s);
    }
    f.close();
  }

  saida("]");
}

void bancoEnviarEventosCsv(SaidaTexto saida) {
  File f = LittleFS.open(ARQ_EVENTOS, "r");

  if (!f || f.size() == 0) {
    saida(String(CABECALHO_EVENTOS) + "\n");
    if (f) f.close();
    return;
  }

  char buf[257];
  int n;
  while ((n = f.read((uint8_t*)buf, sizeof(buf) - 1)) > 0) {
    buf[n] = 0;
    saida(String(buf));
  }
  f.close();
}

void bancoLimparEventos() {
  if (!montado) return;
  versaoDados++;
  LittleFS.remove(ARQ_EVENTOS);
  LittleFS.remove(ARQ_EVENTOS_ANTIGO);
}
