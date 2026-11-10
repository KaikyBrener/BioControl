#pragma once

#include <Arduino.h>

// Senha de administrador do painel (editar, excluir, sincronizar, apagar histórico, LEDs).
// Segurança básica para uma demonstração: a senha trafega em HTTP simples dentro da rede
// Wi-Fi do ESP32, então protege contra curiosos, não contra quem escuta a rede.
// Cadastrar, ver listas e dashboards continuam livres.

enum class LoginResultado { OK, SENHA_ERRADA, BLOQUEADO };

void adminIniciar();                                     // lê a senha salva (ou usa SENHA_ADMIN_PADRAO)
LoginResultado adminLogin(const String& senha, String& token);   // OK: "token" vai no cookie
bool adminValido(const String& cabecalhoCookie);         // o cookie "bc_sessao" é de uma sessão ativa?
void adminSair(const String& cabecalhoCookie);
bool adminDefinirSenha(const String& nova);              // 4 a 32 caracteres; encerra as outras sessões
bool adminSenhaPadrao();                                 // ainda é a senha de fábrica?
