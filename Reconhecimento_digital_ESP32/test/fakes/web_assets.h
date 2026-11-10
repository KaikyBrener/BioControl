#pragma once
// Versão mínima só para os testes no PC (o painel real é gerado por tools/gerar_web.py).
#include <Arduino.h>
namespace web {
static const char INDEX_ETAG[] = "\"t\"", APP_CSS_ETAG[] = "\"t\"", APP_JS_ETAG[] = "\"t\"",
                  SWAL_CSS_ETAG[] = "\"t\"", SWAL_JS_ETAG[] = "\"t\"";
static const uint8_t INDEX_GZ[] = {0}, APP_CSS_GZ[] = {0}, APP_JS_GZ[] = {0}, SWAL_CSS_GZ[] = {0}, SWAL_JS_GZ[] = {0};
static const size_t INDEX_GZ_LEN = 1, APP_CSS_GZ_LEN = 1, APP_JS_GZ_LEN = 1, SWAL_CSS_GZ_LEN = 1, SWAL_JS_GZ_LEN = 1;
}
