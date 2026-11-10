
#pragma once

// Pequenas funções de texto usadas pelo "banco" e pelas rotas da API.
// (Sem bibliotecas externas: o JSON e o CSV deste projeto são simples o bastante.)

#include <Arduino.h>

namespace texto {

// Tira quebras de linha e tabulação, apara as pontas e limita o tamanho em bytes
// (sem cortar um caractere UTF-8 no meio).
inline String limpar(String t, size_t maximo) {
  t.replace("\r", " ");
  t.replace("\n", " ");
  t.replace("\t", " ");
  t.trim();

  if (t.length() > maximo) {
    size_t n = maximo;
    while (n > 0 && (((uint8_t)t[n]) & 0xC0) == 0x80) n--;   // não parar no meio de um caractere
    t = t.substring(0, n);
    t.trim();
  }
  return t;
}

// Acrescenta "t" a "destino" como texto JSON (com aspas e escapes).
inline void jsonTexto(String& destino, const String& t) {
  destino += '"';

  for (size_t i = 0; i < t.length(); i++) {
    char c = t[i];

    switch (c) {
      case '"':  destino += "\\\""; break;
      case '\\': destino += "\\\\"; break;
      case '\n': destino += "\\n"; break;
      case '\r': destino += "\\r"; break;
      case '\t': destino += "\\t"; break;
      default:
        if ((uint8_t)c >= 0x20) destino += c;
        break;
    }
  }

  destino += '"';
}

// Campo de CSV (separador ';', o que o Excel em português abre direto).
inline String csvCampo(const String& t) {
  bool precisa = t.indexOf(';') >= 0 || t.indexOf('"') >= 0 ||
                 t.indexOf('\n') >= 0 || t.indexOf('\r') >= 0;
  if (!precisa) return t;

  String r = "\"";
  for (size_t i = 0; i < t.length(); i++) {
    if (t[i] == '"') r += '"';
    r += t[i];
  }
  r += '"';
  return r;
}

// Divide uma linha de CSV (separador ';', aspas como no Excel) em até "max" campos.
// Retorna quantos campos encontrou.
inline int csvDividir(const String& linha, String* campos, int max) {
  int n = 0;
  String atual;
  bool aspas = false;

  for (size_t i = 0; i <= linha.length(); i++) {
    bool fim = (i == linha.length());
    char c = fim ? ';' : linha[i];

    if (!fim && aspas) {
      if (c == '"') {
        if (i + 1 < linha.length() && linha[i + 1] == '"') { atual += '"'; i++; }
        else aspas = false;
      } else {
        atual += c;
      }
    } else if (!fim && c == '"') {
      aspas = true;
    } else if (c == ';') {
      if (n < max) campos[n] = atual;
      n++;
      atual = "";
    } else if (c != '\r') {
      atual += c;
    }
  }

  return n < max ? n : max;
}

// Divide por tabulação (formato dos arquivos de usuários).
inline int tsvDividir(const String& linha, String* campos, int max) {
  int n = 0;
  String atual;

  for (size_t i = 0; i <= linha.length(); i++) {
    char c = (i == linha.length()) ? '\t' : linha[i];

    if (c == '\t') {
      if (n < max) campos[n] = atual;
      n++;
      atual = "";
    } else if (c != '\r' && c != '\n') {
      atual += c;
    }
  }

  return n < max ? n : max;
}

}  // namespace texto
