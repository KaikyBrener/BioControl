"""Gera Reconhecimento_digital_ESP32/include/web_assets.h a partir de web/ (index.html, app.css, app.js).

O que faz:
  1. Substitui os marcadores {{...}} do HTML por valores lidos do próprio firmware
     (nome da rede, canal, limite de clientes, tamanho do histórico, capacidade do sensor).
  2. Minifica de forma conservadora, comprime com gzip e grava arrays PROGMEM.
  3. Grava dist/ (arquivos minificados e .gz) para conferência e para o servidor de teste.
  4. Falha se a senha do Wi-Fi aparecer em qualquer arquivo gerado.

Uso manual:   py tools/gerar_web.py
PlatformIO:   roda sozinho antes de cada build (extra_scripts = pre:../tools/gerar_web.py)
"""
import gzip
import hashlib
import re
import sys
from pathlib import Path

try:
    Import("env")  # noqa: F821  (injetado pelo PlatformIO/SCons)
    RAIZ = Path(env.subst("$PROJECT_DIR")).resolve().parent  # noqa: F821
except NameError:
    RAIZ = Path(__file__).resolve().parent.parent

WEB = RAIZ / "web"
FIRMWARE = RAIZ / "Reconhecimento_digital_ESP32"
DIST = RAIZ / "dist"
SAIDA_H = FIRMWARE / "include" / "web_assets.h"


def erro(msg):
    print("[gerar_web] ERRO: " + msg)
    sys.exit(1)


def ler(p):
    return p.read_text(encoding="utf-8")


def procurar(padrao, texto, nome):
    m = re.search(padrao, texto)
    if not m:
        print("[gerar_web] aviso: nao encontrei " + nome + "; usando '--'")
        return "--"
    return m.group(1)


def valores_do_firmware():
    srv = ler(FIRMWARE / "src" / "servidor_web.cpp")
    log = ler(FIRMWARE / "src" / "log_sistema.cpp")
    cfg = ler(FIRMWARE / "include" / "config.h")
    ap = re.search(r"softAP\(\s*NOME_REDE\s*,\s*SENHA_REDE\s*,\s*(\d+)\s*,\s*\d+\s*,\s*(\d+)\s*\)", srv)
    valores = {
        "REDE": procurar(r'NOME_REDE\s*=\s*"([^"]*)"', srv, "NOME_REDE"),
        "CANAL": ap.group(1) if ap else "--",
        "MAX_CLIENTES": ap.group(2) if ap else "--",
        "MAX_LOGS": procurar(r"MAX_LOGS\s*=\s*(\d+)", log, "MAX_LOGS"),
        "CAPACIDADE": procurar(r"CAPACIDADE_SENSOR\s*=\s*(\d+)", cfg, "CAPACIDADE_SENSOR"),
    }
    senha = re.search(r'SENHA_REDE\s*=\s*"([^"]*)"', srv)
    return valores, (senha.group(1) if senha else None)


def min_css(s):
    s = re.sub(r"/\*.*?\*/", "", s, flags=re.S)
    s = re.sub(r"\s+", " ", s)
    s = re.sub(r"\s*([{};,>])\s*", r"\1", s)
    s = re.sub(r"\s*:\s*(?=[^{}]*;|[^{}]*})", ":", s)  # só dentro de declarações
    return s.replace(";}", "}").strip()


def min_js(s):
    s = re.sub(r"/\*.*?\*/", "", s, flags=re.S)
    linhas = []
    for linha in s.splitlines():
        linha = linha.strip()
        if linha and not linha.startswith("//"):
            linhas.append(linha)
    return "\n".join(linhas)


def min_html(s):
    s = re.sub(r"<!--.*?-->", "", s, flags=re.S)
    return "\n".join(l.strip() for l in s.splitlines() if l.strip())


def hash_curto(dados, n=10):
    return hashlib.sha1(dados).hexdigest()[:n]


def array_c(nome, dados):
    linhas = []
    for i in range(0, len(dados), 20):
        linhas.append("  " + ",".join("0x%02x" % b for b in dados[i:i + 20]))
    return "static const uint8_t %s[] PROGMEM = {\n%s\n};\n" % (nome, ",\n".join(linhas))


def main():
    valores, senha = valores_do_firmware()

    css = min_css(ler(WEB / "app.css")).encode()
    js = min_js(ler(WEB / "app.js")).encode()
    valores["CSS_V"] = hash_curto(css, 8)
    valores["JS_V"] = hash_curto(js, 8)
    valores["VERSAO"] = hash_curto(css + js, 8)

    # Bibliotecas de terceiros (web/vendor): já vêm minificadas, então vão SEM alteração
    # (o minificador acima removeria comentários e licenças). Só são comprimidas.
    swal_css = (WEB / "vendor" / "sweetalert2.min.css").read_bytes()
    swal_js = (WEB / "vendor" / "sweetalert2.min.js").read_bytes()
    valores["SWAL_CSS_V"] = hash_curto(swal_css, 8)
    valores["SWAL_JS_V"] = hash_curto(swal_js, 8)

    html = min_html(ler(WEB / "index.html"))
    for chave, valor in valores.items():
        html = html.replace("{{" + chave + "}}", valor)
    resto = re.findall(r"\{\{[A-Z_]+\}\}", html)
    if resto:
        erro("marcadores sem valor: " + ", ".join(sorted(set(resto))))
    html = html.encode()

    arquivos = [
        ("INDEX", "index.html", html),
        ("APP_CSS", "app.css", css),
        ("APP_JS", "app.js", js),
        ("SWAL_CSS", "sweetalert2.min.css", swal_css),
        ("SWAL_JS", "sweetalert2.min.js", swal_js),
    ]

    if senha:
        for _, nome, dados in arquivos:
            if senha.encode() in dados:
                erro("a senha do Wi-Fi apareceu em " + nome + "; remova-a do front-end")

    DIST.mkdir(exist_ok=True)
    partes = [
        "// GERADO por tools/gerar_web.py. NAO EDITE: altere web/ e gere de novo.\n",
        "#pragma once\n#include <Arduino.h>\n\nnamespace web {\n\n",
    ]
    total_bruto = total_gz = 0
    print("[gerar_web] %-19s %9s %9s" % ("arquivo", "bruto", "gzip"))
    for simbolo, nome, dados in arquivos:
        gz = gzip.compress(dados, compresslevel=9, mtime=0)
        (DIST / nome).write_bytes(dados)
        (DIST / (nome + ".gz")).write_bytes(gz)
        total_bruto += len(dados)
        total_gz += len(gz)
        print("[gerar_web] %-19s %8.1fK %8.1fK" % (nome, len(dados) / 1024, len(gz) / 1024))
        partes.append('static const char %s_ETAG[] = "\\"%s\\"";\n' % (simbolo, hash_curto(gz, 12)))
        partes.append(array_c(simbolo + "_GZ", gz))
        partes.append("static const size_t %s_GZ_LEN = sizeof(%s_GZ);\n\n" % (simbolo, simbolo))
    partes.append("}  // namespace web\n")
    print("[gerar_web] %-19s %8.1fK %8.1fK" % ("TOTAL", total_bruto / 1024, total_gz / 1024))

    conteudo = "".join(partes)
    if not SAIDA_H.exists() or SAIDA_H.read_text(encoding="utf-8") != conteudo:
        SAIDA_H.write_text(conteudo, encoding="utf-8")
        print("[gerar_web] gravado " + str(SAIDA_H.relative_to(RAIZ)))
    else:
        print("[gerar_web] web_assets.h sem mudancas")


main()
