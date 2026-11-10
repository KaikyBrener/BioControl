
#include "log_sistema.h"

namespace {
    constexpr int MAX_LOGS = 25;

    String logs[MAX_LOGS];
    int proximoLog = 0;
    int totalLogs = 0;

    String escaparJson(const String& texto) {
        String resultado;
        resultado.reserve(texto.length() + 8);

        for (unsigned int i = 0; i < texto.length(); i++) {
            char c = texto[i];

            switch (c) {
                case '"':
                    resultado += "\\\"";
                    break;
                case '\\':
                    resultado += "\\\\";
                    break;
                case '\n':
                    resultado += "\\n";
                    break;
                case '\r':
                    resultado += "\\r";
                    break;
                case '\t':
                    resultado += "\\t";
                    break;
                default:
                    if ((unsigned char)c >= 0x20) {
                        resultado += c;
                    }
                    break;
            }
        }

        return resultado;
    }
}

void logSistema(const String& mensagem) {
    // Ignora a mesma mensagem repetida em menos de 2 s (um sensor com problema
    // geraria dezenas de linhas iguais e apagaria o histórico útil).
    static String ultimaMensagem;
    static unsigned long ultimoMomento = 0;

    if (mensagem == ultimaMensagem && millis() - ultimoMomento < 2000) {
        return;
    }
    ultimaMensagem = mensagem;
    ultimoMomento = millis();

    // Mantém a saída original no Monitor Serial.
    Serial.println(mensagem);

    // Guarda a mensagem para consulta pelo navegador.
    logs[proximoLog] = mensagem;
    proximoLog = (proximoLog + 1) % MAX_LOGS;

    if (totalLogs < MAX_LOGS) {
        totalLogs++;
    }
}

String obterLogsJson() {
    String json;
    json.reserve(1500);

    json = "{\"logs\":[";

    int primeiro = (proximoLog - totalLogs + MAX_LOGS) % MAX_LOGS;

    for (int i = 0; i < totalLogs; i++) {
        int indice = (primeiro + i) % MAX_LOGS;

        if (i > 0) {
            json += ",";
        }

        json += "\"";
        json += escaparJson(logs[indice]);
        json += "\"";
    }

    json += "]}";
    return json;
}
