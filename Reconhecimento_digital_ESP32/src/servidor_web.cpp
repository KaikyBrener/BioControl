#include <WiFi.h>
#include <WebServer.h>

#include "config.h"
#include "servidor_web.h"
#include "log_sistema.h"
#include "operacao_cadastro.h"
#include "banco.h"
#include "led_rgb.h"
#include "sensor_leitor.h"
#include "admin.h"
#include "manutencao.h"
#include "texto_util.h"

// Painel (HTML/CSS/JS) já minificado e comprimido com gzip.
// Gerado por tools/gerar_web.py a partir da pasta web/. Não edite à mão.
#include "web_assets.h"

namespace {
    WebServer servidor(80);

    const char* NOME_REDE = "Biometria-ESP32";

    // Troque por uma senha própria com pelo menos 8 caracteres.
    const char* SENHA_REDE = "BioESP32-2026";

    // index.html é revalidado sempre (no-cache + ETag).
    // app.css e app.js têm a versão no nome (?v=hash), então podem ficar em cache por 1 ano.
    const char* CACHE_PAGINA = "no-cache";
    const char* CACHE_RECURSO = "public, max-age=31536000, immutable";

    // ---------------------------------------------------------------- utilidades

    void enviarArquivo(const char* tipo, const uint8_t* dados, size_t tamanho,
                       const char* etag, const char* cache) {
        servidor.sendHeader("Cache-Control", cache);
        servidor.sendHeader("ETag", etag);

        if (servidor.header("If-None-Match") == etag) {
            servidor.send(304);
            return;
        }

        servidor.sendHeader("Content-Encoding", "gzip");
        servidor.send_P(200, tipo, reinterpret_cast<const char*>(dados), tamanho);
    }

    // {"mensagem": "...", "codigo": "..."}  (o painel mostra a mensagem e decide pelo código)
    void responder(int http, const char* mensagem, const char* codigo = nullptr) {
        String json = "{\"mensagem\":";
        texto::jsonTexto(json, mensagem);

        if (codigo) {
            json += ",\"codigo\":";
            texto::jsonTexto(json, codigo);
        }

        json += '}';
        servidor.send(http, "application/json", json);
    }

    // Resposta enviada aos poucos (listas grandes não precisam caber na memória de uma vez).
    void saidaHttp(const String& pedaco) { servidor.sendContent(pedaco); }

    void iniciarResposta(const char* tipo, const char* nomeArquivo = nullptr, bool comBom = false) {
        servidor.sendHeader("Cache-Control", "no-store");

        if (nomeArquivo) {
            servidor.sendHeader("Content-Disposition",
                                String("attachment; filename=") + nomeArquivo);
        }

        servidor.setContentLength(CONTENT_LENGTH_UNKNOWN);
        servidor.send(200, tipo, "");

        // O Excel só reconhece acentos em UTF-8 quando o arquivo começa com este marcador.
        if (comBom) servidor.sendContent("\xEF\xBB\xBF");
    }

    void finalizarResposta() { servidor.sendContent(""); }

    // ---------------------------------------------------------------- administrador

    bool eAdmin() { return adminValido(servidor.header("Cookie")); }

    // Rotas que alteram ou apagam dados exigem a sessão de administrador.
    bool exigirAdmin() {
        if (eAdmin()) return true;
        responder(401, "Entre como administrador para fazer isto.", "nao_autorizado");
        return false;
    }

    String tipoValido(String t) {
        t.trim();
        t.toLowerCase();
        return (t == "aluno" || t == "professor") ? t : String("");
    }

    void receberLogin() {
        String token;

        switch (adminLogin(servidor.arg("senha"), token)) {
            case LoginResultado::OK: {
                servidor.sendHeader("Set-Cookie", "bc_sessao=" + token + "; Path=/; SameSite=Strict; HttpOnly");
                String json = String("{\"mensagem\":\"Administrador autenticado.\",\"codigo\":\"ok\",\"senhaPadrao\":") +
                              (adminSenhaPadrao() ? "true" : "false") + "}";
                servidor.sendHeader("Cache-Control", "no-store");
                servidor.send(200, "application/json", json);
                break;
            }
            case LoginResultado::BLOQUEADO:
                responder(429, "Muitas tentativas. Aguarde 30 segundos.", "bloqueado");
                break;
            default:
                responder(401, "Senha incorreta.", "senha_incorreta");
                break;
        }
    }

