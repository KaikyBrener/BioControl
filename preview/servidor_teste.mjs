// Servidor de TESTE (Node, sem dependências). NÃO vai para o ESP32.
//
// Imita o contrato HTTP do firmware (GET /api/status, GET /api/logs, POST /api/modo) e a
// máquina de estados do cadastro (prazo de 30 s, resposta 409/503, volta sozinho ao
// reconhecimento). Serve para testar o painel e o contrato no PC.
// ISTO É UMA SIMULAÇÃO: não prova que o sensor físico funciona.
//
// Uso: node preview/servidor_teste.mjs [--porta 8080] [--prazo 30] [--cenario cadastro]
//        [--auto sucesso|falha] [--sensor-ausente] [--offline] [--dados demo]
//
// Só para testes (não existem no firmware):
//   POST /_sim/avancar[?falha=motivo]  avança o procedimento do dedo (como se o usuário agisse)
//   POST /_sim/tempo?s=N               adianta o relógio simulado em N segundos
//   POST /_sim/botao                   aperta o botão físico (ignorado durante o cadastro)
//   POST /_sim/offline?on=1|0          derruba / restaura /api/* (perda de comunicação)
//   GET  /_sim/contadores              quantos comandos POST o 'ESP32' recebeu
//   POST /_sim/ler?id=N                lê a digital do ID N (registra entrada/saída); sem id = digital desconhecida
//   POST /_sim/sensor?id=N&on=1|0      põe / tira uma digital só na memória do sensor (sem cadastro)
// Opções extras: --orfas N (N digitais só no sensor) --sem-auto-sinc --manut-ms N (passo da tarefa em ms)
//   --senha-admin X (senha inicial, padrão 'admin')
import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import crypto from 'node:crypto';
import { fileURLToPath } from 'node:url';

const raiz = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', 'dist');
const arg = (nome, padrao) => {
  const i = process.argv.indexOf('--' + nome);
  if (i < 0) return padrao;
  const v = process.argv[i + 1];
  return v && !v.startsWith('--') ? v : true;
};
const PORTA = Number(arg('porta', 8080));
const PRAZO_S = Number(arg('prazo', 30));
const CENARIO = arg('cenario', 'reconhecimento');
const AUTO = arg('auto', '');
const SENSOR_OK = arg('sensor-ausente', false) !== true;
const OFFLINE = arg('offline', false) === true;
const DEMO = arg('dados', '') === 'demo';
const INICIO_MS = Date.now();
const CAPACIDADE = 162;
const ORFAS = Number(arg('orfas', 0)) || 0;
const AUTO_SINC = arg('sem-auto-sinc', false) !== true;
const MANUT_MS = Number(arg('manut-ms', 120));
const PRESENCA_INTERVALO_S = 60;
let senhaAdmin = String(arg('senha-admin', 'admin'));
const SENHA_PADRAO = String(arg('senha-admin', 'admin')) === 'admin';

// ---- Relógio simulado (os testes podem adiantar) ----
let deslocamentoMs = 0;
let offlineDinamico = false;
let postsApi = 0;      // comandos POST que chegaram ao 'ESP32'
let consultasStatus = 0; // GET /api/status que chegaram
const agora = () => Date.now() + deslocamentoMs;

