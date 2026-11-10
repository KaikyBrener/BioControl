#include <LittleFS.h>

#include "admin.h"
#include "config.h"
#include "log_sistema.h"

namespace {
  constexpr const char* ARQ_SENHA = "/admin.cfg";
  constexpr const char* NOME_COOKIE = "bc_sessao";
  constexpr size_t MAX_SESSOES = 4;
  constexpr uint8_t MAX_ERROS = 5;
  constexpr uint32_t BLOQUEIO_MS = 30000;

  String senhaAtual = SENHA_ADMIN_PADRAO;
  bool padrao = true;
  String sessoes[MAX_SESSOES];
  size_t proxima = 0;
  uint8_t erros = 0;
  uint32_t bloqueadoAte = 0;
  bool bloqueado = false;

  // Valor do cookie "bc_sessao" dentro do cabeçalho "Cookie: a=1; bc_sessao=xyz; b=2".
  String valorDoCookie(const String& cabecalho) {
    String chave = String(NOME_COOKIE) + "=";
    int i = 0;
    while (i >= 0 && i < (int)cabecalho.length()) {
      int fim = cabecalho.indexOf(';', i);
      String parte = cabecalho.substring(i, fim < 0 ? cabecalho.length() : fim);
      parte.trim();
      if (parte.startsWith(chave)) return parte.substring(chave.length());
      i = fim < 0 ? -1 : fim + 1;
    }
    return "";
  }

  String novoToken() {
    char buf[33];
    for (int i = 0; i < 4; i++) snprintf(buf + i * 8, 9, "%08x", (unsigned)esp_random());
    return String(buf);
  }

  void encerrarSessoes() {
    for (size_t i = 0; i < MAX_SESSOES; i++) sessoes[i] = "";
  }
}

void adminIniciar() {
  senhaAtual = SENHA_ADMIN_PADRAO;
  padrao = true;

  File f = LittleFS.open(ARQ_SENHA, "r");
  if (f) {
    String s = f.readStringUntil('\n');
    f.close();
    s.trim();
    if (s.length() >= 4) { senhaAtual = s; padrao = false; }
  }
}

LoginResultado adminLogin(const String& senha, String& token) {
  const uint32_t agora = millis();

  if (bloqueado) {
    if ((int32_t)(agora - bloqueadoAte) < 0) return LoginResultado::BLOQUEADO;
    bloqueado = false;
    erros = 0;
  }

  if (senha != senhaAtual) {
    if (++erros >= MAX_ERROS) {
      bloqueado = true;
      bloqueadoAte = agora + BLOQUEIO_MS;
      logSistema("[WEB] Login bloqueado por 30 s (muitas senhas erradas)");
    }
    return LoginResultado::SENHA_ERRADA;
  }

  erros = 0;
  token = novoToken();
  sessoes[proxima] = token;
  proxima = (proxima + 1) % MAX_SESSOES;
  logSistema("[WEB] Administrador entrou");
  return LoginResultado::OK;
}

bool adminValido(const String& cabecalhoCookie) {
  String t = valorDoCookie(cabecalhoCookie);
  if (t.length() < 16) return false;

  for (size_t i = 0; i < MAX_SESSOES; i++) {
    if (sessoes[i].length() && sessoes[i] == t) return true;
  }
  return false;
}

void adminSair(const String& cabecalhoCookie) {
  String t = valorDoCookie(cabecalhoCookie);
  if (t.length() < 16) return;
  for (size_t i = 0; i < MAX_SESSOES; i++) {
    if (sessoes[i] == t) sessoes[i] = "";
  }
}

bool adminDefinirSenha(const String& nova) {
  String s = nova;
  s.trim();
  if (s.length() < 4 || s.length() > 32) return false;

  File f = LittleFS.open(ARQ_SENHA, "w");
  if (!f) return false;
  f.print(s + "\n");
  f.close();

  senhaAtual = s;
  padrao = false;
  encerrarSessoes();   // quem entrou com a senha antiga precisa entrar de novo
  return true;
}

bool adminSenhaPadrao() { return padrao; }