    void receberLogout() {
        adminSair(servidor.header("Cookie"));
        servidor.sendHeader("Set-Cookie", "bc_sessao=; Path=/; Max-Age=0");
        responder(200, "Sessão encerrada.", "ok");
    }

    void receberNovaSenha() {
        if (!exigirAdmin()) return;

        if (!adminDefinirSenha(servidor.arg("nova"))) {
            responder(400, "A senha precisa ter de 4 a 32 caracteres.", "senha_invalida");
            return;
        }
        servidor.sendHeader("Set-Cookie", "bc_sessao=; Path=/; Max-Age=0");
        responder(200, "Senha alterada. Entre de novo.", "ok");
    }

    // ---------------------------------------------------------------- status, logs, hora

    // Somente leitura: consultar o status nunca altera o modo de operação.
    void enviarStatus() {
        char extras[400];
        snprintf(extras, sizeof(extras),
                 "\"uptimeS\":%lu,\"clientes\":%d,\"usuarios\":%u,\"templates\":%d,"
                 "\"capacidade\":%u,\"hora\":%lu,\"versao\":%lu,\"admin\":%s,"
                 "\"manut\":%u,\"manutFeito\":%u,\"manutTotal\":%u,\"manutNovas\":%u,"
                 "\"manutResultado\":\"%s\"",
                 (unsigned long)(millis() / 1000),
                 (int)WiFi.softAPgetStationNum(),
                 (unsigned)bancoTotalUsuarios(),
                 sensorTemplates(),
                 (unsigned)capacidadeSensor(),
                 (unsigned long)bancoAgora(),
                 (unsigned long)bancoVersao(),
                 eAdmin() ? "true" : "false",
                 (unsigned)manutencaoAtual(),
                 (unsigned)manutencaoFeitos(),
                 (unsigned)manutencaoTotal(),
                 (unsigned)manutencaoNovas(),
                 manutencaoResultado() == ResultadoManutencao::OK ? "ok" :
                 manutencaoResultado() == ResultadoManutencao::ERRO ? "erro" : "nenhum");

        char json[760];

        servidor.sendHeader("Cache-Control", "no-store");

        if (montarStatusJson(json, sizeof(json), extras) == 0) {
            servidor.send(500, "application/json", "{\"mensagem\":\"Falha ao montar o status.\"}");
            return;
        }

        servidor.send(200, "application/json", json);
    }

    // O painel informa a hora do aparelho: é ela que dá data aos eventos.
    void receberHora() {
        uint32_t epoch = (uint32_t)strtoul(servidor.arg("epoch").c_str(), nullptr, 10);

        if (epoch == 0) {
            responder(400, "Hora inválida.", "hora_invalida");
            return;
        }

        bancoDefinirHora(epoch, (int)servidor.arg("tz").toInt());
        responder(200, "Hora sincronizada.", "ok");
    }

    // ---------------------------------------------------------------- cadastro

    void responderPedido(cadastro::Pedido pedido) {
        switch (pedido) {
            case cadastro::Pedido::INICIADO:
                responder(200, "Cadastro iniciado. Você tem 30 segundos.", "iniciado");
                break;

            case cadastro::Pedido::EM_ANDAMENTO:
                responder(409, "Já existe um cadastro em andamento.", "em_andamento");
                break;

            case cadastro::Pedido::SENSOR_INDISPONIVEL:
                responder(503, "Leitor biométrico indisponível.", "sensor_indisponivel");
                break;
        }
    }

    void receberMudancaModo() {
        if (!servidor.hasArg("modo")) {
            responder(400, "Modo não informado.");
            return;
        }

        String novoModo = servidor.arg("modo");

        // "cadastro" é um pedido de operação temporária: o firmware controla o prazo
        // de 30 s e volta sozinho ao reconhecimento. Sem dados da pessoa (ela fica como
        // "Sem nome" e pode ser renomeada na tela Digitais).
        if (novoModo == "cadastro") {
            responderPedido(solicitarCadastro("painel"));
        }
        // O modo não pode ser trocado à mão durante o cadastro: a tentativa só termina por
        // sucesso, falha, prazo ou pelo cancelamento explícito (POST /api/cadastro/cancelar).
        else if (novoModo == "reconhecimento") {
            if (cadastroEmAndamento()) {
                logSistema("[WEB] Troca de modo recusada: cadastro em andamento");
                responder(409, "Há um cadastro em andamento. Use Cancelar cadastro.",
                          "cadastro_em_andamento");
            } else {
                // Já está em reconhecimento: nada a fazer.
                responder(200, "Modo de reconhecimento ativado.");
            }
        }
        else {
            responder(400, "Modo inválido.");
        }
    }

