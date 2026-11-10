// Compila o arquivo do firmware como unidade própria para os testes no PC.
#include "../../src/servidor_web.cpp"

// Permite aos testes chamar as rotas sem abrir uma porta de rede.
WebServer& servidorParaTeste() { return servidor; }
