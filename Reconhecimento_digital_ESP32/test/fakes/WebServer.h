#pragma once
// Só para conferir que servidor_web.cpp compila no PC. Guarda as rotas; não atende HTTP.
#include "Arduino.h"
#include <functional>
#include <map>
#define HTTP_GET 1
#define HTTP_POST 3
#define CONTENT_LENGTH_UNKNOWN ((size_t)-1)
typedef std::function<void(void)> THandlerFunction;
class WebServer {
 public:
  WebServer(int) {}
  void on(const char* uri, int metodo, THandlerFunction f) { rotas[std::to_string(metodo) + uri] = f; }
  void onNotFound(THandlerFunction f) { naoEncontrado = f; }
  void begin() {}
  void handleClient() {}
  void collectHeaders(const char**, size_t) {}
  void sendHeader(const String& n, const String& v) { respostaHeaders[n.std()] = v.std(); }
  void setContentLength(size_t) {}
  void send(int c, const char* t, const String& corpo) { codigo = c; tipo = t; resposta = corpo.std(); }
  void send(int c) { codigo = c; resposta = ""; }
  void send_P(int c, const char* t, const char* d, size_t n) { codigo = c; tipo = t; resposta.assign(d, n); }
  void sendContent(const String& s) { resposta += s.std(); }
  String arg(const String& n) { return args.count(n.std()) ? String(args[n.std()]) : String(""); }
  bool hasArg(const String& n) { return args.count(n.std()) > 0; }
  String header(const String& n) { return headers.count(n.std()) ? String(headers[n.std()]) : String(""); }

  // --- para os testes ---
  std::map<std::string, THandlerFunction> rotas;
  THandlerFunction naoEncontrado;
  std::map<std::string, std::string> args;
  std::map<std::string, std::string> headers;   // cabeçalhos da requisição (ex.: Cookie)
  std::map<std::string, std::string> respostaHeaders;
  int codigo = 0; std::string tipo, resposta;
};