    // Pedido de cadastro COM os dados da pessoa (formulário do painel).
    void receberCadastro() {
        Usuario dados;
        dados.nome = texto::limpar(servidor.arg("nome"), 60);
        dados.matricula = texto::limpar(servidor.arg("matricula"), 30);
        dados.curso = texto::limpar(servidor.arg("curso"), 40);
        dados.dedo = texto::limpar(servidor.arg("dedo"), 30);
        dados.tipo = tipoValido(servidor.arg("tipo"));

        if (dados.nome.length() == 0) {
            responder(400, "Informe o nome da pessoa.", "nome_obrigatorio");
            return;
        }

        responderPedido(solicitarCadastro("painel", &dados));
    }

    // Cancelamento explícito. Só tem efeito se existir um cadastro ativo.
    void receberCancelamentoCadastro() {
        if (cancelarCadastro("painel")) {
            responder(200, "Cadastro cancelado. Leitor em reconhecimento.", "cancelado");
        } else {
            responder(409, "Não há cadastro em andamento.", "sem_cadastro");
        }
    }

    // ---------------------------------------------------------------- pessoas

    void receberEdicaoUsuario() {
        if (!exigirAdmin()) return;

        uint16_t id = (uint16_t)servidor.arg("id").toInt();
        Usuario u;

        if (id == 0 || !bancoBuscarUsuario(id, u)) {
            responder(404, "Pessoa não encontrada.", "nao_encontrado");
            return;
        }

        if (servidor.hasArg("nome")) {
            String nome = texto::limpar(servidor.arg("nome"), 60);

            if (nome.length() == 0) {
                responder(400, "O nome não pode ficar vazio.", "nome_obrigatorio");
                return;
            }
            u.nome = nome;
        }
        if (servidor.hasArg("matricula")) u.matricula = texto::limpar(servidor.arg("matricula"), 30);
        if (servidor.hasArg("curso"))     u.curso     = texto::limpar(servidor.arg("curso"), 40);
        if (servidor.hasArg("dedo"))      u.dedo      = texto::limpar(servidor.arg("dedo"), 30);
        if (servidor.hasArg("tipo"))      u.tipo      = tipoValido(servidor.arg("tipo"));

        if (bancoSalvarUsuario(u)) responder(200, "Dados atualizados.", "ok");
        else                       responder(500, "Falha ao gravar.", "erro_gravar");
    }

    void receberExclusaoUsuario() {
        if (!exigirAdmin()) return;

        uint16_t id = (uint16_t)servidor.arg("id").toInt();

        if (id == 0) {
            responder(400, "ID inválido.", "id_invalido");
            return;
        }
        if (!sensorDisponivel()) {
            responder(503, "Leitor biométrico indisponível.", "sensor_indisponivel");
            return;
        }
        if (cadastroEmAndamento()) {
            responder(409, "Termine ou cancele o cadastro antes de excluir.", "cadastro_em_andamento");
            return;
        }

        uint8_t r = finger.deleteModel(id);

        if (r != FINGERPRINT_OK) {
            responder(500, "O leitor não conseguiu apagar a digital.", "erro_sensor");
            return;
        }

        Usuario u;
        String nome = bancoBuscarUsuario(id, u) ? u.nome : String("");

        bancoRemoverUsuario(id);
        bancoRegistrarEvento("exclusao", id, nome, 0);
        sensorAtualizarContagem();
        logSistema("[WEB] Digital excluida: ID " + String(id));

        responder(200, "Digital excluída.", "ok");
    }

    // Confere se dá para começar uma tarefa longa no sensor; responde e retorna false se não.
    bool podeManutencao() {
        if (!sensorDisponivel()) {
            responder(503, "Leitor biométrico indisponível.", "sensor_indisponivel");
            return false;
        }
        if (cadastroEmAndamento()) {
            responder(409, "Termine ou cancele o cadastro antes.", "cadastro_em_andamento");
            return false;
        }
        if (manutencaoAtual() != Manutencao::NENHUMA) {
            responder(409, "O leitor está ocupado com outra tarefa. Aguarde terminar.", "manutencao_em_andamento");
            return false;
        }
        return true;
    }

