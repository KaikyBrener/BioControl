
#pragma once

// Controle do ciclo de cadastro no ESP32.
//
// O firmware é a autoridade sobre o modo e sobre o prazo de 30 s. A página web e o
// botão físico só fazem pedidos (solicitar/cancelar); nunca definem modoAtual direto.
// Detalhes das regras em maquina_cadastro.h.
//
// Este módulo também é a ÚNICA porta de saída de uma tentativa: sucesso, falha, cancelamento
// e prazo passam por aqui, e é aqui que a pessoa é gravada no banco e o evento é registrado.

#include <Arduino.h>
#include "maquina_cadastro.h"
#include "banco.h"

// Informa se o leitor biométrico está respondendo.
void definirSensorDisponivel(bool disponivel);
bool sensorDisponivel();

// Pede um cadastro de até 30 s. "origem" aparece nos logs ("painel", "botao").
// "dados" = quem está sendo cadastrado (nome, matrícula...); nullptr = sem dados
// (a pessoa fica como "Sem nome (ID n)" e pode ser renomeada na tela Digitais).
cadastro::Pedido solicitarCadastro(const char* origem, const Usuario* dados = nullptr);

// Cancelamento explícito: encerra o cadastro em andamento e volta ao reconhecimento.
// É a única forma de o usuário encerrar a tentativa antes do fim. false se não havia
// cadastro ativo (inclusive quando o prazo acabou um instante antes).
bool cancelarCadastro(const char* origem);

// Encerra o cadastro com o resultado real do sensor (SUCESSO ou FALHA) e volta ao reconhecimento.
// "motivo": texto curto fixo (ex.: "digitais_diferentes"); "id": ID gravado no sucesso
// (ou o ID já existente, no motivo "digital_ja_cadastrada").
void concluirCadastro(cadastro::Resultado resultado, const char* motivo, uint16_t id = 0);

// Informa a etapa atual do procedimento (aparece em /api/status).
void definirEtapaCadastro(cadastro::Etapa etapa);

bool cadastroEmAndamento();

// Número da tentativa atual (muda a cada novo pedido aceito).
uint32_t tentativaCadastro();

// Verifica o prazo. Chamada dentro de processarServicosSistema(), que roda em todo loop().
// Ao esgotar os 30 s, volta ao reconhecimento e registra no log.
void atualizarOperacao();

// Monta o JSON de /api/status em "destino". Não altera nenhum estado.
// "extras": campos já formatados para acrescentar (ex.: "\"uptimeS\":12,\"clientes\":1"), ou "".
size_t montarStatusJson(char* destino, size_t tamanho, const char* extras = "");
