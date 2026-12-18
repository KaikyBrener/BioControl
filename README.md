# BioControl: leitor biométrico com ESP32 e painel web

Controle de acesso por digital em um **ESP32**. O aparelho guarda as pessoas e o histórico no próprio chip, cria a sua rede Wi-Fi e publica o painel web. Não depende de internet nem de servidor externo.

> Projeto Integrador de Extensão (PIE), UniSales, 2026.

**[▶ Assistir ao vídeo de demonstração (16 s)](docs/demo.mp4)** · **[Apresentação do projeto no YouTube](https://youtu.be/iVI2t_76spY)**

## Funcionalidades

- **Reconhecimento contínuo.** O aparelho sempre liga em modo reconhecimento e registra cada leitura no histórico.
- **Cadastro pelo painel ou pelo botão físico**, com prazo de 30 s e retorno automático ao reconhecimento.
- **Presença.** A primeira leitura do dia é entrada; as seguintes alternam saída e entrada. Leituras com menos de 60 s seguidas são ignoradas.
- **Pessoas.** Nome, matrícula, curso, dedo e tipo (aluno ou professor), com edição e exclusão.
- **Digitais.** Busca, filtros (sem nome, nunca usadas, alunos, professores), exclusão em lote e sincronização das digitais que estão só no sensor.
- **Dashboard.** Acessos por hora e por dia, ranking de pessoas e cursos, filtro de período e exportação em CSV.
- **CSV para Excel.** Histórico e lista de pessoas saem separados por `;`, em UTF-8 com BOM, e abrem direto no Excel.
- **LED RGB configurável** por situação (9 situações, com teste no painel).
- **Administração protegida por senha** para as ações que alteram dados.
- **Avisos na tela** (SweetAlert2, servido localmente) para cada etapa do cadastro e para perda e volta da comunicação.

## Arquitetura

```mermaid
flowchart LR
    NAV["Navegador (painel web)"] <-->|"Wi-Fi próprio do ESP32 (softAP)"| WEB
    subgraph ESP["ESP32"]
        WEB["Servidor web + API REST"]
        CAD["Máquina de estados do cadastro"]
        BANCO[("Banco em LittleFS")]
        LED["LED RGB"]
    end
    SENSOR["Sensor de digital"] <-->|"UART2"| CAD
    BOTAO["Botão físico"] -->|"pino 25"| CAD
    CAD --> BANCO
    CAD --> LED
```

## Hardware

| Componente | Detalhe |
|---|---|
| Placa | ESP32 DevKit V1 (`esp32dev`, framework Arduino) |
| Sensor de digital | DY50 (biblioteca Adafruit Fingerprint), UART2 (RX 16, TX 17), 57600 bps. Capacidade de 162 digitais, lida do sensor ao ligar |
| Botão | Pino 25. Pede um cadastro em reconhecimento; durante uma tentativa é ignorado (o cancelamento é só pelo painel) |
| LED RGB | Pinos R 27, G 12, B 14. Catodo comum por padrão; para anodo comum, troque `LED_ANODO_COMUM` em `led_config.h` |

## Como funciona o cadastro

- O ESP32 **sempre liga em reconhecimento**. Só muda de modo por pedido explícito: o botão "Iniciar cadastro" do painel ou o botão físico. Consultar o status, recarregar a página ou perder a conexão **não** muda o modo.
- Cada pedido abre uma tentativa de **no máximo 30 s**, contada pelo firmware (`millis()`, sem `delay`). O servidor web e o sensor continuam funcionando durante a tentativa.
- A tentativa termina por **sucesso**, **falha do sensor** ou **prazo**. Nesses casos o aparelho volta sozinho ao reconhecimento e registra o resultado no log.
- A **única** forma de encerrar antes do prazo é o comando **Cancelar cadastro**.

Regras de bloqueio, valendo no firmware e não só no painel:

| Ação durante a tentativa | Resultado |
|---|---|
| Novo `POST /api/modo` com `modo=cadastro` | **409** `em_andamento` (não reinicia o prazo) |
| `POST /api/modo` com `modo=reconhecimento` | **409** `cadastro_em_andamento` |
| Botão físico | Ignorado e registrado no log |
| `POST /api/cadastro/cancelar` | **200** `cancelado` |

Fora de uma tentativa, cancelar responde **409** `sem_cadastro`. No painel, "Iniciar cadastro" e o seletor de modo ficam desabilitados durante a tentativa; isso é só conforto, porque a máquina de estados recusa o pedido mesmo por HTTP direto.

**Empates.** Cancelamento, sucesso, falha e prazo passam por uma única saída (`encerrar()` em `maquina_cadastro.h`). Se duas chegam juntas, vale:
- prazo vencido vence cancelamento ou falha que chegam depois dele;
- sucesso já gravado no sensor prevalece, porque a digital existe de fato.

## Presença

A regra é aplicada no firmware e depende da hora enviada pelo painel (`/api/hora`), já que o ESP32 não tem relógio. O evento `reconhecido` traz o campo `detalhe` com entrada ou saída, e cada pessoa guarda `presente` e `ultimaMarca`. Os parâmetros ficam em `config.h`: `PRESENCA_INTERVALO_S` (intervalo mínimo) e `PRESENCA_ALTERNA` (se `false`, registra só a primeira leitura do dia).

## Segurança

- **Senha de administrador de fábrica: `admin`** (`SENHA_ADMIN_PADRAO` em `config.h`). O painel avisa para trocá-la, e a troca é feita pelo próprio painel (`POST /api/admin/senha`, 4 a 32 caracteres). Trocar a senha encerra as sessões.
- **Exigem senha:** editar, excluir (uma, várias ou todas), sincronizar, apagar o histórico, salvar o LED e trocar a senha.
- **Livres:** cadastrar, consultar listas e dashboards, `/api/hora` e testar o LED.
- Cinco erros de senha bloqueiam o login por 30 s (resposta **429**).
- O painel usa **HTTP puro**. A senha barra curiosos na rede, mas **não** protege contra quem consegue espionar o Wi-Fi.

## API REST (resumo)

| Rota | Função |
|---|---|
| `GET /api/status` | Estado real do leitor. Somente leitura |
| `POST /api/modo` | `cadastro` inicia uma tentativa de 30 s; `reconhecimento` só é aceito fora de uma tentativa |
| `POST /api/cadastro` | Igual a `modo=cadastro`, com `nome` (obrigatório), `matricula`, `curso` e `dedo` |
| `POST /api/cadastro/cancelar` | Cancela a tentativa em andamento |
| `POST /api/hora` | Envia `epoch` e `tz` do navegador |
| `GET /api/usuarios` | Lista as pessoas cadastradas |
| `POST /api/usuario` | Edita nome, matrícula, curso ou dedo |
| `POST /api/usuario/excluir` | Apaga a digital do sensor e a pessoa |
| `POST /api/usuarios/excluir` | Exclusão em lote (`ids=1,2,3`, até 256) |
| `POST /api/usuarios/excluir-todos` | Limpa o sensor e a lista (`confirmar=APAGAR`) |
| `POST /api/sincronizar` | Cria "Sem nome (ID n)" para cada digital sem cadastro |
| `GET /api/eventos?limite=N` | Histórico de eventos |
| `POST /api/eventos/limpar` | Apaga o histórico |
| `GET /api/logs` | Últimas 25 linhas do log |
| `GET /eventos.csv`, `GET /usuarios.csv` | Download em CSV |
| `GET` e `POST /api/led`, `POST /api/led/testar`, `POST /api/led/padrao` | Cores e efeitos do LED |
| `POST /api/login`, `POST /api/logout`, `POST /api/admin/senha` | Sessão e senha do administrador |

Os campos principais de `/api/status` são `modo` (`Reconhecimento` ou `Cadastro`), `leitor` (`pronto` ou `indisponivel`), `etapa` (0 a 4), `resultado` (`nenhum`, `sucesso`, `falha`, `expirado` ou `cancelado`), `motivo` e `id`. Motivos de falha incluem `digital_ja_cadastrada`, e nesse caso `id` é o da digital existente.

Tarefas longas (sincronizar, excluir em lote) rodam em segundo plano, só no modo reconhecimento, e pausam durante um cadastro. Se uma já estiver rodando, a resposta é **409** `manutencao_em_andamento`.

## Banco de dados (no ESP32, em LittleFS)

- `/u/<id>.tsv`: uma pessoa por arquivo, com 9 colunas. Arquivos antigos de 6 colunas continuam sendo lidos.
- `/eventos.csv`: histórico. Ao passar de 200 KB, gira para `/eventos_antigo.csv`.
- `/admin.cfg`: senha do administrador. `/led.cfg`: cores e efeitos.
- Gravar um firmware novo **não** apaga esses dados. Só "Erase flash" apaga.
- Eventos anteriores ao primeiro acesso ao painel ficam sem data, porque a hora vem do navegador.

## Painel

Telas: **Visão geral**, **Operação**, **Digitais**, **Presença**, **Dashboard**, **Logs** e **Configurações**. O filtro do Dashboard lê os últimos 1000 eventos do ESP32. Para períodos mais antigos, use o CSV completo do histórico.

## Estrutura do repositório

```
BioControl/
├── Reconhecimento_digital_ESP32/   firmware PlatformIO (ESP32)
│   ├── src/                        módulos: banco, cadastro, reconhecimento, servidor web,
│   │                               administração, manutenção, LED, sensor, log e main
│   ├── include/                    cabeçalhos; web_assets.h é gerado no build
│   ├── test/                       testes nativos (pio test -e native)
│   └── src_backup/                 versões antigas, só para referência
├── web/                            painel (edite aqui): index.html, app.css, app.js e vendor/
├── dist/                           painel minificado e comprimido (gerado)
├── tools/gerar_web.py              minifica o painel, comprime e gera web_assets.h
├── preview/                        simulador e testes no PC (não vai para o ESP32)
└── docs/demo.mp4                   vídeo de demonstração
```

O `tools/gerar_web.py` roda sozinho antes de cada build, por causa do `extra_scripts` no `platformio.ini`. Ele também regenera `dist/`.

## Como executar

### Ver o painel sem o ESP32 (simulação)

```bash
python3 tools/gerar_web.py                       # no Windows: py tools\gerar_web.py
node preview/servidor_teste.mjs --porta 8080 --dados demo
```

Abra `http://localhost:8080`. A opção `--dados demo` cria 9 pessoas, presença e 7 dias de acessos para ensaiar. Outras opções úteis: `--orfas 3` (digitais só no sensor, para testar o Sincronizar), `--leituras` (leituras aleatórias), `--sensor-ausente`, `--offline` e `--prazo 30`. Na simulação, `POST /_sim/avancar` faz o papel do dedo no sensor.

### Compilar e gravar o firmware

```bash
cd Reconhecimento_digital_ESP32
pio run -e esp32dev                  # só compila: .pio/build/esp32dev/firmware.bin
pio run -e esp32dev -t upload        # grava (não é automático)
pio device monitor                   # acompanha o log serial
```

A porta é detectada sozinha. Para fixá-la, descomente `upload_port` no `platformio.ini`. No Linux, a porta serial precisa de permissão; o próprio arquivo tem a instrução.

### Testes

```bash
cd Reconhecimento_digital_ESP32
pio test -e native                   # 22 testes da máquina de cadastro e 43 de fluxos (precisa de g++ no PATH)

cd ..
node preview/testar-api.mjs          # testes do contrato HTTP na simulação (--rapido pula o teste de 31 s)
```

No Windows, a verificação da interface roda com `powershell -File preview\rodar-teste-ui.ps1`, que usa o Edge em modo headless.

## Status e limitações

Os testes automatizados rodam no PC com sensor, arquivos e Wi-Fi simulados. O protótipo também foi testado no hardware real (ESP32 + sensor de digital), em demonstrações e testes internos, mas **sem validação formal em campo**. É um protótipo acadêmico, não um sistema pronto para uso institucional. Pontos ainda em aberto:

- **Uso de flash.** Não medido neste ambiente. A partição do app tem 1.310.720 bytes. O painel comprimido ocupa cerca de 60 KB, segundo o gerador.
- **LED nas cores certas**, conferindo `LED_ANODO_COMUM`.
- **Tempo real do sensor.** Cada chamada da biblioteca pode esperar até 1 s, então o prazo de 30 s pode estourar em 1 a 2 s se o sensor travar.
- **`fingerFastSearch`** só enxerga os IDs 0 a 163. Para um sensor maior, use `fingerSearch`.
- **Navegadores antigos de celular.** O SweetAlert2 foi testado só no Chromium e no Edge.

### Manutenção do repositório

- `Reconhecimento_digital_ESP32/src_backup/` e `platformio_backup.ini.bak` são versões antigas guardadas só para referência; o histórico do Git já cobre esse papel, então podem sair.
- A biblioteca `Adafruit Fingerprint Sensor Library` está sem versão fixa no `platformio.ini`; fixar a versão evita que um build futuro mude de comportamento.
- `dist/` é gerado pelo `tools/gerar_web.py` (serve para conferência e para o simulador). Por ser gerado, pode sair do Git; se ficar, precisa ser regenerado a cada mudança em `web/`.

## Equipe

Projeto Integrador de Extensão do 2º período (UniSales, 2026/2), desenvolvido por Igor Silva Conrado, Kaiky Brener de Souza Pereira, Maicon Santana Müller e Ruyther Helmer Júnior, com orientação dos professores Wesley Lucas Breda e Ebert Freitas.

## Créditos

- [SweetAlert2](https://sweetalert2.github.io/) 11.26.25, licença MIT, em `web/vendor/`. Sem alterações; o arquivo `LICENSE-sweetalert2.txt` está junto.
