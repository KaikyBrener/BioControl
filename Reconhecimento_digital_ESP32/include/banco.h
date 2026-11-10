
#pragma once

#include <Arduino.h>

// "Banco de dados" do projeto, guardado em arquivos no LittleFS do ESP32:
//
//   /u/<id>.tsv    -> uma pessoa por arquivo (id = ID da digital dentro do sensor)
//   /eventos.csv   -> histórico: uma linha por acesso, negação, cadastro, exclusão...
//
// Os dois podem ser baixados pelo painel (CSV com ';', abre direto no Excel) e usados
// em Power BI, Grafana, SQLite etc. Gravar um novo firmware NÃO apaga estes dados.

struct Usuario {
  uint16_t id = 0;        // ID da digital no sensor
  String nome;
  String matricula;
  String curso;
  String dedo;            // ex.: "Polegar direito"
  uint32_t criadoEm = 0;  // epoch; 0 = relógio ainda não ajustado
  String tipo;            // "aluno", "professor" ou "" (não informado)
  uint8_t presente = 0;   // última marcação de presença: 1 = entrada, 0 = saída
  uint32_t ultimaMarca = 0;  // epoch da última marcação (0 = nunca)
};

// Quem recebe o texto enviado aos poucos (a rota HTTP passa uma função que envia
// cada pedaço ao navegador, sem montar a resposta inteira na memória).
typedef void (*SaidaTexto)(const String&);

// Muda a cada gravação (pessoa ou evento). O painel só recarrega a lista quando este número muda.
uint32_t bancoVersao();

bool bancoIniciar();   // monta o LittleFS; false se não foi possível

// ---- Relógio ----
// O ESP32 não tem internet no modo ponto de acesso: o painel envia a hora do aparelho.
uint32_t bancoAgora();                                       // epoch atual, ou 0 se não ajustado
void bancoDefinirHora(uint32_t epoch, int deslocamentoMin);  // deslocamentoMin: fuso (ex.: -180)
String bancoDataHora(uint32_t epoch);                        // "2026-10-27 14:05:09" (hora local) ou ""

// ---- Pessoas ----
bool bancoSalvarUsuario(const Usuario& u);       // cria ou atualiza pelo ID
bool bancoRemoverUsuario(uint16_t id);
void bancoRemoverTodosUsuarios();                // apaga todos os registros de pessoas
bool bancoGarantirUsuario(uint16_t id);          // cria "Sem nome (ID n)" se não existir; true se criou
bool bancoEstaPresente(const Usuario& u);        // última marcação de HOJE foi entrada
// Marca presença ao reconhecer a pessoa. Retorna "entrada", "saida" ou "" (leitura repetida
// em menos de PRESENCA_INTERVALO_S, relógio não ajustado ou pessoa desconhecida).
const char* bancoRegistrarPresenca(uint16_t id);
bool bancoBuscarUsuario(uint16_t id, Usuario& u);
String bancoNomeDoUsuario(uint16_t id);          // cria "Sem nome (ID n)" se a digital existe só no sensor
uint16_t bancoTotalUsuarios();
void bancoEnviarUsuariosJson(SaidaTexto saida);  // [{"id":1,"nome":...}, ...]
void bancoEnviarUsuariosCsv(SaidaTexto saida);

// ---- Eventos ----
// tipo: reconhecido (detalhe "entrada"/"saida") | negado | cadastro | cadastro_falha |
//       cadastro_cancelado | cadastro_expirado | exclusao | sincronizacao | sensor_perdido |
//       sensor_conectado
void bancoRegistrarEvento(const char* tipo, uint16_t id, const String& nome,
                          uint16_t confianca, const String& detalhe = "");

// Os últimos "limite" eventos em JSON: [{"t":epoch,"up":s,"tipo":"..","id":n,"nome":"..","c":n,"d":".."}]
void bancoEnviarEventosJson(uint16_t limite, SaidaTexto saida);
void bancoEnviarEventosCsv(SaidaTexto saida);    // arquivo inteiro (cabeçalho + linhas)
void bancoLimparEventos();