    void receberExclusaoLote() {
        if (!exigirAdmin() || !podeManutencao()) return;

        static uint16_t ids[MAX_LISTA_EXCLUSAO];
        size_t n = 0;
        const String lista = servidor.arg("ids");
        int i = 0;

        while (i < (int)lista.length() && n < MAX_LISTA_EXCLUSAO) {
            int fim = lista.indexOf(',', i);
            long id = lista.substring(i, fim < 0 ? lista.length() : fim).toInt();
            if (id > 0 && id <= 65535) ids[n++] = (uint16_t)id;
            if (fim < 0) break;
            i = fim + 1;
        }

        if (n == 0 || !manutencaoExcluir(ids, n)) {
            responder(400, "Nenhuma digital válida para excluir.", "lista_invalida");
            return;
        }
        responder(200, "Excluindo as digitais selecionadas.", "iniciado");
    }

    void receberExclusaoTotal() {
        if (!exigirAdmin() || !podeManutencao()) return;

        if (servidor.arg("confirmar") != "APAGAR") {
            responder(400, "Confirmação ausente.", "confirmacao");
            return;
        }
        if (!manutencaoApagarTudo()) {
            responder(500, "O leitor não conseguiu apagar as digitais.", "erro_sensor");
            return;
        }
        responder(200, "Todas as digitais foram apagadas.", "ok");
    }

    void receberSincronizacao() {
        if (!exigirAdmin() || !podeManutencao()) return;

        if (!manutencaoSincronizar()) {
            responder(409, "Não foi possível iniciar a sincronização.", "manutencao_em_andamento");
            return;
        }
        responder(200, "Sincronizando com o leitor.", "iniciado");
    }

    // ---------------------------------------------------------------- LEDs

    void receberConfigLed() {
        if (!exigirAdmin()) return;

        const size_t n = ledQuantidade();

        // Confere tudo antes de alterar qualquer coisa.
        for (size_t i = 0; i < n; i++) {
            String chave = ledChaveDe(i);

            if (!servidor.hasArg("cor_" + chave)) continue;
            if (!ledValido(servidor.arg("cor_" + chave), servidor.arg("efeito_" + chave))) {
                responder(400, "Cor ou efeito inválido.", "led_invalido");
                return;
            }
        }

        for (size_t i = 0; i < n; i++) {
            String chave = ledChaveDe(i);

            if (!servidor.hasArg("cor_" + chave)) continue;
            ledDefinir(chave, servidor.arg("cor_" + chave), servidor.arg("efeito_" + chave),
                       (int)servidor.arg("int_" + chave).toInt());
        }

        if (ledSalvar()) responder(200, "Configuração dos LEDs salva.", "ok");
        else             responder(500, "Falha ao gravar a configuração.", "erro_gravar");
    }

    void receberTesteLed() {
        if (!ledValido(servidor.arg("cor"), servidor.arg("efeito"))) {
            responder(400, "Cor ou efeito inválido.", "led_invalido");
            return;
        }

        ledPreview(servidor.arg("cor"), servidor.arg("efeito") == "pisca",
                   (uint16_t)servidor.arg("intervalo").toInt());
        responder(200, "Testando por 3 segundos.", "ok");
    }
}

