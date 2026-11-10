
#pragma once

// Chamado ao (re)entrar no modo RECONHECIMENTO: ao ligar, depois de um cadastro e quando o
// sensor volta. Espera o dedo sair do sensor antes de ler de novo.
void reconhecimentoReiniciar();

// Um passo por volta do loop, sem travar.
void executarReconhecimento();
