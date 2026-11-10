#pragma once

#include <Arduino.h>

// Tarefas longas no sensor, feitas aos poucos (um passo por volta do loop, só no modo
// reconhecimento), para não travar a leitura nem o painel:
//   - sincronizar: varre os IDs do sensor e cria "Sem nome (ID n)" para digitais sem dono;
//   - excluir várias: apaga uma lista de digitais do sensor e do banco.

enum class Manutencao : uint8_t { NENHUMA, SINCRONIZAR, EXCLUIR };
enum class ResultadoManutencao : uint8_t { NENHUM, OK, ERRO };

constexpr size_t MAX_LISTA_EXCLUSAO = 256;

bool manutencaoSincronizar();                              // false se já há uma tarefa
bool manutencaoExcluir(const uint16_t* ids, size_t n);     // false se já há tarefa ou n inválido
void manutencaoPasso();                                    // chamar a cada volta do loop (modo reconhecimento)
bool manutencaoApagarTudo();                               // imediato: esvazia o sensor e o banco

Manutencao manutencaoAtual();
uint16_t manutencaoFeitos();
uint16_t manutencaoTotal();
uint16_t manutencaoNovas();          // sincronizar: pessoas criadas; excluir: digitais apagadas
ResultadoManutencao manutencaoResultado();
