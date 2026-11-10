
#pragma once

// Procedimento do sensor para cadastrar uma digital (uma etapa por volta do loop, sem travar
// o servidor web, o botão nem o prazo de 30 s). O ciclo de vida da tentativa (prazo,
// cancelamento, resultado, gravação da pessoa) fica em operacao_cadastro.h.
void executarCadastro();