// ---- Banco simulado (espelha Reconhecimento_digital_ESP32/src/banco.cpp) ----
const usuarios = new Map();     // id -> { id, nome, matricula, curso, dedo, criadoEm, tipo, presente, ultimaMarca }
const sensorIds = new Set();    // digitais gravadas na memória do sensor (podem não ter cadastro)
let eventos = [];               // { t, up, tipo, id, nome, c, d }
let versao = 0;                 // sobe a cada gravação
let horaBase = null;            // { epoch, em } definido por POST /api/hora
const epochAgora = () => (horaBase ? horaBase.epoch + Math.floor((agora() - horaBase.em) / 1000) : 0);
const tipoValido = (t) => { t = String(t || '').trim().toLowerCase(); return t === 'aluno' || t === 'professor' ? t : ''; };
const limpar = (t, max) => String(t || '').replace(/[\r\n\t]/g, ' ').trim().slice(0, max);
function evento(tipo, id = 0, nome = '', c = 0, d = '', t = null) {
  versao++;
  eventos.push({ t: t === null ? epochAgora() : t, up: Math.floor((agora() - INICIO_MS) / 1000), tipo, id, nome, c, d });
  if (eventos.length > 5000) eventos.shift();
}
const csvCampo = (t) => /[;"\n]/.test(t) ? '"' + String(t).replace(/"/g, '""') + '"' : String(t);
const dataLocal = (t) => (t > 0 ? new Date(t * 1000).toISOString().slice(0, 19).replace('T', ' ') : '');

// ---- Logs: mesmo tamanho (25) e mesmas mensagens do firmware ----
const MAX_LOGS = 25;
const logs = [];
const log = (m) => { logs.push(m); if (logs.length > MAX_LOGS) logs.shift(); };

// ---- Máquina de estados (espelha Reconhecimento_digital_ESP32/include/maquina_cadastro.h) ----
const ETAPA = { PREPARANDO: 0, PRIMEIRA: 1, RETIRAR: 2, SEGUNDA: 3, GRAVANDO: 4 };
const m = { ativo: false, inicio: 0, fim: 0, etapa: 0, tentativa: 0, resultado: 'nenhum', motivo: '', id: 0, pendente: null };
const proximoId = () => { let i = 1; while (usuarios.has(i) || sensorIds.has(i)) i++; return i; };

function encerrar(resultado, motivo, id = 0) {
  m.ativo = false; m.fim = agora(); m.resultado = resultado; m.motivo = motivo; m.id = id;
  const nome = m.pendente ? m.pendente.nome : '';
  if (resultado === 'sucesso') {
    const d = m.pendente || {};
    const u = { id, nome: nome || 'Sem nome (ID ' + id + ')', matricula: d.matricula || '', curso: d.curso || '', dedo: d.dedo || '', criadoEm: epochAgora(), tipo: d.tipo || '', presente: false, ultimaMarca: 0 };
    usuarios.set(id, u);
    sensorIds.add(id);
    evento('cadastro', id, u.nome);
  } else if (resultado === 'falha') evento('cadastro_falha', id, nome, 0, motivo);
  else if (resultado === 'cancelado') evento('cadastro_cancelado', 0, nome, 0, motivo);
  else if (resultado === 'expirado') evento('cadastro_expirado', 0, nome, 0, 'tempo');
  m.pendente = null;
}
function solicitar(origem, dados = null) {
  verificarPrazo();
  if (m.ativo) { log('[CADASTRO] Pedido ignorado: ja existe um cadastro em andamento'); return 'em_andamento'; }
  if (!SENSOR_OK) { log('[ERRO] Cadastro recusado: leitor biometrico indisponivel'); return 'sensor_indisponivel'; }
  Object.assign(m, { ativo: true, inicio: agora(), etapa: ETAPA.PREPARANDO, resultado: 'nenhum', motivo: '', id: 0, tentativa: m.tentativa + 1, pendente: dados });
  log('[CADASTRO] Cadastro iniciado (' + origem + '). Prazo de ' + PRAZO_S + ' s');
  const t = m.tentativa;
  setTimeout(() => {                       // procura de ID livre, como cadastro.cpp
    if (!m.ativo || m.tentativa !== t) return;
    ['Modo CADASTRO ativo.', 'ID escolhido automaticamente: ' + proximoId(), 'IDs ocupados: ' + sensorIds.size, 'Vagas antes do cadastro: ' + (CAPACIDADE - sensorIds.size),
      'Coloque o dedo para a primeira leitura.'].forEach(log);
    m.etapa = ETAPA.PRIMEIRA;
  }, 300);
  if (AUTO) autoCadastro(t);
  return 'iniciado';
}
function cancelar(origem) {
  verificarPrazo();                        // o prazo vencido prevalece sobre um cancelamento tardio
  if (!m.ativo) { log('[CADASTRO] Cancelamento recusado (' + origem + '): nao ha cadastro em andamento'); return false; }
  encerrar('cancelado', origem);
  log('[CADASTRO] Cadastro cancelado (' + origem + '). Voltando ao reconhecimento');
  return true;
}
// Verifica o prazo, como atualizarOperacao() no firmware (roda sempre, com ou sem navegador).
function verificarPrazo() {
  if (m.ativo && agora() - m.inicio >= PRAZO_S * 1000) {
    encerrar('expirado', 'tempo');
    log('[CADASTRO] Prazo de ' + PRAZO_S + ' s esgotado. Voltando ao reconhecimento');
  }
}
setInterval(verificarPrazo, 50);

// Procedimento do dedo (o que o sensor faria): cada chamada é uma ação do usuário.
function avancar(falha) {
  verificarPrazo();                        // uma falha tardia perde para o prazo vencido
  if (!m.ativo) return false;
  if (falha) {
    const textos = { primeira_leitura: 'Falha na primeira leitura.', segunda_leitura: 'Falha na segunda leitura.',
      digitais_diferentes: 'As digitais nao combinaram.', digital_ja_cadastrada: 'Esta digital ja esta cadastrada (ID 1).', erro_gravar: 'Erro ao salvar a digital.', sensor_comunicacao: 'Erro de comunicacao com o sensor.' };
    log(textos[falha] || 'Falha no cadastro.');
    log('[CADASTRO] Cadastro nao concluido (' + falha + '). Voltando ao reconhecimento');
    encerrar('falha', falha);
    return true;
  }
  if (m.etapa === ETAPA.PRIMEIRA) { log('Retire o dedo.'); m.etapa = ETAPA.RETIRAR; }
  else if (m.etapa === ETAPA.RETIRAR) { log('Coloque o MESMO dedo novamente.'); m.etapa = ETAPA.SEGUNDA; }
  else if (m.etapa === ETAPA.SEGUNDA) { m.etapa = ETAPA.GRAVANDO; avancar(); }
  else if (m.etapa === ETAPA.GRAVANDO) {
    const id = proximoId();
    ['CADASTRO CONCLUIDO!', 'ID cadastrado: ' + id, 'Vagas restantes: ' + (CAPACIDADE - sensorIds.size - 1)].forEach(log);
    log('[CADASTRO] Digital cadastrada (ID ' + id + '). Voltando ao reconhecimento');
    encerrar('sucesso', '', id);
  }
  return true;
}
function autoCadastro(t) {
  const passos = [1500, 3000, 4500, 6000];
  passos.forEach((ms, k) => setTimeout(() => {
    if (!m.ativo || m.tentativa !== t) return;
    if (AUTO === 'falha' && k === 2) avancar('digitais_diferentes'); else avancar();
  }, ms));
}

// ---- Estado inicial ----
['[SISTEMA] Inicializando...', '[WEB] Ponto de acesso iniciado', '[WEB] Rede: Biometria-ESP32', '[WEB] Endereço: 192.168.4.1',
  '[WEB] Servidor HTTP iniciado', '[WEB] Teste: porta 80 inicializada']
  .forEach(log);
log(SENSOR_OK ? '[SENSOR] Leitor biometrico conectado' : '[ERRO] Leitor biometrico nao encontrado');
if (SENSOR_OK) log('Modo RECONHECIMENTO ativo.');
if (CENARIO === 'cadastro') { solicitar('painel'); }

const diaLocalS = (t) => { const d = new Date(t * 1000); return d.getFullYear() * 10000 + (d.getMonth() + 1) * 100 + d.getDate(); };
// espelha bancoRegistrarPresenca(): 1ª leitura do dia = entrada, depois alterna entrada/saída
function registrarPresenca(u) {
  const t = epochAgora();
  if (!t) return '';
  const hoje = u.ultimaMarca > 0 && diaLocalS(u.ultimaMarca) === diaLocalS(t);
  if (hoje && t - u.ultimaMarca < PRESENCA_INTERVALO_S) return '';
  let r;
  if (!hoje) { u.presente = true; r = 'entrada'; }
  else { u.presente = !u.presente; r = u.presente ? 'entrada' : 'saida'; }
  u.ultimaMarca = t;
  return r;
}
const estaPresente = (u) => u.presente && u.ultimaMarca > 0 && epochAgora() > 0 && diaLocalS(u.ultimaMarca) === diaLocalS(epochAgora());
function lerDigital(id) {
  if (m.ativo || !SENSOR_OK) return false;
  const u = usuarios.get(id);
  if (!u) { log('Digital nao cadastrada.'); evento('negado'); return true; }
  const c = 60 + (id * 7) % 30;
  log('DIGITAL RECONHECIDA!'); log('ID: ' + id); log('Confianca: ' + c); log('Pessoa: ' + u.nome);
  evento('reconhecido', id, u.nome, c, registrarPresenca(u));
  return true;
}
// Leituras de digital de vez em quando, só no reconhecimento (e com sensor) e só com --leituras
let n = 0;
if (arg('leituras', false) === true) setInterval(() => {
  const ids = Array.from(usuarios.keys());
  if (!ids.length || n++ % 3 === 2) lerDigital(0);
  else lerDigital(ids[n % ids.length]);
}, 9000);

// ---- Administrador (espelha Reconhecimento_digital_ESP32/src/admin.cpp) ----
const sessoes = new Set();
let erros = 0, bloqueadoAte = 0;
const cookieSessao = (req) => { const m1 = /(?:^|;\s*)bc_sessao=([^;]+)/.exec(req.headers.cookie || ''); return m1 ? m1[1] : ''; };
const eAdmin = (req) => sessoes.has(cookieSessao(req));
function exigirAdmin(req, res) {
  if (eAdmin(req)) return true;
  json(res, 401, { mensagem: 'Entre como administrador para fazer isto.', codigo: 'nao_autorizado' });
  return false;
}

// ---- Manutenção do leitor (espelha Reconhecimento_digital_ESP32/src/manutencao.cpp) ----
const manut = { tipo: 0, feito: 0, total: 0, novas: 0, resultado: 'nenhum', fila: [] };
function podeManutencao(res) {
  if (!SENSOR_OK) { json(res, 503, { mensagem: 'Leitor biométrico indisponível.', codigo: 'sensor_indisponivel' }); return false; }
  verificarPrazo();
  if (m.ativo) { json(res, 409, { mensagem: 'Termine ou cancele o cadastro antes.', codigo: 'cadastro_em_andamento' }); return false; }
  if (manut.tipo) { json(res, 409, { mensagem: 'O leitor está ocupado com outra tarefa. Aguarde terminar.', codigo: 'manutencao_em_andamento' }); return false; }
  return true;
}
function iniciarSincronizacao() {
  Object.assign(manut, { tipo: 1, feito: 0, total: CAPACIDADE, novas: 0, resultado: 'nenhum', fila: [] });
  log('[WEB] Sincronizando com o leitor');
}
function iniciarExclusao(ids) {
  Object.assign(manut, { tipo: 2, feito: 0, total: ids.length, novas: 0, resultado: 'nenhum', fila: ids.slice() });
  log('[WEB] Excluindo ' + ids.length + ' digitais em segundo plano');
}
let achadas = 0;
setInterval(() => {
  if (!manut.tipo || m.ativo) return;       // pausa durante um cadastro
  if (manut.tipo === 1) {
    const de = manut.feito + 1, ate = Math.min(CAPACIDADE, manut.feito + 27);
    for (let id = de; id <= ate; id++) {
      if (sensorIds.has(id)) {
        achadas++;
        if (!usuarios.has(id)) { usuarios.set(id, { id, nome: 'Sem nome (ID ' + id + ')', matricula: '', curso: '', dedo: '', criadoEm: epochAgora(), tipo: '', presente: false, ultimaMarca: 0 }); manut.novas++; versao++; }
      }
    }
    manut.feito = ate;
    if (ate >= CAPACIDADE) {
      evento('sincronizacao', 0, '', manut.novas, 'achadas=' + achadas);
      achadas = 0; manut.tipo = 0; manut.resultado = 'ok';
      log('[WEB] Sincronização concluída: ' + manut.novas + ' novas');
    }
  } else {
    const id = manut.fila.shift();
    if (id !== undefined) {
      const u = usuarios.get(id);
      sensorIds.delete(id); usuarios.delete(id);
      evento('exclusao', id, u ? u.nome : '', 0, 'lote');
      manut.feito++;
    }
    if (!manut.fila.length) { manut.tipo = 0; manut.resultado = 'ok'; log('[WEB] Exclusão em lote concluída'); }
  }
}, MANUT_MS);

// ---- LEDs (mesma tabela de Reconhecimento_digital_ESP32/include/led_config.h) ----
const ledPadrao = () => [
  ['rec_aguardando', 'Reconhecimento: aguardando o dedo', '#0000FF', 'fixo', 500],
  ['rec_sucesso', 'Digital reconhecida (entrada)', '#00FF00', 'fixo', 500],
  ['rec_saida', 'Digital reconhecida (saída)', '#00FFFF', 'fixo', 500],
  ['rec_negado', 'Digital NÃO cadastrada', '#FF0000', 'fixo', 500],
  ['cad_aguardando', 'Cadastro: aguardando o dedo', '#FFB400', 'pisca', 700],
  ['cad_retire', 'Cadastro: retire o dedo', '#000000', 'fixo', 500],
  ['cad_sucesso', 'Cadastro concluído', '#00FF00', 'fixo', 500],
  ['cad_falha', 'Cadastro falhou', '#FF0000', 'fixo', 500],
  ['erro_sensor', 'Leitor biométrico indisponível', '#FF0000', 'pisca', 250]
].map(([chave, descricao, cor, efeito, intervaloMs]) => ({ chave, descricao, cor, efeito, intervaloMs }));
let ledCfg = ledPadrao();

// ---- Dados de demonstração (--dados demo): pessoas, presença e 7 dias de acessos ----
if (DEMO && SENSOR_OK) {
  const agoraS = Math.floor(Date.now() / 1000);
  horaBase = { epoch: agoraS, em: agora() };
  const pessoas = [
    ['Ana Souza', '2026001', 'Engenharia de Software', 'Polegar direito', 'aluno'], ['Bruno Lima', '2026002', 'Engenharia de Software', 'Indicador direito', 'aluno'],
    ['Carla Mendes', '2026003', 'Ciência da Computação', 'Polegar direito', 'aluno'], ['Diego Alves', '2026004', 'Ciência da Computação', 'Polegar esquerdo', 'aluno'],
    ['Elisa Rocha', '2026005', 'Sistemas de Informação', 'Indicador direito', 'aluno'], ['Felipe Costa', '2026006', 'Engenharia de Software', 'Médio direito', 'aluno'],
    ['Gabriela Nunes', '2026007', 'Sistemas de Informação', 'Polegar direito', 'aluno'], ['Prof. Henrique Dias', '', 'Design Digital', 'Polegar direito', 'professor'],
    ['Profa. Marina Teles', '', 'Engenharia de Software', 'Indicador direito', 'professor']
  ];
  pessoas.forEach((d, i) => {
    const t = agoraS - (7 - i % 5) * 86400 - i * 600;
    usuarios.set(i + 1, { id: i + 1, nome: d[0], matricula: d[1], curso: d[2], dedo: d[3], tipo: d[4], criadoEm: t, presente: false, ultimaMarca: 0 });
    sensorIds.add(i + 1);
    evento('cadastro', i + 1, d[0], 0, '', t);
  });
  let semente = 7;
  const al = () => (semente = (semente * 16807) % 2147483647) / 2147483647;
  const hoje0 = new Date(); hoje0.setHours(0, 0, 0, 0);
  for (let dia = 6; dia >= 0; dia--) {
    const base = Math.floor(hoje0.getTime() / 1000) - dia * 86400;
    pessoas.forEach((d, i) => {
      if (al() < 0.2) return;                                   // faltou
      const entrada = base + (7 + Math.floor(al() * 3)) * 3600 + Math.floor(al() * 3000);
      const saida = base + (12 + Math.floor(al() * 6)) * 3600 + Math.floor(al() * 3000);
      const u = usuarios.get(i + 1);
      if (entrada < agoraS - 60) { evento('reconhecido', i + 1, d[0], 70 + Math.floor(al() * 40), 'entrada', entrada); u.presente = true; u.ultimaMarca = entrada; }
      else return;
      if (saida < agoraS - 60 && al() < 0.85) { evento('reconhecido', i + 1, d[0], 70 + Math.floor(al() * 40), 'saida', saida); u.presente = false; u.ultimaMarca = saida; }
    });
    for (let k = 0; k < 2 + Math.floor(al() * 3); k++) { const t = base + (8 + Math.floor(al() * 10)) * 3600; if (t < agoraS - 60) evento('negado', 0, '', 0, '', t); }
  }
  eventos.sort((a, b) => a.t - b.t);
  log('Modo RECONHECIMENTO ativo.');
}
// digitais que existem só no sensor (cadastradas antes do banco): aparecem depois de sincronizar
for (let k = 0; k < ORFAS; k++) { let id = 20 + k * 3; sensorIds.add(id); }
if (ORFAS && SENSOR_OK && AUTO_SINC) setTimeout(iniciarSincronizacao, 400);

// ---- HTTP ----
const statusJson = (req) => {
  const dec = agora() - m.inicio;
  const restante = m.ativo ? Math.max(0, PRAZO_S * 1000 - dec) : 0;
  return {
    modo: m.ativo ? 'Cadastro' : 'Reconhecimento',
    leitor: SENSOR_OK ? 'pronto' : 'indisponivel',
    prazoS: PRAZO_S,
    cadastroRestanteS: Math.ceil(restante / 1000),
    cadastroRestanteMs: restante,
    etapa: m.etapa,
    tentativa: m.tentativa,
    resultado: m.resultado,
    motivo: m.motivo,
    id: m.id,
    encerradoHaS: !m.ativo && m.resultado !== 'nenhum' ? Math.floor((agora() - m.fim) / 1000) : 0,
    uptimeS: Math.floor((agora() - INICIO_MS) / 1000),
    clientes: 1,
    usuarios: usuarios.size,
    templates: sensorIds.size,
    capacidade: CAPACIDADE,
    hora: epochAgora(),
    versao,
    admin: !!req && eAdmin(req),
    manut: manut.tipo, manutFeito: manut.feito, manutTotal: manut.total, manutNovas: manut.novas, manutResultado: manut.resultado
  };
};

const tipos = { '.html': 'text/html; charset=utf-8', '.css': 'text/css', '.js': 'application/javascript' };
function arquivo(req, res, nome) {
  const gz = path.join(raiz, nome + '.gz');
  if (!fs.existsSync(gz)) { res.writeHead(500); return res.end('Rode antes: py tools/gerar_web.py'); }
  const dados = fs.readFileSync(gz);
  const etag = '"' + crypto.createHash('sha1').update(dados).digest('hex').slice(0, 12) + '"';
  const cache = nome === 'index.html' ? 'no-cache' : 'public, max-age=31536000, immutable';
  if (req.headers['if-none-match'] === etag) { res.writeHead(304, { ETag: etag, 'Cache-Control': cache }); return res.end(); }
  res.writeHead(200, { 'Content-Type': tipos[path.extname(nome)], 'Content-Encoding': 'gzip', ETag: etag, 'Cache-Control': cache });
  res.end(dados);
}
function json(res, codigo, obj) {
  res.writeHead(codigo, { 'Content-Type': 'application/json', 'Cache-Control': 'no-store' });
  res.end(JSON.stringify(obj));
}
function corpoDe(req, cb) {
  let c = '';
  req.on('data', (d) => { c += d; });
  req.on('end', () => cb(new URLSearchParams(c)));
}

http.createServer((req, res) => {
  const url = new URL(req.url, 'http://x');
  const p = url.pathname;
  if (req.method === 'GET' && p === '/') return arquivo(req, res, 'index.html');
  if (req.method === 'GET' && p === '/app.css') return arquivo(req, res, 'app.css');
  if (req.method === 'GET' && p === '/app.js') return arquivo(req, res, 'app.js');
  if (req.method === 'GET' && p === '/sweetalert2.min.css') return arquivo(req, res, 'sweetalert2.min.css');
  if (req.method === 'GET' && p === '/sweetalert2.min.js') return arquivo(req, res, 'sweetalert2.min.js');
  if (req.method === 'GET' && /^\/preview\/[\w-]+\.html$/.test(p)) {
    const f = path.join(raiz, '..', p);
    if (fs.existsSync(f)) { res.writeHead(200, { 'Content-Type': tipos['.html'], 'Cache-Control': 'no-store' }); return res.end(fs.readFileSync(f)); }
  }
  if (p.startsWith('/api/') && (OFFLINE || offlineDinamico)) { req.socket.destroy(); return; }

  // Rotas do firmware
  if (req.method === 'GET' && p === '/api/status') { consultasStatus++; verificarPrazo(); return json(res, 200, statusJson(req)); }
  if (req.method === 'GET' && p === '/api/logs') return json(res, 200, { logs });
  if (req.method === 'POST' && p === '/api/modo') {
    return corpoDe(req, (f) => {
      postsApi++;
      const modo = f.get('modo');
      if (!modo) return json(res, 400, { mensagem: 'Modo não informado.' });
      if (modo === 'cadastro') {
        const r = solicitar('painel');
        if (r === 'iniciado') return json(res, 200, { mensagem: 'Cadastro iniciado. Você tem 30 segundos.', codigo: 'iniciado' });
        if (r === 'em_andamento') return json(res, 409, { mensagem: 'Já existe um cadastro em andamento.', codigo: 'em_andamento' });
        return json(res, 503, { mensagem: 'Leitor biométrico indisponível.', codigo: 'sensor_indisponivel' });
      }
      if (modo === 'reconhecimento') {
        verificarPrazo();
        if (m.ativo) {
          log('[WEB] Troca de modo recusada: cadastro em andamento');
          return json(res, 409, { mensagem: 'Há um cadastro em andamento. Use Cancelar cadastro.', codigo: 'cadastro_em_andamento' });
        }
        return json(res, 200, { mensagem: 'Modo de reconhecimento ativado.' });
      }
      return json(res, 400, { mensagem: 'Modo inválido.' });
    });
  }

  if (req.method === 'POST' && p === '/api/cadastro/cancelar') {
    postsApi++;
    return cancelar('painel')
      ? json(res, 200, { mensagem: 'Cadastro cancelado. Leitor em reconhecimento.', codigo: 'cancelado' })
      : json(res, 409, { mensagem: 'Não há cadastro em andamento.', codigo: 'sem_cadastro' });
  }

  // ---- Hora, cadastro com dados, pessoas, histórico e LEDs ----
  if (req.method === 'POST' && p === '/api/hora') {
    return corpoDe(req, (f) => {
      const epoch = Number(f.get('epoch'));
      if (!epoch) return json(res, 400, { mensagem: 'Hora inválida.', codigo: 'hora_invalida' });
      horaBase = { epoch, em: agora() };
      json(res, 200, { mensagem: 'Hora sincronizada.', codigo: 'ok' });
    });
  }
  if (req.method === 'POST' && p === '/api/cadastro') {
    return corpoDe(req, (f) => {
      postsApi++;
      const dados = { nome: limpar(f.get('nome'), 60), tipo: tipoValido(f.get('tipo')), matricula: limpar(f.get('matricula'), 30), curso: limpar(f.get('curso'), 40), dedo: limpar(f.get('dedo'), 30) };
      if (!dados.nome) return json(res, 400, { mensagem: 'Informe o nome da pessoa.', codigo: 'nome_obrigatorio' });
      const r = solicitar('painel', dados);
      if (r === 'iniciado') return json(res, 200, { mensagem: 'Cadastro iniciado. Você tem 30 segundos.', codigo: 'iniciado' });
      if (r === 'em_andamento') return json(res, 409, { mensagem: 'Já existe um cadastro em andamento.', codigo: 'em_andamento' });
      return json(res, 503, { mensagem: 'Leitor biométrico indisponível.', codigo: 'sensor_indisponivel' });
    });
  }
  if (req.method === 'GET' && p === '/api/usuarios') return json(res, 200, Array.from(usuarios.values()).map((u) => Object.assign({}, u, { presente: estaPresente(u) })));
  if (req.method === 'POST' && p === '/api/usuario') {
    if (!exigirAdmin(req, res)) return;
    return corpoDe(req, (f) => {
      const u = usuarios.get(Number(f.get('id')));
      if (!u) return json(res, 404, { mensagem: 'Pessoa não encontrada.', codigo: 'nao_encontrado' });
      if (f.has('nome')) { const nome = limpar(f.get('nome'), 60); if (!nome) return json(res, 400, { mensagem: 'O nome não pode ficar vazio.', codigo: 'nome_obrigatorio' }); u.nome = nome; }
      if (f.has('matricula')) u.matricula = limpar(f.get('matricula'), 30);
      if (f.has('curso')) u.curso = limpar(f.get('curso'), 40);
      if (f.has('tipo')) u.tipo = tipoValido(f.get('tipo'));
      if (f.has('dedo')) u.dedo = limpar(f.get('dedo'), 30);
      versao++;
      json(res, 200, { mensagem: 'Dados atualizados.', codigo: 'ok' });
    });
  }
  if (req.method === 'POST' && p === '/api/usuario/excluir') {
    if (!exigirAdmin(req, res)) return;
    return corpoDe(req, (f) => {
      const id = Number(f.get('id'));
      if (!id) return json(res, 400, { mensagem: 'ID inválido.', codigo: 'id_invalido' });
      if (!SENSOR_OK) return json(res, 503, { mensagem: 'Leitor biométrico indisponível.', codigo: 'sensor_indisponivel' });
      verificarPrazo();
      if (m.ativo) return json(res, 409, { mensagem: 'Termine ou cancele o cadastro antes de excluir.', codigo: 'cadastro_em_andamento' });
      if (manut.tipo) return json(res, 409, { mensagem: 'O leitor está ocupado com outra tarefa. Aguarde terminar.', codigo: 'manutencao_em_andamento' });
      const u = usuarios.get(id);
      usuarios.delete(id); sensorIds.delete(id);
      evento('exclusao', id, u ? u.nome : '');
      log('[WEB] Digital excluida: ID ' + id);
      json(res, 200, { mensagem: 'Digital excluída.', codigo: 'ok' });
    });
  }
  if (req.method === 'GET' && p === '/api/eventos') {
    const lim = Math.min(1000, Math.max(1, Number(url.searchParams.get('limite')) || 200));
    return json(res, 200, eventos.slice(-lim));
  }
  if (req.method === 'POST' && p === '/api/eventos/limpar') {
    if (!exigirAdmin(req, res)) return;
    eventos = []; versao++; log('[WEB] Historico de eventos apagado');
    return json(res, 200, { mensagem: 'Histórico apagado.', codigo: 'ok' });
  }
  if (req.method === 'GET' && (p === '/eventos.csv' || p === '/usuarios.csv')) {
    const linhas = p === '/eventos.csv'
      ? ['epoch;data_hora;uptime_s;tipo;id;nome;confianca;detalhe'].concat(eventos.map((e) => [e.t, dataLocal(e.t), e.up, e.tipo, e.id, csvCampo(e.nome), e.c, csvCampo(e.d)].join(';')))
      : ['id;nome;matricula;curso;tipo;dedo;criado_em;criado_em_data;presente'].concat(Array.from(usuarios.values()).map((u) => [u.id, csvCampo(u.nome), csvCampo(u.matricula), csvCampo(u.curso), csvCampo(u.tipo), csvCampo(u.dedo), u.criadoEm, dataLocal(u.criadoEm), estaPresente(u) ? 'sim' : 'nao'].join(';')));
    res.writeHead(200, { 'Content-Type': 'text/csv; charset=utf-8', 'Content-Disposition': 'attachment; filename=' + p.slice(1) });
    return res.end('\uFEFF' + linhas.join('\n') + '\n');
  }
  if (req.method === 'GET' && p === '/api/led') return json(res, 200, ledCfg);
  if (req.method === 'POST' && p === '/api/led') {
    if (!exigirAdmin(req, res)) return;
    return corpoDe(req, (f) => {
      for (const l of ledCfg) {
        if (!f.has('cor_' + l.chave)) continue;
        if (!/^#?[0-9a-fA-F]{6}$/.test(f.get('cor_' + l.chave)) || !['fixo', 'pisca'].includes(f.get('efeito_' + l.chave))) return json(res, 400, { mensagem: 'Cor ou efeito inválido.', codigo: 'led_invalido' });
      }
      for (const l of ledCfg) {
        if (!f.has('cor_' + l.chave)) continue;
        l.cor = ('#' + f.get('cor_' + l.chave).replace('#', '')).toUpperCase();
        l.efeito = f.get('efeito_' + l.chave);
        l.intervaloMs = Math.min(5000, Math.max(50, Number(f.get('int_' + l.chave)) || 500));
      }
      json(res, 200, { mensagem: 'Configuração dos LEDs salva.', codigo: 'ok' });
    });
  }
  if (req.method === 'POST' && p === '/api/led/testar') return corpoDe(req, (f) => /^#?[0-9a-fA-F]{6}$/.test(f.get('cor') || '') ? json(res, 200, { mensagem: 'Testando por 3 segundos.', codigo: 'ok' }) : json(res, 400, { mensagem: 'Cor ou efeito inválido.', codigo: 'led_invalido' }));
  if (req.method === 'POST' && p === '/api/led/padrao') { if (!exigirAdmin(req, res)) return; ledCfg = ledPadrao(); return json(res, 200, { mensagem: 'LEDs restaurados para o padrão.', codigo: 'ok' }); }

  // ---- Administrador e manutenção ----
  if (req.method === 'POST' && p === '/api/login') {
    return corpoDe(req, (f) => {
      if (agora() < bloqueadoAte) return json(res, 429, { mensagem: 'Muitas tentativas. Aguarde 30 segundos.', codigo: 'bloqueado' });
      if (f.get('senha') !== senhaAdmin) {
        if (++erros >= 5) { erros = 0; bloqueadoAte = agora() + 30000; log('[WEB] Login bloqueado por 30 s (muitas senhas erradas)'); }
        return json(res, 401, { mensagem: 'Senha incorreta.', codigo: 'senha_incorreta' });
      }
      erros = 0;
      const token = crypto.randomBytes(12).toString('hex');
      sessoes.add(token);
      if (sessoes.size > 4) sessoes.delete(sessoes.values().next().value);
      res.setHeader('Set-Cookie', 'bc_sessao=' + token + '; Path=/; SameSite=Strict; HttpOnly');
      json(res, 200, { mensagem: 'Administrador autenticado.', codigo: 'ok', senhaPadrao: senhaAdmin === 'admin' });
    });
  }
  if (req.method === 'POST' && p === '/api/logout') {
    sessoes.delete(cookieSessao(req));
    res.setHeader('Set-Cookie', 'bc_sessao=; Path=/; Max-Age=0');
    return json(res, 200, { mensagem: 'Sessão encerrada.', codigo: 'ok' });
  }
  if (req.method === 'POST' && p === '/api/admin/senha') {
    if (!exigirAdmin(req, res)) return;
    return corpoDe(req, (f) => {
      const nova = f.get('nova') || '';
      if (nova.length < 4 || nova.length > 32) return json(res, 400, { mensagem: 'A senha precisa ter de 4 a 32 caracteres.', codigo: 'senha_invalida' });
      senhaAdmin = nova; sessoes.clear();
      res.setHeader('Set-Cookie', 'bc_sessao=; Path=/; Max-Age=0');
      json(res, 200, { mensagem: 'Senha alterada. Entre de novo.', codigo: 'ok' });
    });
  }
  if (req.method === 'POST' && p === '/api/sincronizar') {
    if (!exigirAdmin(req, res) || !podeManutencao(res)) return;
    postsApi++;
    iniciarSincronizacao();
    return json(res, 200, { mensagem: 'Sincronizando com o leitor.', codigo: 'iniciado' });
  }
  if (req.method === 'POST' && p === '/api/usuarios/excluir') {
    if (!exigirAdmin(req, res)) return;
    return corpoDe(req, (f) => {
      if (!podeManutencao(res)) return;
      postsApi++;
      const ids = String(f.get('ids') || '').split(',').map(Number).filter((i) => i > 0 && i <= 65535).slice(0, 256);
      if (!ids.length) return json(res, 400, { mensagem: 'Nenhuma digital válida para excluir.', codigo: 'lista_invalida' });
      iniciarExclusao(ids);
      json(res, 200, { mensagem: 'Excluindo as digitais selecionadas.', codigo: 'iniciado' });
    });
  }
  if (req.method === 'POST' && p === '/api/usuarios/excluir-todos') {
    if (!exigirAdmin(req, res)) return;
    return corpoDe(req, (f) => {
      if (!podeManutencao(res)) return;
      if (f.get('confirmar') !== 'APAGAR') return json(res, 400, { mensagem: 'Confirmação ausente.', codigo: 'confirmacao' });
      postsApi++;
      const q = sensorIds.size;
      sensorIds.clear(); usuarios.clear();
      evento('exclusao', 0, '', q, 'todas');
      log('[WEB] Todas as digitais apagadas');
      json(res, 200, { mensagem: 'Todas as digitais foram apagadas.', codigo: 'ok' });
    });
  }

  // Só simulação
  if (req.method === 'POST' && p === '/_sim/ler') return json(res, 200, { ok: lerDigital(Number(url.searchParams.get('id')) || 0) });
  if (req.method === 'POST' && p === '/_sim/sensor') { const id = Number(url.searchParams.get('id')); if (url.searchParams.get('on') === '0') sensorIds.delete(id); else sensorIds.add(id); versao++; return json(res, 200, { ok: true, templates: sensorIds.size }); }
  if (req.method === 'POST' && p === '/_sim/avancar') return json(res, 200, { ok: avancar(url.searchParams.get('falha') || '') });
  if (req.method === 'POST' && p === '/_sim/tempo') { deslocamentoMs += Number(url.searchParams.get('s') || 0) * 1000; verificarPrazo(); return json(res, 200, { ok: true }); }
  if (req.method === 'POST' && p === '/_sim/botao') {
    verificarPrazo();
    if (m.ativo) log('[BOTAO] Ignorado: cadastro em andamento. Use Cancelar cadastro no painel');
    else solicitar('botao');
    return json(res, 200, { ok: true });
  }
  if (req.method === 'POST' && p === '/_sim/offline') { offlineDinamico = url.searchParams.get('on') === '1'; return json(res, 200, { offline: offlineDinamico }); }
  if (req.method === 'GET' && p === '/_sim/contadores') return json(res, 200, { posts: postsApi, status: consultasStatus });

  res.writeHead(404, { 'Content-Type': 'text/plain' });
  res.end('Rota não encontrada');
}).listen(PORTA, () => console.log('Painel de teste (SIMULAÇÃO) em http://localhost:' + PORTA +
  '  [prazo ' + PRAZO_S + ' s, cenário ' + CENARIO + (AUTO ? ', auto ' + AUTO : '') + (SENSOR_OK ? '' : ', sensor ausente') + (OFFLINE ? ', offline' : '') + ']'));