void iniciarServidorWeb() {
    WiFi.mode(WIFI_AP);

    // Até quatro dispositivos conectados ao ponto de acesso.
    bool iniciouRede = WiFi.softAP(NOME_REDE, SENHA_REDE, 1, 0, 4);

    if (!iniciouRede) {
        logSistema("[WEB] ERRO: não foi possível iniciar o Wi-Fi");
        return;
    }

    logSistema("[WEB] Ponto de acesso iniciado");
    logSistema("[WEB] Rede: " + String(NOME_REDE));
    logSistema("[WEB] Endereço: " + WiFi.softAPIP().toString());

    // Necessário para ler If-None-Match (resposta 304 quando o navegador já tem o arquivo).
    static const char* cabecalhos[] = {"If-None-Match", "Cookie"};
    servidor.collectHeaders(cabecalhos, 2);

    // ---- Painel (arquivos gerados por tools/gerar_web.py) ----
    servidor.on("/", HTTP_GET, []() {
        enviarArquivo("text/html; charset=utf-8", web::INDEX_GZ, web::INDEX_GZ_LEN,
                      web::INDEX_ETAG, CACHE_PAGINA);
    });

    servidor.on("/app.css", HTTP_GET, []() {
        enviarArquivo("text/css", web::APP_CSS_GZ, web::APP_CSS_GZ_LEN,
                      web::APP_CSS_ETAG, CACHE_RECURSO);
    });

    servidor.on("/app.js", HTTP_GET, []() {
        enviarArquivo("application/javascript", web::APP_JS_GZ, web::APP_JS_GZ_LEN,
                      web::APP_JS_ETAG, CACHE_RECURSO);
    });

    // SweetAlert2 (notificações), servido localmente: o painel não usa internet.
    servidor.on("/sweetalert2.min.css", HTTP_GET, []() {
        enviarArquivo("text/css", web::SWAL_CSS_GZ, web::SWAL_CSS_GZ_LEN,
                      web::SWAL_CSS_ETAG, CACHE_RECURSO);
    });

    servidor.on("/sweetalert2.min.js", HTTP_GET, []() {
        enviarArquivo("application/javascript", web::SWAL_JS_GZ, web::SWAL_JS_GZ_LEN,
                      web::SWAL_JS_ETAG, CACHE_RECURSO);
    });

    // ---- Estado e logs ----
    servidor.on("/api/status", HTTP_GET, enviarStatus);

    servidor.on("/api/logs", HTTP_GET, []() {
        servidor.sendHeader("Cache-Control", "no-store");
        servidor.send(200, "application/json", obterLogsJson());
    });

    servidor.on("/api/hora", HTTP_POST, receberHora);

    // ---- Cadastro ----
    servidor.on("/api/modo", HTTP_POST, receberMudancaModo);
    servidor.on("/api/cadastro", HTTP_POST, receberCadastro);
    servidor.on("/api/cadastro/cancelar", HTTP_POST, receberCancelamentoCadastro);

    // ---- Pessoas ----
    servidor.on("/api/usuarios", HTTP_GET, []() {
        iniciarResposta("application/json");
        bancoEnviarUsuariosJson(saidaHttp);
        finalizarResposta();
    });
    servidor.on("/api/usuario", HTTP_POST, receberEdicaoUsuario);
    servidor.on("/api/usuario/excluir", HTTP_POST, receberExclusaoUsuario);
    servidor.on("/api/usuarios/excluir", HTTP_POST, receberExclusaoLote);
    servidor.on("/api/usuarios/excluir-todos", HTTP_POST, receberExclusaoTotal);
    servidor.on("/api/sincronizar", HTTP_POST, receberSincronizacao);

    // ---- Administrador ----
    servidor.on("/api/login", HTTP_POST, receberLogin);
    servidor.on("/api/logout", HTTP_POST, receberLogout);
    servidor.on("/api/admin/senha", HTTP_POST, receberNovaSenha);

    // ---- Histórico e exportação ----
    servidor.on("/api/eventos", HTTP_GET, []() {
        long limite = servidor.arg("limite").toInt();
        if (limite < 1) limite = 200;
        if (limite > 1000) limite = 1000;

        iniciarResposta("application/json");
        bancoEnviarEventosJson((uint16_t)limite, saidaHttp);
        finalizarResposta();
    });
    servidor.on("/api/eventos/limpar", HTTP_POST, []() {
        if (!exigirAdmin()) return;
        bancoLimparEventos();
        logSistema("[WEB] Historico de eventos apagado");
        responder(200, "Histórico apagado.", "ok");
    });
    servidor.on("/eventos.csv", HTTP_GET, []() {
        iniciarResposta("text/csv; charset=utf-8", "eventos.csv", true);
        bancoEnviarEventosCsv(saidaHttp);
        finalizarResposta();
    });
    servidor.on("/usuarios.csv", HTTP_GET, []() {
        iniciarResposta("text/csv; charset=utf-8", "usuarios.csv", true);
        bancoEnviarUsuariosCsv(saidaHttp);
        finalizarResposta();
    });

    // ---- LEDs ----
    servidor.on("/api/led", HTTP_GET, []() {
        servidor.sendHeader("Cache-Control", "no-store");
        servidor.send(200, "application/json", ledConfigJson());
    });
    servidor.on("/api/led", HTTP_POST, receberConfigLed);
    servidor.on("/api/led/testar", HTTP_POST, receberTesteLed);
    servidor.on("/api/led/padrao", HTTP_POST, []() {
        if (!exigirAdmin()) return;
        ledRestaurarPadrao();
        responder(200, "LEDs restaurados para o padrão.", "ok");
    });

    servidor.onNotFound([]() {
        servidor.send(404, "text/plain", "Rota não encontrada");
    });

    servidor.begin();

    logSistema("[WEB] Servidor HTTP iniciado");
    logSistema("[WEB] Teste: porta 80 inicializada");
}

void processarServidorWeb() {
    servidor.handleClient();
}
