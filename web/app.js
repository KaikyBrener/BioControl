/* BioControl - painel local do ESP32. Sem bibliotecas externas. */
'use strict';
(function () {

const $ = (s, r) => (r || document).querySelector(s);
const $$ = (s, r) => Array.from((r || document).querySelectorAll(s));
const corpo = document.body;
const REDE = corpo.dataset.rede;
const IP = location.hostname || '--';

/* ---------- Estado ---------- */
const estado = {
  conectado: null,     // null = aguardando a primeira resposta
  modo: null,          // 'Reconhecimento' | 'Cadastro'
  extras: {},          // resposta completa de /api/status
  recebidoEm: 0,       // performance.now() da última resposta de /api/status
  logs: [],            // linhas cruas de /api/logs
  logsOk: null,
  ocupado: false,
  cancelando: false    // cancelamento enviado, aguardando a confirmação do firmware
};
const renderizadores = [];
const aoMudarLogs = [];

/* ---------- Utilidades ---------- */
function definir(nome, texto) {
  $$('[data-b="' + nome + '"]').forEach(el => { if (el.textContent !== texto) el.textContent = texto; });
}
function el(tag, classe, texto) {
  const e = document.createElement(tag);
  if (classe) e.className = classe;
  if (texto != null) e.textContent = texto;
  return e;
}
function icone(nome, classe) {
  const ns = 'http://www.w3.org/2000/svg';
  const s = document.createElementNS(ns, 'svg');
  s.setAttribute('class', 'ic' + (classe ? ' ' + classe : ''));
  s.setAttribute('aria-hidden', 'true');
  const u = document.createElementNS(ns, 'use');
  u.setAttribute('href', '#i-' + nome);
  s.appendChild(u);
  return s;
}
function numero(v) { return typeof v === 'number' && isFinite(v); }

async function pedir(url, opcoes) {
  const ctrl = new AbortController();
  const limite = setTimeout(() => ctrl.abort(), 5000);
  try {
    return await fetch(url, Object.assign({ cache: 'no-store', signal: ctrl.signal }, opcoes));
  } finally {
    clearTimeout(limite);
  }
}

/* ---------- Tema ---------- */
const CHAVE_TEMA = 'bc-tema';
const prefereEscuro = matchMedia('(prefers-color-scheme: dark)');
function lerTema() {
  let v = null;
  try { v = localStorage.getItem(CHAVE_TEMA); } catch (e) { /* armazenamento bloqueado */ }
  return v === 'claro' || v === 'escuro' ? v : 'auto';
}
function salvarTema(v) {
  try {
    if (v === 'auto') localStorage.removeItem(CHAVE_TEMA);
    else localStorage.setItem(CHAVE_TEMA, v);
  } catch (e) { /* segue sem salvar */ }
}
function aplicarTema(pref) {
  const tema = pref === 'auto' ? (prefereEscuro.matches ? 'escuro' : 'claro') : pref;
  document.documentElement.setAttribute('data-theme', tema);
  const escuro = tema === 'escuro';
  $('#ic-tema').setAttribute('href', escuro ? '#i-sol' : '#i-lua');
  $('#btn-tema').setAttribute('aria-label', escuro ? 'Ativar tema claro' : 'Ativar tema escuro');
  $$('[data-tema]').forEach(b => b.setAttribute('aria-pressed', String(b.dataset.tema === pref)));
  renderizar();
}
function escolherTema(pref) { salvarTema(pref); aplicarTema(pref); }
$('#btn-tema').addEventListener('click', () => {
  const atual = document.documentElement.getAttribute('data-theme');
  escolherTema(atual === 'escuro' ? 'claro' : 'escuro');
});
const aoMudarSistema = () => { if (lerTema() === 'auto') aplicarTema('auto'); };
if (prefereEscuro.addEventListener) prefereEscuro.addEventListener('change', aoMudarSistema);
else if (prefereEscuro.addListener) prefereEscuro.addListener(aoMudarSistema);

/* ---------- Navegação por hash ---------- */
const TELAS = {
  visao: ['Visão Geral', 'BioControl'],
  operacao: ['Operação Biométrica', 'Operação'],
  logs: ['Logs e Diagnóstico', 'Logs e Diagnóstico'],
  digitais: ['Digitais cadastradas', 'Digitais'],
  presenca: ['Presença', 'Presença'],
  dashboard: ['Dashboard', 'Dashboard'],
  config: ['Configurações', 'Configurações']
};
function irPara(focar) {
  let id = location.hash.slice(1);
  if (!TELAS[id]) id = 'visao';
  $$('[data-tela]').forEach(s => { s.hidden = s.dataset.tela !== id; });
  $$('[data-nav]').forEach(a => {
    if (a.dataset.nav === id) a.setAttribute('aria-current', 'page');
    else a.removeAttribute('aria-current');
  });
  $('#titulo').textContent = TELAS[id][0];
  $('#titulo-m').textContent = TELAS[id][1];
  document.title = TELAS[id][0] + ' · BioControl';
  ajustarNumeros();
  aoAbrirTela(id);
  if (focar) {
    window.scrollTo(0, 0);
    $('#conteudo').focus({ preventScroll: true });
  }
}
addEventListener('hashchange', () => irPara(true));

$('#btn-menu').addEventListener('click', function () {
  const recolher = !corpo.classList.contains('sidebar-recolhida');
  corpo.classList.toggle('sidebar-recolhida', recolher);
  this.setAttribute('aria-expanded', String(!recolher));
  this.setAttribute('aria-label', recolher ? 'Mostrar menu lateral' : 'Recolher menu lateral');
});

/* ---------- Notificações ---------- */
// Toasts do SweetAlert2, servido pelo próprio ESP32 (sem CDN, sem internet).
// Cada evento gera UMA notificação: elas nascem de TRANSIÇÕES de estado (detectarEventos),
// nunca de cada consulta periódica a /api/status ou /api/logs.
let tempoAviso = 0;
function aviso(texto, tipo) {      // reserva: só é usada se o SweetAlert2 não carregar
  const a = $('#aviso');
  clearTimeout(tempoAviso);
  a.className = 'toast' + (tipo ? ' ' + tipo : '');
  a.textContent = texto;
  if (tipo === 'ok') tempoAviso = setTimeout(() => { a.textContent = ''; }, 5000);
}

const Toast = window.Swal ? Swal.mixin({
  toast: true,
  position: 'top-end',
  showConfirmButton: false,
  timerProgressBar: true,
  customClass: { popup: 'bc-toast' },
  didOpen: t => {                  // pausa a contagem enquanto o mouse está em cima
    t.addEventListener('mouseenter', Swal.stopTimer);
    t.addEventListener('mouseleave', Swal.resumeTimer);
  }
}) : null;
const TEMPO_TOAST = { success: 4500, info: 4500, warning: 6000, error: 7000 };
const ultimasNotificacoes = new Map();     // chave -> instante: barra a mesma mensagem em sequência

// icone: 'success' | 'info' | 'warning' | 'error'. "chave" identifica o evento (ex.: 'fim:3:sucesso').
function notificar(icone, titulo, texto, chave) {
  const k = chave || icone + '|' + titulo + '|' + (texto || '');
  const agora = performance.now();
  if (ultimasNotificacoes.has(k) && agora - ultimasNotificacoes.get(k) < 3000) return false;
  ultimasNotificacoes.set(k, agora);
  // Evento público: permite testar (e observar) cada notificação emitida.
  document.dispatchEvent(new CustomEvent('bc:notificacao', { detail: { icone: icone, titulo: titulo, texto: texto || '', chave: k } }));
  if (Toast) Toast.fire({ icon: icone, title: titulo, text: texto || undefined, timer: TEMPO_TOAST[icone] || 4500 });
  else aviso(titulo + (texto ? '. ' + texto : ''), icone === 'error' || icone === 'warning' ? 'erro' : 'ok');
  return true;
}

// O que já foi visto em /api/status (para notificar só o que MUDOU)
const visto = {
  pronto: false,            // já houve a primeira resposta (ponto de partida)
  conectado: null,          // último estado de comunicação notificado
  falhas: 0,                // falhas seguidas ao consultar o status
  tentativaIniciada: null,  // última tentativa cujo início já foi notificado
  fimChave: '',             // "tentativa:resultado" já notificado
  nFim: 0, nPerdas: 0, nVoltas: 0
};
function detectarEventos() {
  const x = estado.extras;
  const ativo = estado.modo === 'Cadastro';
  const tent = numero(x.tentativa) ? x.tentativa : 0;
  const res = typeof x.resultado === 'string' ? x.resultado : 'nenhum';
  const prazoS = numero(x.prazoS) && x.prazoS > 0 ? x.prazoS : PRAZO_PADRAO_S;
  const fimChave = !ativo && res !== 'nenhum' ? tent + ':' + res : '';

  if (!visto.pronto) {      // primeira resposta: só guarda o ponto de partida, sem notificar o que já existia
    visto.pronto = true;
    visto.tentativaIniciada = ativo ? tent : null;
    visto.fimChave = fimChave;
    return;
  }
  // Início: o firmware confirmou (status = Cadastro) numa tentativa nova
  if (ativo && tent !== visto.tentativaIniciada) {
    visto.tentativaIniciada = tent;
    notificar('info', 'Cadastro iniciado', 'Posicione o dedo no leitor. Você tem ' + prazoS + ' segundos.', 'inicio:' + tent);
  }
  // Fim: sucesso, falha, prazo ou cancelamento, conforme o resultado REAL informado pelo firmware
  if (fimChave && fimChave !== visto.fimChave) {
    visto.fimChave = fimChave;
    visto.nFim++;
    const d = descreverResultado(res, x.motivo, numero(x.id) ? x.id : 0, prazoS);
    if (d) notificar(d.icone, d.titulo, d.texto, 'fim:' + fimChave);
  }
}

/* ---------- Comunicação com o ESP32 ---------- */
let statusEmCurso = null;
async function lerStatus() {
  try {
    const r = await pedir('/api/status');
    if (!r.ok) throw new Error('Falha no status');
    const d = await r.json();
    estado.conectado = true;
    estado.modo = d.modo === 'Cadastro' ? 'Cadastro' : 'Reconhecimento';
    estado.extras = d;
    estado.recebidoEm = performance.now();
    visto.falhas = 0;
    if (visto.conectado === false) {
      notificar('success', 'Comunicação restabelecida', '', 'conexao:on:' + (++visto.nVoltas));
    }
    visto.conectado = true;
    detectarEventos();
    aposStatus();
  } catch (e) {
    // Sem resposta: os controles ficam bloqueados (estado desconhecido). Só continua consultando
    // (GET); nunca inicia nem cancela nada sozinho.
    estado.conectado = false;
    visto.falhas++;
    if (visto.falhas >= 2 && visto.conectado !== false) {
      visto.conectado = false;
      notificar('error', 'Sem comunicação com o ESP32', 'Não foi possível confirmar o estado do leitor. Os controles ficam bloqueados.', 'conexao:off:' + (++visto.nPerdas));
    }
  } finally {
    renderizar();
  }
}
// Só consulta o status (GET); nunca altera o modo. "forcar": depois de um comando, espera a
// consulta em curso (pode ser anterior ao comando) e consulta de novo.
function atualizarStatus(forcar) {
  if (statusEmCurso) return forcar ? statusEmCurso.then(() => atualizarStatus(false)) : statusEmCurso;
  statusEmCurso = lerStatus().finally(() => { statusEmCurso = null; });
  return statusEmCurso;
}

let lendoLogs = false;
async function atualizarLogs() {
  if (lendoLogs) return;
  lendoLogs = true;
  try {
    const r = await pedir('/api/logs');
    if (!r.ok) throw new Error('Falha nos logs');
    const d = await r.json();
    estado.logs = Array.isArray(d.logs) ? d.logs.map(String) : [];
    estado.logsOk = true;
  } catch (e) {
    estado.logsOk = false;
  } finally {
    lendoLogs = false;
    aoMudarLogs.forEach(f => f());
  }
}

// Envia um comando ao ESP32. Só lança erro em falha de rede/tempo; respostas 4xx/5xx voltam em "http".
async function comando(url, corpoForm) {
  const r = await pedir(url, {
    method: 'POST',
    headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
    body: corpoForm || ''
  });
  let dados = {};
  try { dados = await r.json(); } catch (e) { /* resposta sem JSON */ }
  return { ok: r.ok, http: r.status, dados: dados };
}
function motivoRede(e) { return e.name === 'AbortError' ? 'o ESP32 não respondeu a tempo' : 'sem comunicação'; }

/* ---------- Administrador ---------- */
// Senha simples só para editar/excluir/configurar. A sessão fica em um cookie (HttpOnly) no aparelho.
// Aviso: o painel usa HTTP puro; isto barra curiosos na rede, não quem espiona o Wi-Fi.
estado.senhaPadrao = false;
const souAdmin = () => estado.conectado === true && estado.extras.admin === true;
function textoErroLogin(r) {
  if (r.http === 429) return 'Muitas tentativas. Aguarde 30 segundos.';
  if (r.http === 401) return 'Senha incorreta.';
  return r.dados.mensagem || 'Erro ' + r.http;
}
// Abre o pedido de senha. Resolve true se entrou.
async function pedirSenha(motivo) {
  if (!window.Swal) {
    const senha = window.prompt('Senha de administrador');
    if (senha === null) return false;
    try {
      const r = await comando('/api/login', 'senha=' + encodeURIComponent(senha));
      if (r.ok) { estado.extras.admin = true; estado.senhaPadrao = r.dados.senhaPadrao === true; return true; }
      notificar('error', 'Não foi possível entrar', textoErroLogin(r), 'login:erro');
    } catch (e) { notificar('error', 'Não foi possível entrar', 'Falha de comunicação: ' + motivoRede(e) + '.', 'login:rede'); }
    return false;
  }
  const r = await Swal.fire({
    title: 'Senha de administrador',
    text: motivo || 'Esta ação precisa da senha de administrador.',
    input: 'password',
    inputAttributes: { autocomplete: 'current-password', autocapitalize: 'off', 'aria-label': 'Senha de administrador' },
    showCancelButton: true,
    confirmButtonText: 'Entrar',
    cancelButtonText: 'Voltar',
    customClass: { popup: 'bc-modal' },
    showLoaderOnConfirm: true,
    allowOutsideClick: () => !Swal.isLoading(),
    preConfirm: async senha => {
      if (!senha) { Swal.showValidationMessage('Digite a senha.'); return false; }
      try {
        const x = await comando('/api/login', 'senha=' + encodeURIComponent(senha));
        if (!x.ok) { Swal.showValidationMessage(textoErroLogin(x)); return false; }
        return x.dados;
      } catch (e) { Swal.showValidationMessage('Falha de comunicação: ' + motivoRede(e) + '.'); return false; }
    }
  });
  if (!r.isConfirmed) return false;
  estado.extras.admin = true;
  estado.senhaPadrao = r.value && r.value.senhaPadrao === true;
  notificar('success', 'Administrador conectado', estado.senhaPadrao ? 'Você ainda usa a senha de fábrica. Troque-a em Configurações.' : '', 'login:ok:' + Date.now());
  atualizarStatus(true);
  renderizar();
  return true;
}
function garantirAdmin(motivo) { return souAdmin() ? Promise.resolve(true) : pedirSenha(motivo); }
// Como comando(), mas pede a senha se o ESP32 responder 401 (sessão ausente ou expirada) e repete uma vez.
async function comandoAdmin(url, corpoForm, motivo) {
  let r = await comando(url, corpoForm);
  if (r.http === 401 && r.dados.codigo === 'nao_autorizado') {
    estado.extras.admin = false;
    if (!await pedirSenha(motivo)) return { ok: false, http: 0, dados: {}, cancelado: true };
    r = await comando(url, corpoForm);
  }
  return r;
}
async function sairAdmin() {
  try { await comando('/api/logout'); } catch (e) { /* sem rede: a sessão expira sozinha */ }
  estado.extras.admin = false;
  estado.senhaPadrao = false;
  notificar('info', 'Sessão de administrador encerrada', '', 'logout:' + Date.now());
  atualizarStatus(true);
  renderizar();
}
$('#btn-admin').addEventListener('click', () => { if (souAdmin()) sairAdmin(); else pedirSenha(); });
function renderAdmin() {
  const a = souAdmin();
  const b = $('#btn-admin');
  b.dataset.admin = a ? 'sim' : 'nao';
  b.disabled = estado.conectado !== true;
  b.setAttribute('aria-label', a ? 'Sair do modo administrador' : 'Entrar como administrador');
  definir('txt-admin', a ? 'Sair' : 'Admin');
  const u = $('#ic-admin');
  const alvo = a ? '#i-cadeado-aberto' : '#i-cadeado';
  if (u.getAttribute('href') !== alvo) u.setAttribute('href', alvo);
  $('#aviso-senha-padrao').hidden = !(a && estado.senhaPadrao);
  $('#btn-senha').disabled = estado.conectado !== true;
}
renderizadores.push(renderAdmin);
$('#btn-senha').addEventListener('click', async () => {
  if (!await garantirAdmin('Para trocar a senha, confirme a atual.')) return;
  if (!window.Swal) return;
  const r = await Swal.fire({
    title: 'Nova senha de administrador',
    text: 'De 4 a 32 caracteres. Depois de trocar, você entra de novo.',
    input: 'password',
    inputAttributes: { autocomplete: 'new-password', maxlength: '32', 'aria-label': 'Nova senha' },
    showCancelButton: true, confirmButtonText: 'Alterar senha', cancelButtonText: 'Voltar',
    customClass: { popup: 'bc-modal' },
    preConfirm: v => {
      if (!v || v.length < 4 || v.length > 32) { Swal.showValidationMessage('A senha precisa ter de 4 a 32 caracteres.'); return false; }
      return v;
    }
  });
  if (!r.isConfirmed) return;
  try {
    const x = await comandoAdmin('/api/admin/senha', 'nova=' + encodeURIComponent(r.value));
    if (x.cancelado) return;
    estado.extras.admin = false;
    estado.senhaPadrao = false;
    if (x.ok) notificar('success', 'Senha alterada', 'Entre de novo com a senha nova.', 'senha:' + Date.now());
    else notificar('error', 'Não foi possível alterar a senha', x.dados.mensagem || 'Erro ' + x.http, 'senha:erro');
  } catch (e) { notificar('error', 'Não foi possível alterar a senha', 'Falha de comunicação: ' + motivoRede(e) + '.', 'senha:rede'); }
  atualizarStatus(true);
  renderizar();
});

// Iniciar cadastro. O aviso "Cadastro iniciado" NÃO sai da resposta HTTP: sai de detectarEventos(),
// quando o status do firmware confirma o modo Cadastro.
async function iniciarCadastro() {
  if (estado.ocupado) return;
  // Pergunta quem é a pessoa antes de abrir o cadastro (o formulário só existe se o SweetAlert2 carregou).
  const f = await formularioPessoa({
    titulo: 'Novo cadastro',
    texto: 'Depois de confirmar, o leitor espera o dedo por até ' + (numero(estado.extras.prazoS) ? estado.extras.prazoS : PRAZO_PADRAO_S) + ' segundos.',
    confirmar: 'Iniciar cadastro',
    negar: 'Cadastrar sem dados'
  });
  if (f.cancelado) return;
  if (estado.ocupado) return;
  estado.ocupado = true;
  aplicarBotoes();
  try {
    const r = f.dados ? await comando('/api/cadastro', corpoPessoa(f.dados)) : await comando('/api/modo', 'modo=cadastro');
    await atualizarStatus(true);             // estado real primeiro
    await atualizarLogs();
    if (r.http === 409) notificar('warning', 'Já existe um cadastro em andamento', '', 'rej:em_andamento');
    else if (r.http === 503) notificar('error', 'Leitor biométrico indisponível', 'Reinicie o ESP32 e confira a ligação do sensor.', 'rej:sensor');
    else if (!r.ok) notificar('error', 'Não foi possível iniciar o cadastro', r.dados.mensagem || 'Erro ' + r.http, 'rej:' + r.http);
  } catch (e) {
    notificar('error', 'Não foi possível enviar o pedido', 'Falha de comunicação: ' + motivoRede(e) + '.', 'rej:rede');
    atualizarStatus(true);                   // só consulta: o cadastro pode ter começado mesmo sem a resposta
  } finally {
    estado.ocupado = false;
    aplicarBotoes();
  }
}

// Cancelamento explícito. Os controles só são liberados depois que o estado real do firmware
// confirma que a tentativa terminou (ou que ela continua ativa, se o cancelamento falhou).
async function cancelarCadastro() {
  if (estado.ocupado || estado.cancelando) return;
  estado.ocupado = true;
  estado.cancelando = true;
  renderizar();                              // mostra "Cancelando…" e bloqueia tudo
  try {
    const fimsAntes = visto.nFim;            // resultados já notificados antes deste cancelamento
    const r = await comando('/api/cadastro/cancelar');
    await atualizarStatus(true);
    await atualizarLogs();
    const aindaAtivo = estado.conectado === true && estado.modo === 'Cadastro';
    if (r.ok && aindaAtivo) {
      notificar('error', 'Cancelamento não confirmado', 'O leitor ainda informa cadastro em andamento.', 'cancel:nao_confirmado');
    } else if (r.http === 409 && visto.nFim === fimsAntes) {
      notificar('warning', 'Não há cadastro em andamento', '', 'cancel:sem_cadastro');
    } else if (!r.ok && r.http !== 409) {
      notificar('error', 'Não foi possível cancelar', r.dados.mensagem || 'Erro ' + r.http, 'cancel:' + r.http);
    }
    // Cancelamento confirmado: o aviso "Cadastro cancelado" sai de detectarEventos().
  } catch (e) {
    notificar('error', 'Não foi possível cancelar', 'Falha de comunicação: ' + motivoRede(e) + '. Consultando o estado real do leitor.', 'cancel:rede');
    await atualizarStatus(true);             // o cancelamento pode ter chegado ao ESP32: confirma pelo status
  } finally {
    estado.cancelando = false;
    estado.ocupado = false;
    renderizar();
  }
}

document.addEventListener('click', ev => {
  const b = ev.target.closest('[data-acao]');
  if (!b || b.disabled) return;
  const acao = b.dataset.acao;
  if (acao === 'cadastro') iniciarCadastro();
  else if (acao === 'cancelar') cancelarCadastro();
  // "reconhecimento" (seletor): o leitor já fica em reconhecimento e o botão fica bloqueado durante
  // o cadastro, então não há comando a enviar. O painel nunca troca o modo à mão.
});

/* ---------- Renderização comum ---------- */
function renderizar() {
  const c = estado.conectado;
  corpo.dataset.conexao = c === null ? 'espera' : (c ? 'ok' : 'off');
  corpo.dataset.modo = c && estado.modo ? estado.modo.toLowerCase() : '';
  corpo.dataset.leitor = c && estado.extras.leitor === 'indisponivel' ? 'indisponivel' : '';
  definir('ip', IP);
  definir('conexao', c === null ? 'Conectando…' : (c ? 'ESP32 conectado' : 'Sem comunicação com o ESP32'));
  definir('conexao-chip', c === null ? 'Conectando…' : (c ? 'ESP32 conectado · ' + IP : 'Sem comunicação com o ESP32'));
  definir('modo', c ? estado.modo : (c === false ? 'Sem comunicação com o ESP32' : '--'));
  const msgConexao = c === false
    ? 'Sem comunicação com o ESP32. Verifique se este aparelho está conectado à rede ' + REDE + '.'
    : '';
  if ($('#alerta-conexao').textContent !== msgConexao) $('#alerta-conexao').textContent = msgConexao;
  renderizadores.forEach(f => f());
  aplicarBotoes();
  ajustarNumeros();
}

/* ---------- Valores longos cabem na caixa (ex.: "Reconhecimento") ---------- */
function ajustarNumeros() {
  $$('.info-box-number').forEach(n => {
    n.style.fontSize = '';
    if (!n.clientWidth || n.scrollWidth <= n.clientWidth) return;
    const base = parseFloat(getComputedStyle(n).fontSize);
    n.style.fontSize = Math.max(14, Math.floor(base * n.clientWidth / n.scrollWidth)) + 'px';
  });
}
let tempoAjuste = 0;
addEventListener('resize', () => { clearTimeout(tempoAjuste); tempoAjuste = setTimeout(ajustarNumeros, 100); });

/* ---------- Relógio (hora do aparelho) ---------- */
function relogio() {
  const agora = new Date();
  definir('data', agora.toLocaleDateString('pt-BR', { day: 'numeric', month: 'long', year: 'numeric' }));
  definir('hora', agora.toLocaleTimeString('pt-BR'));
  definir('hora-curta', agora.toLocaleTimeString('pt-BR', { hour: '2-digit', minute: '2-digit' }));
}

/* ---------- Início ---------- */
function iniciar() {
  aplicarTema(lerTema());
  irPara(false);
  relogio();
  renderizar();
  atualizarStatus();
  atualizarLogs();
  setInterval(relogio, 1000);
  // Contagem regressiva na tela (visual). O ESP32 é quem encerra o cadastro: quando o
  // tempo local chega a zero, só confirma o resultado consultando o status.
  setInterval(() => {
    if (document.hidden || estado.conectado !== true || estado.modo !== 'Cadastro') return;
    renderOperacao();
    renderVisao();
    const i = infoCadastro();
    if (i.restanteMs !== null && i.restanteMs <= 0) atualizarStatus();
  }, 250);
  setInterval(() => { if (!document.hidden) atualizarStatus(); }, 1500);
  setInterval(() => { if (!document.hidden) atualizarLogs(); }, 1000);
  document.addEventListener('visibilitychange', () => {
    if (!document.hidden) { atualizarStatus(); atualizarLogs(); }
  });
}

/* ---------- Leitura dos logs ---------- */
// O firmware não envia horário (fase 2). Até lá a coluna mostra "--".
const SEM_HORA = '--:--:--';
const SEM_HORA_CURTA = '--:--';
function analisar(linha) {
  const m = /^\[([^\]\s]{1,16})\]\s?(.*)$/.exec(linha);
  return m ? { tag: m[1].toUpperCase(), msg: m[2], txt: linha } : { tag: '', msg: linha, txt: linha };
}
function classeTag(tag) {
  return { WEB: 'tag-web', SENSOR: 'tag-sensor', CADASTRO: 'tag-cad', ERRO: 'tag-erro' }[tag] || '';
}
function linhaLog(p) {
  const l = el('div', 'linha');
  l.appendChild(el('span', 'hora', SEM_HORA)).setAttribute('aria-hidden', 'true');
  if (p.tag) l.appendChild(el('span', 'tag ' + classeTag(p.tag), p.tag));
  l.appendChild(el('span', p.tag ? 'msg' : 'msg msg-larga', p.msg));   // textContent: nunca interpreta HTML
  return l;
}
const RE_ERRO = /\b(erro|falha)\b|nao combinaram|memoria cheia|nao foi possivel/i;

/* ---------- Estado do cadastro (vem do firmware) ---------- */
// O ESP32 decide o prazo, a etapa e o resultado. O navegador só mostra o que
// /api/status informa; a contagem na tela entre uma consulta e outra é só visual.
const PRAZO_PADRAO_S = 30;
const MOSTRAR_RESULTADO_S = 60;      // por quanto tempo o resultado fica em destaque

// Mensagens do firmware que indicam falha (usadas na lista de eventos)
const FALHAS = {
  'Falha na primeira leitura.': 'Falha na primeira leitura.',
  'Falha na segunda leitura.': 'Falha na segunda leitura.',
  'As digitais nao combinaram.': 'As duas leituras não combinaram.',
  'Erro ao salvar a digital.': 'Erro ao salvar a digital no sensor.',
  'Memoria cheia!': 'A memória do sensor está cheia.',
  'Nao foi possivel consultar os IDs.': 'Não foi possível consultar a memória do sensor.'
};
// Motivos de falha enviados em /api/status (campo "motivo")
const MOTIVOS = {
  primeira_leitura: 'Falha na primeira leitura da digital.',
  segunda_leitura: 'Falha na segunda leitura da digital.',
  digitais_diferentes: 'As duas leituras não combinaram. Use o mesmo dedo nas duas.',
  erro_gravar: 'Erro ao gravar a digital no sensor.',
  memoria_cheia: 'A memória do sensor está cheia.',
  sensor_comunicacao: 'O leitor deixou de responder.',
  digital_ja_cadastrada: 'Esta digital já está cadastrada.',
  interno: 'Erro interno do leitor.'
};
// Etapas enviadas em /api/status (campo "etapa"): [título, instrução]
const TEXTO_ETAPA = [
  ['Preparando cadastro', 'Procurando uma posição livre na memória do sensor.'],
  ['Aguardando digital', 'Posicione o dedo no leitor biométrico e mantenha até o aviso de leitura concluída.'],
  ['Retire o dedo', 'Afaste o dedo do leitor para fazer a segunda leitura.'],
  ['Posicione novamente', 'Coloque o mesmo dedo outra vez no leitor.'],
  ['Gravando digital', 'Aguarde enquanto o leitor confirma e grava a digital.']
];

function infoCadastro() {
  const x = estado.extras || {};
  const c = estado.conectado === true;
  const ativo = c && estado.modo === 'Cadastro';
  const passouMs = estado.recebidoEm ? performance.now() - estado.recebidoEm : 0;
  const prazoS = numero(x.prazoS) && x.prazoS > 0 ? x.prazoS : PRAZO_PADRAO_S;
  const resultado = c && typeof x.resultado === 'string' ? x.resultado : 'nenhum';
  const haS = numero(x.encerradoHaS) ? x.encerradoHaS + passouMs / 1000 : Infinity;
  const recente = !ativo && resultado !== 'nenhum' && haS <= MOSTRAR_RESULTADO_S;
  return {
    ativo: ativo,
    prazoS: prazoS,
    restanteMs: ativo && numero(x.cadastroRestanteMs) ? Math.max(0, x.cadastroRestanteMs - passouMs) : null,
    etapa: numero(x.etapa) ? Math.max(0, Math.min(4, x.etapa)) : 0,
    leitorOk: !(c && x.leitor === 'indisponivel'),
    resultado: recente ? resultado : 'nenhum',
    motivo: typeof x.motivo === 'string' ? x.motivo : '',
    id: numero(x.id) ? x.id : 0
  };
}
function segundosRestantes(i) { return i.restanteMs === null ? null : Math.ceil(i.restanteMs / 1000); }

// Descreve o resultado REAL do último cadastro (vem do firmware). Usado nos cartões e nas notificações.
function descreverResultado(resultado, motivo, id, prazoS) {
  switch (resultado) {
    case 'sucesso':
      return { icone: 'success', titulo: 'Digital cadastrada com sucesso', texto: id ? 'ID ' + id : '' };
    case 'falha':
      return { icone: 'error', titulo: 'Não foi possível concluir o cadastro', texto: motivo === 'digital_ja_cadastrada' ? 'Esta digital já está cadastrada' + (id ? ' (ID ' + id + ')' : '') + '. Use outro dedo.' : MOTIVOS[motivo] || 'O leitor encerrou a tentativa.' };
    case 'expirado':
      return { icone: 'warning', titulo: 'Tempo de cadastro encerrado', texto: 'Os ' + prazoS + ' segundos acabaram sem concluir.' };
    case 'cancelado':
      return { icone: 'info', titulo: 'Cadastro cancelado', texto: '' };
  }
  return null;
}
// Texto dos cartões: o resultado recente + a confirmação de que o leitor voltou ao reconhecimento
function textoResultado(i) {
  const d = descreverResultado(i.resultado, i.motivo, i.id, i.prazoS);
  if (!d) return null;
  return { titulo: d.titulo, texto: (d.texto ? d.texto.replace(/\.$/, '') + '. ' : '') + 'O leitor voltou ao reconhecimento.' };
}

// Bloqueio dos controles conforme o estado REAL do firmware (a proteção de verdade está no
// firmware, que também recusa pedidos indevidos; aqui só se evita enviá-los):
//  - sem comunicação ou durante uma requisição: tudo bloqueado;
//  - cadastro em andamento: sem novo cadastro e sem troca de modo; só "Cancelar cadastro";
//  - leitor indisponível: sem cadastro.
function aplicarBotoes() {
  const i = infoCadastro();
  const bloqueado = estado.ocupado || estado.conectado !== true;
  $$('[data-acao]').forEach(b => {
    const acao = b.dataset.acao;
    let off = bloqueado;
    if (acao === 'cadastro') off = off || i.ativo || !i.leitorOk;
    else if (acao === 'reconhecimento') off = off || i.ativo;
    else if (acao === 'cancelar') off = off || !i.ativo || estado.cancelando;
    b.disabled = off;
    if (acao === 'cancelar') b.setAttribute('aria-busy', String(!!estado.cancelando));
  });
  definir('rot-cancelar', estado.cancelando ? 'Cancelando…' : 'Cancelar cadastro');
}

// Eventos legíveis a partir das mensagens do firmware
function paraEvento(msg, seguinte) {
  const m = msg.msg;
  const id = seguinte && /^ID( cadastrado)?: (\d+)/.exec(seguinte.msg);
  if (m === 'DIGITAL RECONHECIDA!') return ['ev-ok', 'check', 'Digital reconhecida', id ? 'ID ' + id[2] : 'Acesso aprovado'];
  if (m === 'Digital nao cadastrada.') return ['ev-erro', 'x', 'Digital não cadastrada', 'Acesso negado'];
  if (m === 'CADASTRO CONCLUIDO!') return ['ev-ok', 'check', 'Digital cadastrada', id ? 'Novo registro (ID ' + id[2] + ')' : 'Novo registro'];
  if (m === 'Modo RECONHECIMENTO ativo.') return ['', 'ponto', 'Aguardando biometria', 'Aproxime o dedo para leitura'];
  if (/Modo alterado para RECONHECIMENTO/.test(m)) return ['ev-info', 'escudo', 'Modo reconhecimento ativado', 'Alterado pelo painel'];
  if (/Modo alterado para CADASTRO/.test(m)) return ['ev-aviso', 'usuario-mais', 'Modo cadastro ativado', 'Alterado pelo painel'];
  if (msg.tag === 'BOTAO') return ['ev-info', 'trocar', 'Modo alterado', 'Pelo botão físico'];
  if (msg.tag === 'CADASTRO' && /^Prazo de \d+ s esgotado/.test(m)) return ['ev-aviso', 'relogio', 'Tempo de cadastro encerrado', 'Voltou ao reconhecimento'];
  if (msg.tag === 'CADASTRO' && /^Cadastro cancelado/.test(m)) return ['ev-info', 'x', 'Cadastro cancelado', 'Voltou ao reconhecimento'];
  if (msg.tag === 'CADASTRO' && /^Cadastro iniciado/.test(m)) return ['ev-aviso', 'usuario-mais', 'Cadastro solicitado', 'Prazo de 30 segundos'];
  if (msg.tag === 'SENSOR' && /conectado/.test(m)) return ['ev-ok', 'check', 'Leitor conectado', 'Sensor biométrico respondendo'];
  if (m === 'Servidor HTTP iniciado') return ['ev-ok', 'check', 'Painel disponível', 'Servidor HTTP na porta 80'];
  if (m === 'Inicializando...') return ['ev-ok', 'check', 'ESP32 iniciado', 'Sistema ligado'];
  if (FALHAS[m]) return ['ev-erro', 'x', 'Falha no cadastro', FALHAS[m]];
  if (msg.tag === 'ERRO') return ['ev-erro', 'alerta', 'Erro', m];
  if (RE_ERRO.test(m)) return ['ev-erro', 'alerta', 'Erro', m];
  return null;
}
function eventosRecentes(logs, max) {
  const ps = logs.map(analisar);
  const lista = [];
  for (let i = ps.length - 1; i >= 0 && lista.length < max; i--) {
    const ev = paraEvento(ps[i], ps[i + 1]);
    if (ev) lista.push(ev);
  }
  return lista;
}
function desenharEventos(ul, eventos) {
  ul.replaceChildren();
  if (!eventos.length) {
    ul.appendChild(el('li', 'vazio', estado.logsOk === false ? 'Não foi possível carregar os eventos.' : 'Nenhum evento registrado ainda.'));
    return;
  }
  eventos.forEach(ev => {
    const li = el('li');
    const h = el('span', 'ev-hora', ev[4] || SEM_HORA_CURTA);
    h.setAttribute('aria-hidden', 'true');
    li.appendChild(h);
    const ic = el('span', 'ev-ic ' + ev[0]);
    ic.appendChild(icone(ev[1]));
    li.appendChild(ic);
    const tx = el('span');
    tx.appendChild(el('span', 'ev-titulo', ev[2]));
    tx.appendChild(el('span', 'ev-sub', ev[3]));
    li.appendChild(tx);
    ul.appendChild(li);
  });
}

/* ---------- Gráfico de eventos (SVG puro) ---------- */
// serie: [{ rotulo: '19:00', aprov: n, neg: n }] ou null quando indisponível.
function desenharGrafico(svg, serie) {
  const NS = 'http://www.w3.org/2000/svg';
  const W = 640, H = 250, m = { l: 34, r: 62, t: 28, b: 30 };
  const w = W - m.l - m.r, h = H - m.t - m.b;
  const add = (tag, at, texto) => {
    const e = document.createElementNS(NS, tag);
    for (const k in at) e.setAttribute(k, at[k]);
    if (texto != null) e.textContent = texto;
    svg.appendChild(e);
    return e;
  };
  svg.replaceChildren();
  svg.setAttribute('viewBox', '0 0 ' + W + ' ' + H);

  if (!serie || !serie.length) {
    for (let k = 0; k <= 4; k++) add('line', { class: k ? 'grade' : 'eixo', x1: m.l, x2: W - m.r, y1: m.t + h - k * h / 4, y2: m.t + h - k * h / 4 });
    add('text', { class: 'vazio-titulo', x: m.l + w / 2, y: m.t + h / 2 - 8, 'text-anchor': 'middle' }, 'Dados indisponíveis');
    add('text', { x: m.l + w / 2, y: m.t + h / 2 + 16, 'text-anchor': 'middle' }, 'Aguardando o histórico do leitor.');
    svg.setAttribute('aria-label', 'Gráfico de eventos indisponível: aguardando o histórico do leitor.');
    return;
  }

  const pts = serie.map(p => {
    const a = Math.max(0, +p.aprov || 0), n = Math.max(0, +p.neg || 0);
    return { r: p.rotulo, a: a, n: n, t: a + n };
  });
  const maior = Math.max.apply(null, pts.map(p => p.t));
  const topo = Math.max(4, Math.ceil(maior / 4) * 4);
  const x = i => m.l + (pts.length > 1 ? i * w / (pts.length - 1) : w / 2);
  const y = v => m.t + h - v / topo * h;

  for (let k = 0; k <= 4; k++) {
    const v = k * topo / 4;
    add('line', { class: k ? 'grade' : 'eixo', x1: m.l, x2: W - m.r, y1: y(v), y2: y(v) });
    add('text', { x: m.l - 8, y: y(v) + 4, 'text-anchor': 'end' }, String(v));
  }
  const passo = Math.max(1, Math.ceil(pts.length / 6));
  pts.forEach((p, i) => {
    if (i % passo === 0 && p.r) add('text', { x: x(i), y: H - 8, 'text-anchor': 'middle' }, p.r);
  });

  const linha = campo => pts.map((p, i) => (i ? 'L' : 'M') + x(i).toFixed(1) + ' ' + y(p[campo]).toFixed(1)).join('');
  add('path', { class: 'a-aprov', d: linha('a') + 'L' + x(pts.length - 1).toFixed(1) + ' ' + y(0) + 'L' + x(0).toFixed(1) + ' ' + y(0) + 'Z' });
  add('path', { class: 'l-neg', d: linha('n') });
  add('path', { class: 'l-aprov', d: linha('a') });
  add('path', { class: 'l-total', d: linha('t') });

  // Rótulos diretos no fim das linhas, sem sobreposição
  const ult = pts.length - 1;
  const rot = [['r-total', 'Total', y(pts[ult].t)], ['r-aprov', 'Aprov.', y(pts[ult].a)], ['r-neg', 'Neg.', y(pts[ult].n)]]
    .sort((p, q) => p[2] - q[2]);
  for (let k = 1; k < rot.length; k++) rot[k][2] = Math.max(rot[k][2], rot[k - 1][2] + 15);
  rot.forEach(r => add('text', { class: r[0], x: x(ult) + 10, y: r[2] + 4 }, r[1]));
  add('circle', { class: 'p-total', cx: x(ult), cy: y(pts[ult].t), r: 4 });

  // Pico anotado
  let ip = 0;
  pts.forEach((p, i) => { if (p.t > pts[ip].t) ip = i; });
  if (pts[ip].t > 0) {
    add('circle', { class: 'p-total', cx: x(ip), cy: y(pts[ip].t), r: 4.5 });
    add('text', { class: 'r-pico', x: x(ip), y: y(pts[ip].t) - 10, 'text-anchor': 'middle' }, String(pts[ip].t));
  }

  const soma = pts.reduce((s, p) => [s[0] + p.a, s[1] + p.n], [0, 0]);
  svg.setAttribute('aria-label', 'Eventos do leitor: ' + (soma[0] + soma[1]) + ' no período (' + soma[0] +
    ' aprovações, ' + soma[1] + ' negativas). Pico de ' + pts[ip].t + (pts[ip].r ? ' às ' + pts[ip].r : '') + '.');
}
window.BioControlGrafico = desenharGrafico;   // usado pela página de teste em preview/

/* ---------- Visão Geral ---------- */
function renderVisao() {
  const i = infoCadastro(), c = estado.conectado, cad = i.ativo;
  const seg = segundosRestantes(i);
  const etapa = TEXTO_ETAPA[i.etapa];

  definir('leitor', c === null ? '--' : !c ? 'Sem comunicação' : !i.leitorOk ? 'Indisponível' : cad ? 'Em cadastro' : 'Pronto');
  definir('leitor-sub', c === null ? 'Carregando…' : !c ? 'O ESP32 não responde' : !i.leitorOk ? 'Sensor não encontrado' : cad ? 'Registrando nova digital' : 'Aguardando biometria');
  definir('modo-valor', c ? estado.modo : '--');
  definir('modo-sub', c === null ? 'Carregando…' : !c ? 'Sem comunicação com o ESP32' : cad ? 'Registrando nova digital' : 'Leitura contínua');
  $$('[data-b="selo-modo"]').forEach(s => { s.hidden = !c; });
  const tent = !c ? ['--', c === null ? 'Carregando…' : 'Sem comunicação'] :
    cad ? ['Em andamento', i.etapa >= 1 ? 'Etapa ' + i.etapa + ' de 4' : 'Preparando o leitor'] :
    i.resultado === 'sucesso' ? ['Concluída', i.id ? 'ID ' + i.id : 'Digital salva'] :
    i.resultado === 'falha' ? ['Falhou', 'Veja o aviso no topo'] :
    i.resultado === 'expirado' ? ['Expirada', 'Passaram os ' + i.prazoS + ' s'] :
    i.resultado === 'cancelado' ? ['Cancelada', 'Cancelada no painel ou no botão'] :
    ['Inativa', 'Nenhuma em andamento'];
  definir('tentativa', tent[0]);
  definir('tentativa-sub', tent[1]);

  definir('op-estado', c === null ? 'Conectando…' : !c ? 'Sem comunicação' : !i.leitorOk ? 'Leitor indisponível' : cad ? 'Cadastro em andamento' : 'Pronto para leitura');
  definir('op-dica', c === null ? 'Aguardando o ESP32' : !c ? 'Verifique a conexão com a rede ' + REDE : !i.leitorOk ? 'Reinicie o ESP32 e confira a ligação do sensor' : cad ? etapa[0] : 'Aproxime o dedo no leitor biométrico');
  definir('op-titulo', cad ? 'Cadastro em andamento' : 'Solicitar cadastro');
  definir('cad-texto', 'O leitor ficará no modo de cadastro por até ' + i.prazoS + ' segundos. Depois desse tempo, volta automaticamente ao reconhecimento.');
  definir('cad-nota', cad
    ? etapa[1] + (seg !== null ? ' Restam ' + seg + ' s.' : '')
    : 'O cadastro dura até ' + i.prazoS + ' segundos e o leitor volta ao reconhecimento automaticamente.');
}
renderizadores.push(renderVisao);

function renderLogsVisao() {
  if (estado.dadosOk !== true) desenharEventos($('#lista-eventos'), eventosRecentes(estado.logs, 5));
  const caixa = $('#mini-logs');
  caixa.replaceChildren();
  const ultimas = estado.logs.slice(-6).reverse().map(analisar);
  if (!ultimas.length) caixa.appendChild(el('div', 'vazio', estado.logsOk === false ? 'Não foi possível carregar os logs.' : 'Aguardando mensagens…'));
  ultimas.forEach(p => caixa.appendChild(linhaLog(p)));
  renderVisao();
}
aoMudarLogs.push(renderLogsVisao);
desenharGrafico($('#grafico'), null);

/* ---------- Operação Biométrica ---------- */
const CIRCUNFERENCIA = 2 * Math.PI * 90;
function mmss(s) { return String(Math.floor(s / 60)).padStart(2, '0') + ':' + String(s % 60).padStart(2, '0'); }
function renderOperacao() {
  const i = infoCadastro(), c = estado.conectado, cad = i.ativo;
  const seg = segundosRestantes(i);
  const prazoMs = i.prazoS * 1000;
  const res = textoResultado(i);

  definir('faixa-texto', estado.cancelando ? 'Cancelando o cadastro…' : 'O leitor volta ao reconhecimento automaticamente ao fim do tempo.');
  definir('tempo-mmss', seg === null ? '--:--' : mmss(seg));
  const arco = $('#arco');
  arco.style.strokeDasharray = CIRCUNFERENCIA;
  arco.style.strokeDashoffset = i.restanteMs === null ? CIRCUNFERENCIA : CIRCUNFERENCIA * (1 - Math.min(i.restanteMs, prazoMs) / prazoMs);
  definir('seg', cad ? (seg === null ? '--' : seg + 's') : '');
  definir('seg-rotulo', c === null ? 'Conectando…' : !c ? 'Sem comunicação' :
    !cad ? 'Reconhecimento' : seg === null ? 'tempo indisponível' : 'restantes');

  const t = c === null ? ['Conectando…', 'Aguardando a primeira resposta do ESP32.'] :
    !c ? ['Sem comunicação com o ESP32', 'Verifique se este aparelho está conectado à rede ' + REDE + '.'] :
    cad ? TEXTO_ETAPA[i.etapa] :
    res ? [res.titulo, res.texto] :
    !i.leitorOk ? ['Leitor indisponível', 'O sensor biométrico não respondeu ao ligar. Confira a ligação do sensor e reinicie o ESP32.'] :
    ['Leitor em reconhecimento', 'Aproxime o dedo para realizar a leitura. Para registrar uma nova digital, inicie um cadastro de até ' + i.prazoS + ' segundos.'];
  definir('cad-titulo', t[0]);
  definir('cad-desc', t[1]);

  // Passo a passo: a etapa vem do firmware (1 a 4), não é deduzida dos logs.
  $$('#passos .passo').forEach(li => {
    const n = +li.dataset.passo;
    let st = 'Aguardando', cls = '';
    if (cad) {
      if (n < i.etapa) { st = 'Concluído'; cls = 'feito'; }
      else if (n === i.etapa) { st = 'Em andamento'; cls = 'atual'; }
    } else if (i.resultado === 'sucesso') {
      st = 'Concluído'; cls = 'feito';
    } else if (i.resultado !== 'nenhum') {
      if (n < i.etapa) { st = 'Concluído'; cls = 'feito'; }
      else if (n === i.etapa) {
        st = i.resultado === 'falha' ? 'Falhou' : i.resultado === 'expirado' ? 'Tempo esgotado' : 'Interrompido';
        cls = i.resultado === 'cancelado' ? '' : 'falha';
      }
    }
    li.className = 'passo' + (cls ? ' ' + cls : '');
    if (cls === 'atual') li.setAttribute('aria-current', 'step'); else li.removeAttribute('aria-current');
    const stEl = $('.passo-st', li);
    if (stEl.textContent !== st) stEl.textContent = st;
    const num = $('.passo-num', li);
    const feito = cls === 'feito';
    if ((num.dataset.feito === '1') !== feito || !num.firstChild) {
      num.dataset.feito = feito ? '1' : '0';
      num.replaceChildren(feito ? icone('check') : document.createTextNode(String(n)));
    }
  });

  $$('.seg [data-acao]').forEach(b => {
    b.setAttribute('aria-pressed', String(!!c && !!estado.modo && estado.modo.toLowerCase() === b.dataset.acao));
  });
}
renderizadores.push(renderOperacao);

aoMudarLogs.push(() => {
  const caixa = $('#registro-op');
  caixa.replaceChildren();
  const ultimas = estado.logs.slice(-6).reverse().map(analisar);
  if (!ultimas.length) caixa.appendChild(el('div', 'vazio', estado.logsOk === false ? 'Não foi possível carregar os logs.' : 'Aguardando mensagens…'));
  ultimas.forEach(p => caixa.appendChild(linhaLog(p)));
  renderOperacao();
});
/* ---------- Logs e Diagnóstico ---------- */
const MAX_CLIENTES = corpo.dataset.maxClientes;
const TAGS_BASE = ['WEB', 'SENSOR', 'CADASTRO', 'ERRO'];
const consoleEl = $('#console');
let filtro = 'TODOS';
let pausado = false;
let exibidas = [];        // [{ p: linha analisada, el: elemento ou null se filtrada }]
let chavesFiltro = '';

function passaFiltro(p) {
  return filtro === 'TODOS' || (filtro === 'SEM' ? !p.tag : p.tag === filtro);
}
// Quantas linhas saíram do início do buffer circular (o conteúdo novo continua o antigo).
function deslocamento(antigo, novo) {
  for (let k = 0; k <= antigo.length; k++) {
    const n = antigo.length - k;
    if (n > novo.length) continue;
    let igual = true;
    for (let i = 0; i < n && igual; i++) igual = antigo[k + i] === novo[i];
    if (igual) return k;
  }
  return antigo.length;
}
function noFimDoConsole() {
  return consoleEl.scrollTop + consoleEl.clientHeight >= consoleEl.scrollHeight - 25;
}
function adicionarNoConsole(texto) {
  const item = { p: analisar(texto), el: null };
  if (passaFiltro(item.p)) {
    item.el = linhaLog(item.p);
    consoleEl.appendChild(item.el);
  }
  exibidas.push(item);
}
function avisoConsole() {
  const v = $('#console-vazio');
  const visiveis = exibidas.some(i => i.el);
  v.hidden = visiveis;
  v.textContent = estado.logsOk === false && !exibidas.length ? 'Não foi possível carregar os logs.' :
    exibidas.length ? 'Nenhuma mensagem com esta tag.' : 'Aguardando mensagens…';
}
function redesenharConsole() {
  consoleEl.replaceChildren();
  exibidas = [];
  estado.logs.forEach(adicionarNoConsole);
  avisoConsole();
  consoleEl.scrollTop = consoleEl.scrollHeight;
}
function atualizarConsole() {
  const antigo = exibidas.map(i => i.p.txt);
  const novo = estado.logs;
  const k = deslocamento(antigo, novo);
  const estavaNoFim = noFimDoConsole();
  exibidas.splice(0, k).forEach(i => { if (i.el) i.el.remove(); });
  novo.slice(antigo.length - k).forEach(adicionarNoConsole);
  avisoConsole();
  if (estavaNoFim) consoleEl.scrollTop = consoleEl.scrollHeight;
}

function desenharFiltros() {
  const ps = estado.logs.map(analisar);
  const conta = { TODOS: ps.length, SEM: 0 };
  ps.forEach(p => {
    if (p.tag) conta[p.tag] = (conta[p.tag] || 0) + 1;
    else conta.SEM++;
  });
  const extras = Object.keys(conta).filter(t => t !== 'TODOS' && t !== 'SEM' && TAGS_BASE.indexOf(t) < 0).sort();
  const chaves = ['TODOS'].concat(TAGS_BASE, extras, conta.SEM ? ['SEM'] : []);
  if (chaves.indexOf(filtro) < 0) { filtro = 'TODOS'; redesenharConsole(); }
  const caixa = $('#filtros');
  if (chaves.join() !== chavesFiltro) {
    chavesFiltro = chaves.join();
    caixa.replaceChildren();
    chaves.forEach(ch => {
      const b = el('button', 'chip');
      b.type = 'button';
      b.dataset.filtro = ch;
      caixa.appendChild(b);
    });
  }
  $$('.chip', caixa).forEach(b => {
    const ch = b.dataset.filtro;
    b.textContent = (ch === 'TODOS' ? 'Todos' : ch === 'SEM' ? 'Sem tag' : ch) + ' · ' + (conta[ch] || 0);
    b.setAttribute('aria-pressed', String(ch === filtro));
  });
}
$('#filtros').addEventListener('click', ev => {
  const b = ev.target.closest('.chip');
  if (!b || b.dataset.filtro === filtro) return;
  filtro = b.dataset.filtro;
  desenharFiltros();
  redesenharConsole();
});

function seloLogs() {
  const s = $('#selo-logs');
  const tipo = estado.logsOk === false ? ['badge-erro', 'Não foi possível carregar os logs', 'Sem logs'] :
    pausado ? ['badge-warn', 'Pausado', 'Pausado'] :
    ['badge-ok', 'Atualização automática · 1 s', 'Auto · 1 s'];
  s.className = 'badge card-tools ' + tipo[0];
  definir('selo-logs', tipo[1]);
  definir('selo-logs-m', tipo[2]);
}
$('#btn-pausar').addEventListener('click', function () {
  pausado = !pausado;
  this.setAttribute('aria-pressed', String(pausado));
  $('#txt-pausar').textContent = pausado ? 'Retomar' : 'Pausar';
  $('#ic-pausar').setAttribute('href', pausado ? '#i-play' : '#i-pausar');
  if (!pausado) redesenharConsole();
  seloLogs();
});
$('#btn-baixar').addEventListener('click', () => {
  const agora = new Date();
  const texto = ['BioControl - logs exportados em ' + agora.toLocaleString('pt-BR') + ' (hora deste aparelho)', '']
    .concat(estado.logs).join('\r\n') + '\r\n';
  const a = document.createElement('a');
  a.href = URL.createObjectURL(new Blob([texto], { type: 'text/plain;charset=utf-8' }));
  a.download = 'biocontrol-logs-' + agora.toISOString().slice(0, 19).replace(/[:T]/g, '-') + '.txt';
  document.body.appendChild(a);
  a.click();
  a.remove();
  setTimeout(() => URL.revokeObjectURL(a.href), 1000);
});

function duracao(s) {
  s = Math.floor(s);
  return [Math.floor(s / 3600), Math.floor(s / 60) % 60, s % 60].map(v => String(v).padStart(2, '0')).join(':');
}
function renderDiagnostico() {
  const c = estado.conectado, x = estado.extras;
  definir('ap', c ? 'Ativo' : '--');
  definir('http-sub', c === null ? 'Carregando…' : c ? 'Respondendo normalmente' : 'Sem resposta');
  definir('clientes', (c && numero(x.clientes) ? x.clientes : '--') + ' de ' + MAX_CLIENTES);
  definir('clientes-sub', c && numero(x.clientes) ? 'Limite do ponto de acesso' : 'Contagem indisponível no firmware atual');
  definir('uptime', c && numero(x.uptimeS) ? duracao(x.uptimeS) : '--');
}
renderizadores.push(renderDiagnostico);

aoMudarLogs.push(() => {
  const erros = estado.logs.map(analisar).filter(p => p.tag === 'ERRO' || RE_ERRO.test(p.msg)).length;
  definir('erros', estado.logsOk === false && !estado.logs.length ? '--' : String(erros));
  definir('erros-sub', !estado.logs.length ? 'Sem mensagens ainda' :
    (erros ? 'Nas últimas ' : 'Nenhum erro nas últimas ') + estado.logs.length + ' mensagens');
  desenharFiltros();
  if (!pausado) atualizarConsole();
  seloLogs();
  ajustarNumeros();
});
/* ---------- Configurações ---------- */
document.addEventListener('click', ev => {
  const b = ev.target.closest('[data-tema]');
  if (b) escolherTema(b.dataset.tema);
});
/* ---------- Dados do banco: pessoas e histórico de eventos ---------- */
// O ESP32 guarda as pessoas e o histórico em arquivos. O painel só recarrega quando o campo
// "versao" de /api/status muda (ou seja, quando algo foi gravado).
estado.usuarios = [];
estado.eventos = [];
estado.dadosOk = null;
let lendoDados = false;
let ultimaTentativaDados = 0;
let horaEnviadaEm = 0;

function aposStatus() {
  const x = estado.extras;
  sincronizarHora();
  const reiniciou = numero(x.uptimeS) && numero(visto.uptime) && x.uptimeS < visto.uptime;
  if (numero(x.uptimeS)) visto.uptime = x.uptimeS;
  const mudou = numero(x.versao) && (x.versao !== visto.versaoDados || reiniciou);
  const tentarDeNovo = estado.dadosOk !== true && performance.now() - ultimaTentativaDados > 5000;
  if (mudou || tentarDeNovo) atualizarDados();
}

async function atualizarDados() {
  if (lendoDados || estado.conectado !== true) return;
  lendoDados = true;
  ultimaTentativaDados = performance.now();
  const versao = numero(estado.extras.versao) ? estado.extras.versao : null;
  try {
    const ru = await pedir('/api/usuarios');
    const re = await pedir('/api/eventos?limite=1000');
    if (!ru.ok || !re.ok) throw new Error('Falha nos dados');
    const u = await ru.json();
    const e = await re.json();
    estado.usuarios = Array.isArray(u) ? u : [];
    estado.eventos = Array.isArray(e) ? e : [];
    estado.dadosOk = true;
    visto.versaoDados = versao;
  } catch (err) {
    estado.dadosOk = false;
  } finally {
    lendoDados = false;
    renderDados();
  }
}

// O navegador informa a hora para o ESP32 datar os registros (ele não tem internet).
async function sincronizarHora() {
  const agora = Date.now();
  const x = estado.extras;
  const recente = horaEnviadaEm && agora - horaEnviadaEm < (x.hora ? 300000 : 5000);
  if (estado.conectado !== true || recente) return;
  horaEnviadaEm = agora;
  try {
    await comando('/api/hora', 'epoch=' + Math.floor(agora / 1000) + '&tz=' + (-new Date().getTimezoneOffset()));
  } catch (e) { horaEnviadaEm = 0; }
}

/* --- cálculos sobre os eventos --- */
const p2 = n => String(n).padStart(2, '0');
function chaveDia(d) { return d.getFullYear() + '-' + p2(d.getMonth() + 1) + '-' + p2(d.getDate()); }
function dataHora(t) {
  const d = new Date(t * 1000);
  return d.toLocaleDateString('pt-BR', { day: '2-digit', month: '2-digit' }) + ' ' + d.toLocaleTimeString('pt-BR', { hour: '2-digit', minute: '2-digit' });
}
function horaCurta(t) { return t > 0 ? new Date(t * 1000).toLocaleTimeString('pt-BR', { hour: '2-digit', minute: '2-digit' }) : null; }
function usuarioPorId(id) { return estado.usuarios.find(u => u.id === id) || null; }
function nomeAtual(e) { const u = usuarioPorId(e.id); return u ? u.nome : (e.nome || 'ID ' + e.id); }
const acertos = e => e.tipo === 'reconhecido';
const negados = e => e.tipo === 'negado';

function serieHoras(n) {
  const base = new Date(); base.setMinutes(0, 0, 0);
  const t0 = base.getTime() - (n - 1) * 3600000;
  const pts = [];
  for (let i = 0; i < n; i++) pts.push({ rotulo: p2(new Date(t0 + i * 3600000).getHours()) + 'h', aprov: 0, neg: 0 });
  estado.eventos.forEach(e => {
    if (!(e.t > 0)) return;
    const i = Math.floor((e.t * 1000 - t0) / 3600000);
    if (i < 0 || i >= n) return;
    if (acertos(e)) pts[i].aprov++; else if (negados(e)) pts[i].neg++;
  });
  return pts;
}
function serieDias(n) {
  const mapa = {};
  const pts = [];
  const hoje = new Date();
  for (let i = n - 1; i >= 0; i--) {
    const d = new Date(hoje.getFullYear(), hoje.getMonth(), hoje.getDate() - i);
    const p = { rotulo: p2(d.getDate()) + '/' + p2(d.getMonth() + 1), aprov: 0, neg: 0 };
    mapa[chaveDia(d)] = p;
    pts.push(p);
  }
  estado.eventos.forEach(e => {
    if (!(e.t > 0)) return;
    const p = mapa[chaveDia(new Date(e.t * 1000))];
    if (!p) return;
    if (acertos(e)) p.aprov++; else if (negados(e)) p.neg++;
  });
  return pts;
}
function contagemHoje() {
  const hoje = chaveDia(new Date());
  let a = 0, n = 0;
  estado.eventos.forEach(e => {
    if (!(e.t > 0) || chaveDia(new Date(e.t * 1000)) !== hoje) return;
    if (acertos(e)) a++; else if (negados(e)) n++;
  });
  return { a: a, n: n };
}
function acessosPorPessoa() {
  const m = {};
  estado.eventos.forEach(e => {
    if (!acertos(e)) return;
    const p = m[e.id] || (m[e.id] = { n: 0, ultimo: 0 });
    p.n++;
    if (e.t > p.ultimo) p.ultimo = e.t;
  });
  return m;
}

// Evento do banco -> [classe, ícone, título, subtítulo, hora]
function paraEventoBanco(e) {
  const nome = nomeAtual(e);
  const hora = horaCurta(e.t);
  const motivo = e.d ? MOTIVOS[e.d] || e.d : '';
  switch (e.tipo) {
    case 'reconhecido':
      if (e.d === 'saida') return ['ev-info', 'check', 'Saída registrada', nome, hora];
      if (e.d === 'entrada') return ['ev-ok', 'check', 'Entrada registrada', nome, hora];
      return ['ev-ok', 'check', 'Digital reconhecida', nome, hora];
    case 'negado': return ['ev-erro', 'x', 'Digital não cadastrada', 'Acesso negado', hora];
    case 'cadastro': return ['ev-ok', 'usuario-mais', 'Digital cadastrada', e.nome || nome, hora];
    case 'cadastro_falha': return ['ev-erro', 'x', 'Falha no cadastro', motivo || 'O leitor encerrou a tentativa.', hora];
    case 'cadastro_cancelado': return ['ev-info', 'x', 'Cadastro cancelado', e.nome || 'Cancelado pelo ' + (e.d || 'painel'), hora];
    case 'cadastro_expirado': return ['ev-aviso', 'relogio', 'Tempo de cadastro encerrado', e.nome || 'Voltou ao reconhecimento', hora];
    case 'exclusao':
      if (e.d === 'todas') return ['ev-aviso', 'lixeira', 'Todas as digitais apagadas', 'Memória do leitor limpa', hora];
      return ['ev-aviso', 'lixeira', 'Digital excluída', e.nome || 'ID ' + e.id, hora];
    case 'sincronizacao': {
      const m = /achadas=(\d+)/.exec(e.d || '');
      return ['ev-info', 'sincronizar', 'Leitor sincronizado', m ? m[1] + ' digitais encontradas no leitor' : 'Digitais conferidas', hora];
    }
    case 'sensor_perdido': return ['ev-erro', 'alerta', 'Leitor sem resposta', 'O painel tenta reconectar sozinho', hora];
    case 'sensor_conectado': return ['ev-ok', 'check', 'Leitor conectado', 'Sensor biométrico respondendo', hora];
  }
  return ['', 'ponto', e.tipo, e.d || '', hora];
}
function ultimosEventosBanco(max, origem) {
  const ev = origem || estado.eventos;
  const lista = [];
  for (let i = ev.length - 1; i >= 0 && lista.length < max; i--) lista.push(paraEventoBanco(ev[i]));
  return lista;
}

/* --- Visão Geral: atividade, KPI e gráfico vindos do banco --- */
function renderDadosVisao() {
  const ok = estado.dadosOk === true;
  if (ok) desenharEventos($('#lista-eventos'), ultimosEventosBanco(5));
  const agora = Date.now() / 1000;
  let a = 0, n = 0;
  estado.eventos.forEach(e => { if (e.t > 0 && agora - e.t <= 5 * 3600) { if (acertos(e)) a++; else if (negados(e)) n++; } });
  definir('eventos-total', ok ? String(a + n) : '--');
  definir('eventos-sub', ok ? a + ' aprovados · ' + n + ' negados' : estado.dadosOk === false ? 'Não foi possível carregar' : 'Carregando…');
  desenharGrafico($('#grafico'), ok ? serieHoras(12) : null);
}

/* --- Digitais --- */
function celula(texto, classe, rotulo) {
  const td = el('td', classe, texto);
  if (rotulo) td.dataset.rotulo = rotulo;
  return td;
}
function botaoIcone(nomeIcone, texto, classe, acao, id) {
  const b = el('button', 'btn btn-sm ' + classe);
  b.type = 'button';
  b.dataset.pessoa = acao;
  b.dataset.id = String(id);
  b.appendChild(icone(nomeIcone));
  b.appendChild(document.createTextNode(texto));
  return b;
}
const RE_SEM_NOME = /^Sem nome \(ID \d+\)$/;
const semNome = u => RE_SEM_NOME.test(u.nome);
const TIPOS = { aluno: 'Aluno', professor: 'Professor' };
const rotuloTipo = t => TIPOS[t] || '—';
estado.filtroPessoas = 'todas';
estado.sel = new Set();
const FILTROS_PESSOAS = [
  ['todas', 'Todas', () => true],
  ['semnome', 'Sem nome', u => semNome(u)],
  ['nunca', 'Nunca usadas', (u, st) => !(st[u.id] && st[u.id].n > 0)],
  ['aluno', 'Alunos', u => u.tipo === 'aluno'],
  ['professor', 'Professores', u => u.tipo === 'professor']
];
function renderPessoas() {
  const tb = $('#tabela-pessoas tbody');
  const busca = ($('#busca-pessoas').value || '').trim().toLowerCase();
  const stats = acessosPorPessoa();
  const filtroAtual = FILTROS_PESSOAS.filter(f => f[0] === estado.filtroPessoas)[0] || FILTROS_PESSOAS[0];
  const lista = estado.usuarios.slice().sort((a, b) => a.nome.localeCompare(b.nome, 'pt-BR'))
    .filter(u => filtroAtual[2](u, stats))
    .filter(u => !busca || (u.nome + ' ' + u.matricula + ' ' + u.curso + ' ' + rotuloTipo(u.tipo)).toLowerCase().indexOf(busca) >= 0);
  // a seleção só guarda quem ainda existe
  const ids = new Set(estado.usuarios.map(u => u.id));
  estado.sel.forEach(i => { if (!ids.has(i)) estado.sel.delete(i); });
  const fl = $('#filtros-pessoas');
  fl.replaceChildren();
  FILTROS_PESSOAS.forEach(f => {
    const n = estado.usuarios.filter(u => f[2](u, stats)).length;
    const b = el('button', 'chip-filtro', f[1] + ' (' + n + ')');
    b.type = 'button';
    b.dataset.filtro = f[0];
    b.setAttribute('aria-pressed', String(f[0] === filtroAtual[0]));
    fl.appendChild(b);
  });
  tb.replaceChildren();
  lista.forEach(u => {
    const s = stats[u.id] || { n: 0, ultimo: 0 };
    const tr = el('tr');
    if (estado.sel.has(u.id)) tr.className = 'linha-sel';
    const tdSel = el('td', 'col-sel');
    const cb = el('input');
    cb.type = 'checkbox'; cb.dataset.sel = String(u.id); cb.checked = estado.sel.has(u.id);
    cb.setAttribute('aria-label', 'Selecionar ' + u.nome);
    tdSel.appendChild(cb);
    tr.appendChild(tdSel);
    const nome = celula(u.nome, 'col-nome' + (semNome(u) ? ' sem-nome' : ''), 'Nome');
    tr.appendChild(nome);
    const tdTipo = el('td', null);
    tdTipo.dataset.rotulo = 'Tipo';
    tdTipo.appendChild(u.tipo ? el('span', 'tag-tipo tipo-' + u.tipo, rotuloTipo(u.tipo)) : document.createTextNode('—'));
    tr.appendChild(tdTipo);
    tr.appendChild(celula(u.matricula || '—', '', 'Matrícula'));
    tr.appendChild(celula(u.curso || '—', '', 'Curso'));
    tr.appendChild(celula(u.dedo || '—', '', 'Dedo'));
    tr.appendChild(celula(String(u.id), 'num', 'ID'));
    tr.appendChild(celula(u.criadoEm > 0 ? dataHora(u.criadoEm) : '—', '', 'Cadastrada em'));
    tr.appendChild(celula(String(s.n), 'num', 'Acessos'));
    tr.appendChild(celula(s.ultimo > 0 ? dataHora(s.ultimo) : '—', '', 'Último acesso'));
    const ac = el('td', 'col-acoes');
    ac.appendChild(botaoIcone('editar', 'Editar', 'btn-outline-secondary', 'editar', u.id));
    ac.appendChild(botaoIcone('lixeira', 'Excluir', 'btn-outline-danger', 'excluir', u.id));
    tr.appendChild(ac);
    tb.appendChild(tr);
  });
  const v = $('#pessoas-vazio');
  v.hidden = lista.length > 0;
  v.textContent = estado.dadosOk === false ? 'Não foi possível carregar as pessoas.' :
    estado.dadosOk === null ? 'Carregando…' :
    estado.usuarios.length ? 'Nenhuma pessoa encontrada para este filtro ou busca.' : 'Nenhuma pessoa cadastrada ainda. Clique em “Novo cadastro”.';
  renderSelecao();
}
function renderResumoDigitais() {
  const x = estado.extras, c = estado.conectado === true;
  const pessoas = estado.dadosOk === true ? estado.usuarios.length : (c && numero(x.usuarios) ? x.usuarios : null);
  const cap = c && numero(x.capacidade) ? x.capacidade : null;
  const tpl = c && numero(x.templates) && x.templates >= 0 ? x.templates : null;
  definir('d-pessoas', pessoas === null ? '--' : String(pessoas));
  definir('d-pessoas-sub', pessoas === null ? 'Carregando…' : 'Com nome e dados');
  definir('d-memoria', tpl === null ? '--' : tpl + (cap ? ' de ' + cap : ''));
  definir('d-memoria-sub', tpl === null || !cap ? 'Carregando…' : (cap - tpl) + ' vagas livres no leitor');
  definir('capacidade', cap ? String(cap) : $('[data-b="capacidade"]').textContent);
  definir('templates', tpl === null ? '--' : String(tpl));
}
renderizadores.push(renderResumoDigitais);
$('#busca-pessoas').addEventListener('input', renderPessoas);
$('#filtros-pessoas').addEventListener('click', ev => {
  const b = ev.target.closest('[data-filtro]');
  if (!b) return;
  estado.filtroPessoas = b.dataset.filtro;
  renderPessoas();
});
// pessoas que a lista mostra agora (filtro + busca): é o que "selecionar todas" alcança
function idsVisiveis() { return $$('#tabela-pessoas tbody input[data-sel]').map(c => +c.dataset.sel); }
function renderSelecao() {
  const n = estado.sel.size;
  const visiveis = idsVisiveis();
  const marcadas = visiveis.filter(i => estado.sel.has(i)).length;
  const todas = $('#sel-todas');
  todas.checked = visiveis.length > 0 && marcadas === visiveis.length;
  todas.indeterminate = marcadas > 0 && marcadas < visiveis.length;
  definir('sel-texto', n === 0 ? 'Nenhuma selecionada' : n === 1 ? '1 selecionada' : n + ' selecionadas');
  $('#btn-excluir-sel').disabled = n === 0 || ocupadoManut() || estado.conectado !== true;
  $('#btn-excluir-todas').disabled = ocupadoManut() || estado.conectado !== true;
  $('#btn-sincronizar').disabled = ocupadoManut() || estado.conectado !== true || estado.modo === 'Cadastro';
  $('#barra-selecao').classList.toggle('ativa', n > 0);
}
$('#sel-todas').addEventListener('change', ev => {
  const c = ev.target;
  idsVisiveis().forEach(i => { if (c.checked) estado.sel.add(i); else estado.sel.delete(i); });
  renderPessoas();
});
$('#tabela-pessoas').addEventListener('change', ev => {
  const c = ev.target;
  if (c.dataset && c.dataset.sel) {
    const i = +c.dataset.sel;
    if (c.checked) estado.sel.add(i); else estado.sel.delete(i);
    const tr = c.closest('tr');
    if (tr) tr.classList.toggle('linha-sel', c.checked);
    renderSelecao();
  }
});
renderizadores.push(renderSelecao);

/* --- Período do Dashboard (filtro De / Até) --- */
estado.periodo = { de: '', ate: '' };       // 'AAAA-MM-DD' no horário do aparelho; vazio = sem limite
const periodoAtivo = () => !!(estado.periodo.de || estado.periodo.ate);
function diaParaEpoch(s, fimDoDia) {
  const p = s.split('-').map(Number);
  return new Date(p[0], p[1] - 1, p[2] + (fimDoDia ? 1 : 0)).getTime() / 1000;
}
function limitesPeriodo() {
  return {
    ini: estado.periodo.de ? diaParaEpoch(estado.periodo.de, false) : 0,
    fim: estado.periodo.ate ? diaParaEpoch(estado.periodo.ate, true) : Infinity
  };
}
// Sem período: tudo que o painel carregou (comportamento de antes). Com período: só o intervalo.
function eventosPeriodo() {
  if (!periodoAtivo()) return estado.eventos;
  const l = limitesPeriodo();
  return estado.eventos.filter(e => e.t > 0 && e.t >= l.ini && e.t < l.fim);
}
const diaCurto = s => s.slice(8, 10) + '/' + s.slice(5, 7);
const diaLongo = s => s.slice(8, 10) + '/' + s.slice(5, 7) + '/' + s.slice(0, 4);
const MAX_DIAS_GRAFICO = 92;
// Um ponto por dia entre "De" e "Até" (sem "De": desde o 1º evento; sem "Até": até hoje).
function serieDiasPeriodo(evs) {
  const hoje = new Date();
  let fim = estado.periodo.ate ? diaParaEpoch(estado.periodo.ate, false) : new Date(hoje.getFullYear(), hoje.getMonth(), hoje.getDate()).getTime() / 1000;
  let ini = estado.periodo.de ? diaParaEpoch(estado.periodo.de, false) : null;
  if (ini === null) {
    const primeiro = evs.filter(e => e.t > 0).reduce((m, e) => Math.min(m, e.t), Infinity);
    ini = primeiro === Infinity ? fim : diaParaEpoch(chaveDia(new Date(primeiro * 1000)), false);
  }
  if (ini > fim) ini = fim;
  const d0 = new Date(ini * 1000), d1 = new Date(fim * 1000);
  let n = Math.round((new Date(d1.getFullYear(), d1.getMonth(), d1.getDate()) - new Date(d0.getFullYear(), d0.getMonth(), d0.getDate())) / 86400000) + 1;
  const cortado = n > MAX_DIAS_GRAFICO;
  if (cortado) { d0.setDate(d0.getDate() + n - MAX_DIAS_GRAFICO); n = MAX_DIAS_GRAFICO; }
  const mapa = {}, pts = [];
  for (let i = 0; i < n; i++) {
    const d = new Date(d0.getFullYear(), d0.getMonth(), d0.getDate() + i);
    const pt = { rotulo: p2(d.getDate()) + '/' + p2(d.getMonth() + 1), aprov: 0, neg: 0 };
    mapa[chaveDia(d)] = pt; pts.push(pt);
  }
  evs.forEach(e => {
    const pt = e.t > 0 ? mapa[chaveDia(new Date(e.t * 1000))] : null;
    if (!pt) return;
    if (acertos(e)) pt.aprov++; else if (negados(e)) pt.neg++;
  });
  return { pts: pts, cortado: cortado, de: chaveDia(new Date(d0)), ate: chaveDia(new Date(d1)) };
}
// Soma de todos os dias do período, por hora do dia (0 a 23).
function serieHoraDoDia(evs) {
  const pts = [];
  for (let h = 0; h < 24; h++) pts.push({ rotulo: p2(h) + 'h', aprov: 0, neg: 0 });
  evs.forEach(e => {
    if (!(e.t > 0)) return;
    const pt = pts[new Date(e.t * 1000).getHours()];
    if (acertos(e)) pt.aprov++; else if (negados(e)) pt.neg++;
  });
  return pts;
}
function atalhoPeriodo(a) {
  const h = new Date();
  const dia = n => chaveDia(new Date(h.getFullYear(), h.getMonth(), h.getDate() - n));
  const hoje = dia(0);
  if (a === 'hoje') return { de: hoje, ate: hoje };
  if (a === 'semana') return { de: dia((h.getDay() + 6) % 7), ate: hoje };      // segunda-feira até hoje
  if (a === '7') return { de: dia(6), ate: hoje };
  if (a === '30') return { de: dia(29), ate: hoje };
  return { de: '', ate: '' };
}
function renderPeriodo() {
  const de = $('#dash-de'), ate = $('#dash-ate');
  const hoje = chaveDia(new Date());
  de.max = hoje; ate.max = hoje;
  if (de.value !== estado.periodo.de) de.value = estado.periodo.de;
  if (ate.value !== estado.periodo.ate) ate.value = estado.periodo.ate;
  $$('#periodo-atalhos [data-atalho]').forEach(b => {
    const a = atalhoPeriodo(b.dataset.atalho);
    b.setAttribute('aria-pressed', String(a.de === estado.periodo.de && a.ate === estado.periodo.ate));
  });
  $('#dash-limpar').disabled = !periodoAtivo();
  $('#dash-csv').disabled = estado.dadosOk !== true;
}
function mudarPeriodo(de, ate) {
  // "De" nunca fica depois de "Até": o campo que o usuário não mexeu acompanha.
  if (de && ate && de > ate) { if (this === 'de') ate = de; else de = ate; }
  estado.periodo = { de: de, ate: ate };
  renderDashboard();
}
$('#dash-de').addEventListener('change', ev => mudarPeriodo.call('de', ev.target.value, estado.periodo.ate));
$('#dash-ate').addEventListener('change', ev => mudarPeriodo.call('ate', estado.periodo.de, ev.target.value));
$('#dash-limpar').addEventListener('click', () => mudarPeriodo('', ''));
$('#periodo-atalhos').addEventListener('click', ev => {
  const b = ev.target.closest('[data-atalho]');
  if (!b) return;
  const a = atalhoPeriodo(b.dataset.atalho);
  mudarPeriodo(a.de, a.ate);
});
$('#dash-csv').addEventListener('click', () => {
  if (estado.dadosOk !== true) return;
  const campo = t => '"' + String(t).replace(/"/g, '""') + '"';
  const linhas = [['epoch', 'data_hora', 'tipo', 'id', 'nome', 'confianca', 'detalhe'].join(';')];
  eventosPeriodo().forEach(e => {
    linhas.push([e.t, e.t > 0 ? new Date(e.t * 1000).toLocaleString('pt-BR') : '', e.tipo, e.id, campo(nomeAtual(e)), e.c || 0, campo(e.d || '')].join(';'));
  });
  const blob = new Blob(['﻿' + linhas.join('\r\n') + '\r\n'], { type: 'text/csv;charset=utf-8' });
  const a = el('a');
  a.href = URL.createObjectURL(blob);
  a.download = 'acessos-' + (estado.periodo.de || 'inicio') + '_a_' + (estado.periodo.ate || chaveDia(new Date())) + '.csv';
  document.body.appendChild(a);
  a.click();
  a.remove();
  setTimeout(() => URL.revokeObjectURL(a.href), 2000);
});

/* --- Dashboard --- */
function listaBarras(ul, itens, vazio) {
  ul.replaceChildren();
  if (!itens.length) { ul.appendChild(el('li', 'vazio', vazio)); return; }
  const maior = Math.max.apply(null, itens.map(i => i.n));
  itens.forEach(i => {
    const li = el('li', 'barra');
    li.appendChild(el('span', 'barra-nome', i.nome));
    const trilho = el('span', 'barra-trilho');
    const cheio = el('span', 'barra-cheio');
    cheio.style.width = Math.max(4, Math.round(i.n / maior * 100)) + '%';
    trilho.appendChild(cheio);
    li.appendChild(trilho);
    li.appendChild(el('span', 'barra-valor', String(i.n)));
    ul.appendChild(li);
  });
}
function renderDashboard() {
  renderPeriodo();
  const ok = estado.dadosOk === true;
  const filtrado = periodoAtivo();
  const evs = eventosPeriodo();
  const hoje = filtrado ? { a: evs.filter(acertos).length, n: evs.filter(negados).length } : contagemHoje();
  const total = evs.filter(acertos).length;
  const neg = evs.filter(negados).length;
  const taxa = total + neg ? Math.round(total / (total + neg) * 100) : null;
  const msg = estado.dadosOk === false ? 'Não foi possível carregar' : 'Carregando…';
  const vazio = filtrado ? 'Nenhum acesso neste período.' : 'Nenhum acesso registrado ainda.';

  // resumo do período e avisos
  let resumo = 'Mostrando todo o histórico carregado (' + estado.eventos.length + ' eventos).';
  if (filtrado) {
    const l = limitesPeriodo();
    const de = estado.periodo.de ? diaLongo(estado.periodo.de) : 'o início';
    const ate = estado.periodo.ate ? diaLongo(estado.periodo.ate) : 'hoje';
    resumo = 'Período: ' + de + ' a ' + ate + ' · ' + evs.length + (evs.length === 1 ? ' evento' : ' eventos') + ' (' + total + ' aprovados, ' + neg + ' negados).';
    const maisAntigo = estado.eventos.length ? estado.eventos[0].t : 0;
    if (estado.eventos.length >= 1000 && maisAntigo > 0 && l.ini < maisAntigo) {
      resumo += ' Atenção: o painel carrega só os últimos 1000 eventos (desde ' + dataHora(maisAntigo) + '); para datas mais antigas, baixe o .csv completo.';
    }
  }
  if (!ok) resumo = msg;

  definir('k-hoje-rot', filtrado ? 'Acessos no período' : 'Acessos hoje');
  definir('k-negados-rot', filtrado ? 'Negados no período' : 'Negados hoje');
  definir('k-pessoas', ok ? String(estado.usuarios.length) : '--');
  definir('k-pessoas-sub', ok ? 'No banco do leitor' : msg);
  definir('k-hoje', ok ? String(hoje.a) : '--');
  definir('k-hoje-sub', ok ? 'Digitais reconhecidas' : msg);
  definir('k-negados', ok ? String(hoje.n) : '--');
  definir('k-negados-sub', ok ? 'Digitais não cadastradas' : msg);
  definir('k-taxa', ok && taxa !== null ? taxa + '%' : '--');
  definir('k-taxa-sub', ok ? (taxa === null ? (filtrado ? 'Sem acessos no período' : 'Sem acessos ainda') : total + ' aprovados · ' + neg + ' negados') : msg);

  let tituloDias = 'Acessos por dia (7 dias)', serieD = ok ? serieDias(7) : null, cortado = false;
  if (filtrado && ok) {
    const sd = serieDiasPeriodo(evs);
    serieD = sd.pts; cortado = sd.cortado;
    tituloDias = 'Acessos por dia (' + diaCurto(sd.de) + ' a ' + diaCurto(sd.ate) + ')' + (cortado ? ' · últimos ' + MAX_DIAS_GRAFICO + ' dias' : '');
  }
  definir('t-horas', filtrado ? 'Acessos por hora do dia (soma do período)' : 'Acessos por hora (24 h)');
  definir('t-dias', tituloDias);
  desenharGrafico($('#grafico-horas'), ok ? (filtrado ? serieHoraDoDia(evs) : serieHoras(24)) : null);
  desenharGrafico($('#grafico-dias'), serieD);

  const porPessoa = {}, porCurso = {};
  evs.filter(acertos).forEach(e => {
    const u = usuarioPorId(e.id);
    const nome = nomeAtual(e);
    porPessoa[e.id] = porPessoa[e.id] || { nome: nome, n: 0 };
    porPessoa[e.id].n++;
    const curso = u && u.curso ? u.curso : 'Sem curso';
    porCurso[curso] = porCurso[curso] || { nome: curso, n: 0 };
    porCurso[curso].n++;
  });
  const topo = o => Object.keys(o).map(k => o[k]).sort((a, b) => b.n - a.n).slice(0, 6);
  listaBarras($('#rank-pessoas'), topo(porPessoa), ok ? vazio : msg);
  listaBarras($('#rank-cursos'), topo(porCurso), ok ? vazio : msg);
  if (ok) desenharEventos($('#lista-eventos-dash'), ultimosEventosBanco(8, evs));
  definir('dash-resumo', resumo);
}

function renderDados() {
  renderDadosVisao();
  renderPessoas();
  renderResumoDigitais();
  renderDashboard();
  if (!$('[data-tela=presenca]').hidden) renderPresenca();
  ajustarNumeros();
}

/* --- Formulário de pessoa (cadastro e edição) --- */
const DEDOS = ['Polegar direito', 'Indicador direito', 'Médio direito', 'Anelar direito', 'Mínimo direito',
  'Polegar esquerdo', 'Indicador esquerdo', 'Médio esquerdo', 'Anelar esquerdo', 'Mínimo esquerdo'];
function campoTexto(rotulo, valor, max, opcoes) {
  const l = el('label', 'campo');
  l.appendChild(el('span', 'campo-rot', rotulo));
  const i = el('input');
  i.type = 'text'; i.maxLength = max; i.value = valor || ''; i.autocomplete = 'off';
  if (opcoes) Object.keys(opcoes).forEach(k => i.setAttribute(k, opcoes[k]));
  l.appendChild(i);
  return [l, i];
}
// Resolve com { dados } (confirmou), { semDados: true } (botão "sem dados") ou { cancelado: true }.
function formularioPessoa(op) {
  if (!window.Swal) return Promise.resolve({ semDados: true });
  const d = op.dados || {};
  const form = el('form', 'form-pessoa');
  form.addEventListener('submit', ev => ev.preventDefault());
  const [lNome, iNome] = campoTexto('Nome *', d.nome, 60, { placeholder: 'Ex.: Maria Silva', required: '' });
  const [lMat, iMat] = campoTexto('Matrícula', d.matricula, 30, { inputmode: 'numeric', placeholder: 'Ex.: 2026001' });
  const [lCurso, iCurso] = campoTexto('Curso', d.curso, 40, { list: 'lista-cursos', placeholder: 'Ex.: Engenharia' });
  const dl = el('datalist');
  dl.id = 'lista-cursos';
  Array.from(new Set(estado.usuarios.map(u => u.curso).filter(Boolean))).sort().forEach(c => {
    const o = el('option'); o.value = c; dl.appendChild(o);
  });
  const lDedo = el('label', 'campo');
  lDedo.appendChild(el('span', 'campo-rot', 'Dedo que será usado'));
  const sel = el('select');
  [''].concat(DEDOS).forEach(t => { const o = el('option', null, t || 'Não informar'); o.value = t; sel.appendChild(o); });
  sel.value = DEDOS.indexOf(d.dedo) >= 0 ? d.dedo : '';
  lDedo.appendChild(sel);
  const lTipo = el('label', 'campo');
  lTipo.appendChild(el('span', 'campo-rot', 'Tipo *'));
  const selTipo = el('select');
  [['aluno', 'Aluno'], ['professor', 'Professor']].concat(op.dados && op.dados.id && !d.tipo ? [['', 'Não informado']] : [])
    .forEach(t => { const o = el('option', null, t[1]); o.value = t[0]; selTipo.appendChild(o); });
  selTipo.value = d.tipo === 'professor' ? 'professor' : (d.tipo === 'aluno' || !op.dados || !op.dados.id ? 'aluno' : '');
  lTipo.appendChild(selTipo);
  [lNome, lTipo, lMat, lCurso, lDedo, dl].forEach(n => form.appendChild(n));
  return Swal.fire({
    title: op.titulo,
    text: op.texto || undefined,
    html: form,
    focusConfirm: false,
    showCancelButton: true,
    showDenyButton: !!op.negar,
    confirmButtonText: op.confirmar,
    denyButtonText: op.negar || undefined,
    cancelButtonText: 'Voltar',
    customClass: { popup: 'bc-modal' },
    didOpen: () => iNome.focus(),
    preConfirm: () => {
      if (!iNome.value.trim()) { Swal.showValidationMessage('Informe o nome da pessoa.'); return false; }
      return { nome: iNome.value.trim(), tipo: selTipo.value, matricula: iMat.value.trim(), curso: iCurso.value.trim(), dedo: sel.value };
    }
  }).then(r => r.isConfirmed ? { dados: r.value } : r.isDenied ? { semDados: true } : { cancelado: true });
}
function corpoPessoa(dados, id) {
  const p = new URLSearchParams();
  if (id) p.set('id', String(id));
  ['nome', 'tipo', 'matricula', 'curso', 'dedo'].forEach(k => p.set(k, dados[k] || ''));
  return p.toString();
}
function confirmar(titulo, texto, botao) {
  if (!window.Swal) return Promise.resolve(window.confirm(titulo + '\n' + texto));
  return Swal.fire({
    title: titulo, text: texto, icon: 'warning', showCancelButton: true,
    confirmButtonText: botao, cancelButtonText: 'Voltar', focusCancel: true, customClass: { popup: 'bc-modal' }
  }).then(r => r.isConfirmed);
}

document.addEventListener('click', async ev => {
  const b = ev.target.closest('[data-pessoa]');
  if (!b || b.disabled) return;
  const id = +b.dataset.id;
  const u = usuarioPorId(id);
  if (!u) return;
  if (b.dataset.pessoa === 'editar') {
    if (!await garantirAdmin('Para editar uma pessoa, entre como administrador.')) return;
    const f = await formularioPessoa({ titulo: 'Editar pessoa', texto: 'ID da digital: ' + u.id, dados: u, confirmar: 'Salvar' });
    if (!f.dados) return;
    try {
      const r = await comandoAdmin('/api/usuario', corpoPessoa(f.dados, id));
      if (r.cancelado) return;
      if (r.ok) notificar('success', 'Dados atualizados', f.dados.nome, 'edit:' + id + ':' + Date.now());
      else notificar('error', 'Não foi possível salvar', r.dados.mensagem || 'Erro ' + r.http, 'edit:erro');
    } catch (e) { notificar('error', 'Não foi possível salvar', 'Falha de comunicação: ' + motivoRede(e) + '.', 'edit:rede'); }
    atualizarStatus(true).then(atualizarDados);
  } else if (b.dataset.pessoa === 'excluir') {
    if (!await confirmar('Excluir ' + u.nome + '?', 'A digital (ID ' + u.id + ') será apagada do leitor e a pessoa sairá da lista. O histórico de acessos é mantido.', 'Excluir')) return;
    try {
      const r = await comandoAdmin('/api/usuario/excluir', 'id=' + id, 'Para excluir, entre como administrador.');
      if (r.cancelado) return;
      if (r.ok) notificar('success', 'Digital excluída', u.nome, 'del:' + id + ':' + Date.now());
      else notificar(r.http === 409 ? 'warning' : 'error', 'Não foi possível excluir', r.dados.mensagem || 'Erro ' + r.http, 'del:erro');
    } catch (e) { notificar('error', 'Não foi possível excluir', 'Falha de comunicação: ' + motivoRede(e) + '.', 'del:rede'); }
    atualizarStatus(true).then(atualizarDados);
  }
});

$('#btn-limpar-eventos').addEventListener('click', async () => {
  if (!await confirmar('Apagar o histórico de acessos?', 'Os gráficos e a presença voltam a zero. As pessoas e as digitais continuam cadastradas. Baixe o .csv antes se quiser guardar os dados.', 'Apagar histórico')) return;
  try {
    const r = await comandoAdmin('/api/eventos/limpar', '', 'Para apagar o histórico, entre como administrador.');
    if (r.cancelado) return;
    if (r.ok) notificar('success', 'Histórico apagado', '', 'limpar:' + Date.now());
    else notificar('error', 'Não foi possível apagar', r.dados.mensagem || 'Erro ' + r.http, 'limpar:erro');
  } catch (e) { notificar('error', 'Não foi possível apagar', 'Falha de comunicação: ' + motivoRede(e) + '.', 'limpar:rede'); }
  atualizarStatus(true).then(atualizarDados);
});

/* --- Manutenção do leitor: sincronizar e excluir em lote --- */
// O ESP32 faz isso aos poucos, sem travar a leitura; o painel só acompanha o andamento em /api/status.
const ocupadoManut = () => estado.conectado === true && numero(estado.extras.manut) && estado.extras.manut > 0;
const manutLocal = { pedida: false, anterior: 0, tipo: 0 };
function renderManut() {
  const x = estado.extras;
  const m = estado.conectado === true && numero(x.manut) ? x.manut : 0;
  const card = $('#manut-card');
  card.hidden = m === 0;
  if (m) {
    const feito = numero(x.manutFeito) ? x.manutFeito : 0;
    const total = numero(x.manutTotal) ? x.manutTotal : 0;
    definir('manut-titulo', m === 1 ? 'Sincronizando com o leitor…' : 'Excluindo digitais…');
    definir('manut-sub', total > 0 ? feito + ' de ' + total + (m === 1 ? ' posições conferidas' : ' digitais') : 'Preparando…');
    $('#manut-barra').style.width = (total > 0 ? Math.min(100, Math.round(feito / total * 100)) : 4) + '%';
    manutLocal.tipo = m;
  }
  // terminou: avisa uma única vez
  if (manutLocal.anterior > 0 && m === 0 && estado.conectado === true) {
    const ok = x.manutResultado !== 'erro';
    const novas = numero(x.manutNovas) ? x.manutNovas : 0;
    if (!ok) notificar('error', manutLocal.tipo === 1 ? 'A sincronização falhou' : 'A exclusão não terminou', 'O leitor parou de responder. Confira o cabo e tente de novo.', 'manut:erro:' + Date.now());
    else if (manutLocal.tipo === 1) {
      if (novas > 0) notificar('success', 'Leitor sincronizado', novas + (novas === 1 ? ' digital sem cadastro foi adicionada' : ' digitais sem cadastro foram adicionadas') + ' à lista como “Sem nome”.', 'manut:ok:' + Date.now());
      else if (manutLocal.pedida) notificar('success', 'Leitor sincronizado', 'Não havia digitais sem cadastro.', 'manut:ok:' + Date.now());
    } else notificar('success', 'Digitais excluídas', '', 'manut:ok:' + Date.now());
    manutLocal.pedida = false;
    atualizarDados();
  }
  manutLocal.anterior = m;
}
renderizadores.push(renderManut);

function falhaManut(titulo, r, chave) {
  if (r.cancelado) return;
  notificar(r.http === 409 ? 'warning' : 'error', titulo, r.dados.mensagem || 'Erro ' + r.http, chave);
}
$('#btn-sincronizar').addEventListener('click', async () => {
  try {
    const r = await comandoAdmin('/api/sincronizar', '', 'Para sincronizar, entre como administrador.');
    if (r.ok) { manutLocal.pedida = true; notificar('info', 'Sincronização iniciada', 'A leitura de digitais continua funcionando.', 'sinc:' + Date.now()); }
    else falhaManut('Não foi possível sincronizar', r, 'sinc:erro');
  } catch (e) { notificar('error', 'Não foi possível sincronizar', 'Falha de comunicação: ' + motivoRede(e) + '.', 'sinc:rede'); }
  atualizarStatus(true);
});
$('#btn-excluir-sel').addEventListener('click', async () => {
  const ids = Array.from(estado.sel);
  if (!ids.length) return;
  const nomes = ids.slice(0, 3).map(i => { const u = usuarioPorId(i); return u ? u.nome : 'ID ' + i; }).join(', ');
  const resumo = ids.length <= 3 ? nomes : nomes + ' e mais ' + (ids.length - 3);
  if (!await confirmar('Excluir ' + ids.length + (ids.length === 1 ? ' pessoa?' : ' pessoas?'),
    resumo + '. As digitais serão apagadas do leitor e as pessoas saem da lista. O histórico de acessos é mantido.', 'Excluir selecionadas')) return;
  try {
    const r = await comandoAdmin('/api/usuarios/excluir', 'ids=' + ids.join(','), 'Para excluir, entre como administrador.');
    if (r.ok) { estado.sel.clear(); notificar('info', 'Exclusão iniciada', ids.length + ' digitais na fila.', 'lote:' + Date.now()); }
    else falhaManut('Não foi possível excluir', r, 'lote:erro');
  } catch (e) { notificar('error', 'Não foi possível excluir', 'Falha de comunicação: ' + motivoRede(e) + '.', 'lote:rede'); }
  atualizarStatus(true).then(atualizarDados);
});
// Apagar tudo: duas confirmações (aviso + digitar APAGAR) e a senha de administrador.
$('#btn-excluir-todas').addEventListener('click', async () => {
  const tpl = numero(estado.extras.templates) && estado.extras.templates >= 0 ? estado.extras.templates : null;
  const n = tpl === null ? 'todas as digitais' : tpl + (tpl === 1 ? ' digital' : ' digitais');
  if (!await confirmar('Apagar ' + n + ' do leitor?', 'Isto limpa a memória do sensor e remove todas as pessoas da lista. Não dá para desfazer. O histórico de acessos é mantido.', 'Continuar')) return;
  if (!await garantirAdmin('Para apagar tudo, entre como administrador.')) return;
  if (!window.Swal) { if (window.prompt('Digite APAGAR para confirmar') !== 'APAGAR') return; }
  else {
    const c = await Swal.fire({
      title: 'Confirmação final',
      text: 'Digite APAGAR (em maiúsculas) para apagar todas as digitais.',
      input: 'text', inputAttributes: { autocomplete: 'off', autocapitalize: 'characters', 'aria-label': 'Digite APAGAR' },
      icon: 'error', showCancelButton: true, confirmButtonText: 'Apagar tudo', cancelButtonText: 'Voltar',
      focusCancel: false, customClass: { popup: 'bc-modal' },
      preConfirm: v => { if (v !== 'APAGAR') { Swal.showValidationMessage('Digite exatamente APAGAR.'); return false; } return true; }
    });
    if (!c.isConfirmed) return;
  }
  try {
    const r = await comandoAdmin('/api/usuarios/excluir-todos', 'confirmar=APAGAR', 'Para apagar tudo, entre como administrador.');
    if (r.ok) { estado.sel.clear(); notificar('success', 'Digitais apagadas', 'A memória do leitor foi limpa.', 'todas:' + Date.now()); }
    else falhaManut('Não foi possível apagar', r, 'todas:erro');
  } catch (e) { notificar('error', 'Não foi possível apagar', 'Falha de comunicação: ' + motivoRede(e) + '.', 'todas:rede'); }
  atualizarStatus(true).then(atualizarDados);
});

/* --- LED (Configurações) --- */
estado.led = null;
let ledCarregando = false;
async function carregarLed() {
  if (ledCarregando || estado.conectado !== true) return;
  ledCarregando = true;
  try {
    const r = await pedir('/api/led');
    if (!r.ok) throw new Error('Falha no LED');
    estado.led = await r.json();
    desenharLed();
  } catch (e) {
    $('#led-vazio').textContent = 'Não foi possível carregar a configuração dos LEDs.';
  } finally { ledCarregando = false; }
}
function desenharLed() {
  const caixa = $('#led-lista');
  caixa.replaceChildren();
  (estado.led || []).forEach(l => {
    const linha = el('div', 'led-linha');
    linha.dataset.chave = l.chave;
    linha.appendChild(el('span', 'led-nome', l.descricao));
    const cor = el('input'); cor.type = 'color'; cor.value = String(l.cor).toLowerCase(); cor.name = 'cor';
    cor.setAttribute('aria-label', 'Cor: ' + l.descricao);
    const ef = el('select'); ef.name = 'efeito';
    ef.setAttribute('aria-label', 'Efeito: ' + l.descricao);
    [['fixo', 'Fixo'], ['pisca', 'Piscando']].forEach(o => { const op = el('option', null, o[1]); op.value = o[0]; ef.appendChild(op); });
    ef.value = l.efeito;
    const iv = el('input'); iv.type = 'number'; iv.name = 'intervalo'; iv.min = '50'; iv.max = '5000'; iv.step = '50';
    iv.value = String(l.intervaloMs); iv.title = 'Intervalo do pisca (ms)';
    iv.setAttribute('aria-label', 'Intervalo do pisca em ms: ' + l.descricao);
    const ajustaIv = () => { iv.hidden = ef.value !== 'pisca'; };
    ef.addEventListener('change', ajustaIv); ajustaIv();
    const t = el('button', 'btn btn-sm btn-outline-secondary', 'Testar'); t.type = 'button'; t.dataset.ledTestar = l.chave;
    [cor, ef, iv, t].forEach(n => linha.appendChild(n));
    caixa.appendChild(linha);
  });
}
function valoresLed(linha) {
  return { cor: $('[name=cor]', linha).value, efeito: $('[name=efeito]', linha).value, intervalo: $('[name=intervalo]', linha).value || '500' };
}
$('#led-lista').addEventListener('click', async ev => {
  const b = ev.target.closest('[data-led-testar]');
  if (!b) return;
  const v = valoresLed(b.closest('.led-linha'));
  try {
    const r = await comando('/api/led/testar', new URLSearchParams(v).toString());
    if (!r.ok) notificar('error', 'Não foi possível testar o LED', r.dados.mensagem || 'Erro ' + r.http, 'led:teste');
  } catch (e) { notificar('error', 'Não foi possível testar o LED', 'Falha de comunicação: ' + motivoRede(e) + '.', 'led:rede'); }
});
$('#btn-led-salvar').addEventListener('click', async () => {
  const p = new URLSearchParams();
  $$('#led-lista .led-linha').forEach(l => {
    const v = valoresLed(l), k = l.dataset.chave;
    p.set('cor_' + k, v.cor); p.set('efeito_' + k, v.efeito); p.set('int_' + k, v.intervalo);
  });
  try {
    const r = await comandoAdmin('/api/led', p.toString(), 'Para salvar as cores, entre como administrador.');
    if (r.cancelado) return;
    if (r.ok) notificar('success', 'Cores do LED salvas', 'Valem já e continuam depois de reiniciar.', 'led:salvo:' + Date.now());
    else notificar('error', 'Não foi possível salvar', r.dados.mensagem || 'Erro ' + r.http, 'led:erro');
  } catch (e) { notificar('error', 'Não foi possível salvar', 'Falha de comunicação: ' + motivoRede(e) + '.', 'led:rede'); }
});
$('#btn-led-padrao').addEventListener('click', async () => {
  if (!await confirmar('Restaurar as cores padrão?', 'As cores e efeitos salvos serão descartados.', 'Restaurar')) return;
  try {
    const r = await comandoAdmin('/api/led/padrao', '', 'Para restaurar as cores, entre como administrador.');
    if (r.cancelado) return;
    if (r.ok) { notificar('success', 'LEDs restaurados', '', 'led:padrao:' + Date.now()); estado.led = null; carregarLed(); }
    else notificar('error', 'Não foi possível restaurar', r.dados.mensagem || 'Erro ' + r.http, 'led:padrao:erro');
  } catch (e) { notificar('error', 'Não foi possível restaurar', 'Falha de comunicação: ' + motivoRede(e) + '.', 'led:rede'); }
});

/* --- Presença --- */
const presenteHoje = u => u.presente === true && u.ultimaMarca > 0 && chaveDia(new Date(u.ultimaMarca * 1000)) === chaveDia(new Date());
function inicioPeriodo(dias) {
  if (!dias) return 0;
  const h = new Date();
  return new Date(h.getFullYear(), h.getMonth(), h.getDate() - (dias - 1)).getTime() / 1000;
}
function formatarHoras(seg) {
  if (!(seg >= 60)) return '—';
  const m = Math.round(seg / 60);
  return Math.floor(m / 60) + 'h' + p2(m % 60);
}
// Uma linha por pessoa: dias com leitura, entradas e horas (soma dos pares entrada → saída).
function relatorioPresenca() {
  const dias = +$('#p-periodo').value;
  const tipo = $('#p-tipo').value;
  const sit = $('#p-situacao').value;
  const ini = inicioPeriodo(dias);
  const agora = Date.now() / 1000;
  const hoje = chaveDia(new Date());
  const porId = {};
  estado.eventos.forEach(e => {
    if (!acertos(e) || !(e.t > 0) || e.t < ini) return;
    (porId[e.id] || (porId[e.id] = [])).push(e);
  });
  const linhas = [];
  estado.usuarios.forEach(u => {
    if (tipo && u.tipo !== tipo) return;
    const ev = (porId[u.id] || []).slice().sort((a, b) => a.t - b.t);
    const diasSet = new Set();
    let entradas = 0, seg = 0, aberta = null, hojeTem = false;
    ev.forEach(e => {
      const dia = chaveDia(new Date(e.t * 1000));
      diasSet.add(dia);
      if (dia === hoje) hojeTem = true;
      // um par entrada → saída só vale dentro do mesmo dia; entrada esquecida de um dia não vira 24 h
      if (aberta !== null && chaveDia(new Date(aberta * 1000)) !== dia) aberta = null;
      if (e.d === 'saida') {
        if (aberta !== null) { seg += e.t - aberta; aberta = null; }
      } else {
        entradas++;
        if (aberta === null) aberta = e.t;
      }
    });
    const dentro = presenteHoje(u);
    if (dentro && aberta !== null && chaveDia(new Date(aberta * 1000)) === hoje) seg += Math.max(0, agora - aberta);
    const situacao = dentro ? 'presente' : (hojeTem || (u.ultimaMarca > 0 && chaveDia(new Date(u.ultimaMarca * 1000)) === hoje) ? 'saiu' : 'ausente');
    if (sit && situacao !== sit) return;
    linhas.push({ u: u, dias: diasSet.size, entradas: entradas, seg: seg, situacao: situacao });
  });
  const ordem = { presente: 0, saiu: 1, ausente: 2 };
  linhas.sort((a, b) => ordem[a.situacao] - ordem[b.situacao] || a.u.nome.localeCompare(b.u.nome, 'pt-BR'));
  return linhas;
}
const ROTULO_SIT = { presente: 'Presente', saiu: 'Já saiu', ausente: 'Não veio' };
function renderPresenca() {
  const ok = estado.dadosOk === true;
  const msg = estado.dadosOk === false ? 'Não foi possível carregar' : 'Carregando…';
  const us = estado.usuarios;
  const dentro = us.filter(presenteHoje);
  const hoje = chaveDia(new Date());
  const entradasHoje = estado.eventos.filter(e => acertos(e) && e.d !== 'saida' && e.t > 0 && chaveDia(new Date(e.t * 1000)) === hoje);
  const pessoasHoje = new Set(entradasHoje.map(e => e.id)).size;
  const alunos = us.filter(u => u.tipo === 'aluno'), profs = us.filter(u => u.tipo === 'professor');
  const alunosDentro = dentro.filter(u => u.tipo === 'aluno').length, profsDentro = dentro.filter(u => u.tipo === 'professor').length;
  definir('p-agora', ok ? String(dentro.length) : '--');
  definir('p-agora-sub', ok ? 'de ' + us.length + ' cadastradas' : msg);
  definir('p-entradas', ok ? String(entradasHoje.length) : '--');
  definir('p-entradas-sub', ok ? pessoasHoje + (pessoasHoje === 1 ? ' pessoa diferente' : ' pessoas diferentes') : msg);
  definir('p-alunos', ok ? String(alunosDentro) : '--');
  definir('p-alunos-sub', ok ? 'de ' + alunos.length + (alunos.length === 1 ? ' aluno' : ' alunos') : msg);
  definir('p-prof', ok ? String(profsDentro) : '--');
  definir('p-prof-sub', ok ? 'de ' + profs.length + (profs.length === 1 ? ' professor' : ' professores') : msg);

  const ul = $('#lista-presentes');
  const lista = dentro.slice().sort((a, b) => b.ultimaMarca - a.ultimaMarca).slice(0, 60)
    .map(u => ['ev-ok', 'usuario', u.nome, [rotuloTipo(u.tipo) !== '—' ? rotuloTipo(u.tipo) : null, u.curso || null].filter(Boolean).join(' · ') || 'Sem dados', horaCurta(u.ultimaMarca)]);
  if (!ok) { ul.replaceChildren(el('li', 'vazio', msg)); }
  else if (!lista.length) { ul.replaceChildren(el('li', 'vazio', 'Ninguém marcou entrada hoje.')); }
  else desenharEventos(ul, lista);

  const tb = $('#tabela-presenca tbody');
  tb.replaceChildren();
  const linhas = ok ? relatorioPresenca() : [];
  linhas.forEach(l => {
    const tr = el('tr');
    tr.appendChild(celula(l.u.nome, 'col-nome', 'Nome'));
    const tdT = el('td'); tdT.dataset.rotulo = 'Tipo';
    tdT.appendChild(l.u.tipo ? el('span', 'tag-tipo tipo-' + l.u.tipo, rotuloTipo(l.u.tipo)) : document.createTextNode('—'));
    tr.appendChild(tdT);
    tr.appendChild(celula(l.u.curso || '—', '', 'Curso'));
    tr.appendChild(celula(String(l.dias), 'num', 'Dias'));
    tr.appendChild(celula(String(l.entradas), 'num', 'Entradas'));
    tr.appendChild(celula(formatarHoras(l.seg), 'num', 'Horas'));
    tr.appendChild(celula(l.u.ultimaMarca > 0 ? dataHora(l.u.ultimaMarca) : '—', '', 'Última marcação'));
    const tdS = el('td'); tdS.dataset.rotulo = 'Hoje';
    tdS.appendChild(el('span', 'tag-sit sit-' + l.situacao, ROTULO_SIT[l.situacao]));
    tr.appendChild(tdS);
    tb.appendChild(tr);
  });
  const v = $('#presenca-vazio');
  v.hidden = linhas.length > 0;
  v.textContent = !ok ? msg : us.length ? 'Nenhuma pessoa para estes filtros.' : 'Nenhuma pessoa cadastrada ainda.';
}
renderizadores.push(() => { if (!$('[data-tela=presenca]').hidden) renderPresenca(); });
['#p-periodo', '#p-tipo', '#p-situacao'].forEach(i => $(i).addEventListener('change', renderPresenca));
$('#btn-presenca-csv').addEventListener('click', () => {
  if (estado.dadosOk !== true) return;
  const campo = t => '"' + String(t).replace(/"/g, '""') + '"';
  const linhas = [['Nome', 'Tipo', 'Matricula', 'Curso', 'Dias', 'Entradas', 'Horas', 'Ultima marcacao', 'Situacao hoje'].map(campo).join(';')];
  relatorioPresenca().forEach(l => {
    linhas.push([l.u.nome, rotuloTipo(l.u.tipo) === '—' ? '' : rotuloTipo(l.u.tipo), l.u.matricula || '', l.u.curso || '', l.dias, l.entradas,
      l.seg >= 60 ? formatarHoras(l.seg) : '', l.u.ultimaMarca > 0 ? dataHora(l.u.ultimaMarca) : '', ROTULO_SIT[l.situacao]].map(campo).join(';'));
  });
  const blob = new Blob(['﻿' + linhas.join('\r\n') + '\r\n'], { type: 'text/csv;charset=utf-8' });
  const a = el('a');
  a.href = URL.createObjectURL(blob);
  a.download = 'presenca-' + chaveDia(new Date()) + '.csv';
  document.body.appendChild(a);
  a.click();
  a.remove();
  setTimeout(() => URL.revokeObjectURL(a.href), 2000);
});

// Chamada ao abrir cada tela (irPara)
function aoAbrirTela(id) {
  if (id === 'config' && !estado.led) carregarLed();
  if (id === 'digitais' || id === 'dashboard' || id === 'presenca') { renderDados(); if (estado.dadosOk !== true) atualizarDados(); }
  if (id === 'presenca') renderPresenca();
}


iniciar();
})();
