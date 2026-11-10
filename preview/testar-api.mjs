// Teste do contrato HTTP do cadastro contra o servidor de SIMULAÇÃO (preview/servidor_teste.mjs).
// Confere as regras da API e do fluxo. NÃO prova o comportamento do sensor físico nem do ESP32
// (a máquina de estados real é testada em Reconhecimento_digital_ESP32/test com `pio test -e native`).
//
// Uso: node preview/testar-api.mjs            (inclui 1 teste em tempo real de 31 s)
//      node preview/testar-api.mjs --rapido   (pula o teste de 31 s)
import { spawn } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import path from 'node:path';

const aqui = path.dirname(fileURLToPath(import.meta.url));
const servidorJs = path.join(aqui, 'servidor_teste.mjs');
const RAPIDO = process.argv.includes('--rapido');
let falhas = 0, total = 0;
const ok = (cond, nome, detalhe = '') => { total++; if (!cond) falhas++; console.log((cond ? 'ok    ' : 'FALHA ') + nome + (detalhe ? '  [' + detalhe + ']' : '')); };
const espera = (ms) => new Promise((r) => setTimeout(r, ms));

async function iniciar(porta, extras = []) {
  const p = spawn(process.execPath, [servidorJs, '--porta', String(porta), ...extras], { stdio: ['ignore', 'pipe', 'inherit'] });
  await new Promise((resolve) => p.stdout.once('data', resolve));
  const base = 'http://localhost:' + porta;
  const post = async (rota, corpo) => { const r = await fetch(base + rota, { method: 'POST', headers: { 'Content-Type': 'application/x-www-form-urlencoded' }, body: corpo || '' }); return { http: r.status, corpo: await r.json() }; };
  return {
    base, proc: p,
    status: async () => (await fetch(base + '/api/status')).json(),
    logs: async () => (await (await fetch(base + '/api/logs')).json()).logs,
    modo: (modo) => post('/api/modo', modo === undefined ? '' : 'modo=' + modo),
    cancelar: () => post('/api/cadastro/cancelar'),
    sim: async (rota) => (await fetch(base + '/_sim/' + rota, { method: 'POST' })).json(),
    contadores: async () => (await (await fetch(base + '/_sim/contadores')).json()),
    parar: () => p.kill()
  };
}
const conta = (logs, re) => logs.filter((l) => re.test(l)).length;

// ---------------------------------------------------------------- fluxo completo (prazo de 30 s)
const s = await iniciar(8090);
try {
  console.log('\n# 1 e 2. Inicia em reconhecimento e continua assim sem comando de cadastro');
  let st = await s.status();
  ok(st.modo === 'Reconhecimento' && st.tentativa === 0 && st.resultado === 'nenhum', 'estado inicial: Reconhecimento, sem tentativa');
  ok(st.leitor === 'pronto' && st.prazoS === 30 && !st.cadastroRestanteMs, 'leitor pronto; prazo 30 s; sem tempo restante');
  for (let i = 0; i < 40; i++) { await s.status(); await s.logs(); await espera(25); }
  st = await s.status();
  ok(st.modo === 'Reconhecimento' && st.tentativa === 0, '40 consultas de /api/status e /api/logs: modo e tentativa iguais');

  console.log('\n# 3. Início por solicitação explícita');
  let r = await s.modo('cadastro');
  ok(r.http === 200 && r.corpo.codigo === 'iniciado', 'POST modo=cadastro -> 200 iniciado', r.corpo.mensagem);
  st = await s.status();
  ok(st.modo === 'Cadastro' && st.tentativa === 1 && st.cadastroRestanteMs > 29000, 'modo Cadastro, tentativa 1, ~30 s');

  console.log('\n# 4. Troca de modo bloqueada durante o cadastro, inclusive por HTTP direto');
  r = await s.modo('reconhecimento');
  ok(r.http === 409 && r.corpo.codigo === 'cadastro_em_andamento', 'POST modo=reconhecimento -> 409 cadastro_em_andamento', r.corpo.mensagem);
  st = await s.status();
  ok(st.modo === 'Cadastro' && st.tentativa === 1, 'o cadastro continua ativo depois do pedido recusado');
  r = await s.modo('qualquer');
  ok(r.http === 400, 'modo inválido continua 400');
  await s.sim('botao');
  st = await s.status();
  ok(st.modo === 'Cadastro' && (await s.logs()).some((l) => /\[BOTAO\] Ignorado/.test(l)), 'botão físico é ignorado durante o cadastro (e registrado)');

  console.log('\n# 5. Novas tentativas e cliques repetidos não reiniciam o prazo');
  await s.sim('tempo?s=10');
  const antes = (await s.status()).cadastroRestanteMs;
  const r2 = await s.modo('cadastro');
  const r3 = await s.modo('cadastro');
  ok(r2.http === 409 && r3.http === 409 && r2.corpo.codigo === 'em_andamento', 'novos pedidos de cadastro -> 409 em_andamento');
  st = await s.status();
  ok(st.tentativa === 1 && st.cadastroRestanteMs <= antes && st.cadastroRestanteMs > 19000 && st.cadastroRestanteMs < 21000, 'tentativa 1 e prazo não reiniciado (~20 s restantes)', String(st.cadastroRestanteMs));

  console.log('\n# 6. Cancelamento explícito, com retorno confirmado ao reconhecimento');
  r = await s.cancelar();
  ok(r.http === 200 && r.corpo.codigo === 'cancelado', 'POST /api/cadastro/cancelar -> 200 cancelado', r.corpo.mensagem);
  st = await s.status();
  ok(st.modo === 'Reconhecimento' && st.resultado === 'cancelado' && st.motivo === 'painel' && st.cadastroRestanteMs === 0, 'status confirma: Reconhecimento, resultado cancelado');
  ok((await s.logs()).some((l) => /Cadastro cancelado \(painel\)/.test(l)), 'cancelamento registrado no log');

  console.log('\n# 7. Cancelamento sem tentativa ativa é rejeitado');
  r = await s.cancelar();
  ok(r.http === 409 && r.corpo.codigo === 'sem_cadastro', 'cancelar sem cadastro -> 409 sem_cadastro', r.corpo.mensagem);
  st = await s.status();
  ok(st.resultado === 'cancelado' && st.modo === 'Reconhecimento', 'o resultado anterior não foi alterado');
  r = await s.modo('reconhecimento');
  ok(r.http === 200, 'modo=reconhecimento em reconhecimento é aceito (sem efeito)');

  console.log('\n# 8. Expiração aos 30 s e retorno automático');
  r = await s.modo('cadastro');
  ok(r.http === 200 && (await s.status()).tentativa === 2, 'nova tentativa (2) aceita depois do cancelamento');
  await s.sim('tempo?s=29');
  st = await s.status();
  ok(st.modo === 'Cadastro' && st.cadastroRestanteMs > 0, 'aos 29 s ainda em cadastro');
  await s.sim('tempo?s=2');
  st = await s.status();
  ok(st.modo === 'Reconhecimento' && st.resultado === 'expirado' && st.motivo === 'tempo', 'aos 31 s: Reconhecimento, resultado expirado');
  ok(conta(await s.logs(), /Prazo de 30 s esgotado/) === 1, 'prazo esgotado registrado uma única vez');

  console.log('\n# 9. Sucesso e falha encerram sozinhos, sem cancelar');
  await s.modo('cadastro');
  await espera(400);
  for (let k = 0; k < 4; k++) await s.sim('avancar');
  st = await s.status();
  ok(st.modo === 'Reconhecimento' && st.resultado === 'sucesso' && st.id === 1, 'sucesso: volta ao reconhecimento com ID', 'id=' + st.id);
  await s.modo('cadastro');
  await espera(400);
  await s.sim('avancar');
  await s.sim('avancar?falha=digitais_diferentes');
  st = await s.status();
  ok(st.modo === 'Reconhecimento' && st.resultado === 'falha' && st.motivo === 'digitais_diferentes', 'falha: volta ao reconhecimento com motivo');

  console.log('\n# 10. Condições de corrida: só uma transição final');
  await s.modo('cadastro');
  const tentativa = (await s.status()).tentativa;
  const cancelamentos = await Promise.all([1, 2, 3, 4, 5].map(() => s.cancelar()));
  ok(cancelamentos.filter((x) => x.http === 200).length === 1 && cancelamentos.filter((x) => x.http === 409).length === 4, '5 cancelamentos simultâneos: 1 aceito e 4 recusados');
  ok(conta(await s.logs(), new RegExp('Cadastro cancelado \\(painel\\)')) >= 1 && (await s.status()).resultado === 'cancelado', 'resultado único: cancelado');
  await s.modo('cadastro');
  await espera(400);
  const mistos = await Promise.all([s.cancelar(), s.sim('avancar?falha=erro_gravar'), s.cancelar(), s.sim('avancar')]);
  st = await s.status();
  const logs10 = await s.logs();
  ok(st.modo === 'Reconhecimento' && ['cancelado', 'falha'].includes(st.resultado), 'cancelar x falha simultâneos: terminou em reconhecimento com um único resultado', st.resultado);
  const finais = conta(logs10.slice(-8), /Voltando ao reconhecimento/);
  ok(finais === 1, 'a tentativa registrou UM único retorno ao reconhecimento no log', String(finais));
  // cancelamento chega depois dos 30 s: o prazo prevalece
  await s.modo('cadastro');
  await s.sim('tempo?s=31');
  r = await s.cancelar();
  st = await s.status();
  ok(r.http === 409 && st.resultado === 'expirado', 'cancelar depois do prazo -> 409 e o resultado fica "expirado"', st.resultado);
  // vários pedidos de início simultâneos
  const t0 = (await s.status()).tentativa;
  const inicios = await Promise.all([1, 2, 3, 4].map(() => s.modo('cadastro')));
  ok(inicios.filter((x) => x.http === 200).length === 1 && (await s.status()).tentativa === t0 + 1, '4 pedidos de início simultâneos: 1 tentativa criada');
  await s.cancelar();

  console.log('\n# 11. Perda de comunicação: o ESP32 segue sozinho e nada é iniciado/cancelado pelo painel');
  await s.modo('cadastro');
  const postsAntes = (await s.contadores()).posts;
  await s.sim('offline?on=1');
  let caiu = false;
  try { await s.status(); } catch { caiu = true; }
  ok(caiu, 'com a comunicação derrubada, /api/status não responde');
  await s.sim('tempo?s=31');                  // o prazo corre no "ESP32" mesmo sem cliente
  await s.sim('offline?on=0');
  st = await s.status();
  ok(st.modo === 'Reconhecimento' && st.resultado === 'expirado', 'ao restabelecer, o leitor já tinha voltado ao reconhecimento (expirado)');
  ok((await s.contadores()).posts === postsAntes, 'nenhum comando POST foi enviado durante a queda');
} finally {
  s.parar();
}

// ---------------------------------------------------------------- pessoas, histórico, hora e LEDs
const d = await iniciar(8093);
try {
  let cookieD = '';
  const postD = async (rota, corpo) => { const r = await fetch(d.base + rota, { method: 'POST', headers: Object.assign({ 'Content-Type': 'application/x-www-form-urlencoded' }, cookieD ? { Cookie: cookieD } : {}), body: corpo || '' }); return { http: r.status, corpo: await r.json().catch(() => ({})), cookie: (r.headers.get('set-cookie') || '').split(';')[0] }; };
  const getJ = async (rota) => (await fetch(d.base + rota, { headers: cookieD ? { Cookie: cookieD } : {} })).json();
  const entrar = async (senha = 'admin') => { const x = await postD('/api/login', 'senha=' + senha); if (x.http === 200) cookieD = x.cookie; return x; };
  const sair = () => { cookieD = ''; };
  console.log('\n# Cadastro com dados, banco e histórico');
  let st = await d.status();
  ok(st.versao === 0 && st.usuarios === 0 && st.capacidade === 162 && st.hora === 0 && st.clientes === 1 && typeof st.uptimeS === 'number', 'status traz uptime, clientes, usuarios, capacidade, hora e versao');
  let r = await postD('/api/hora', 'epoch=0');
  ok(r.http === 400, 'hora inválida -> 400');
  r = await postD('/api/hora', 'epoch=' + Math.floor(Date.now() / 1000) + '&tz=-180');
  ok(r.http === 200 && (await d.status()).hora > 1700000000, 'hora do navegador aceita e refletida no status');
  r = await postD('/api/cadastro', 'nome=%20%20&curso=X');
  ok(r.http === 400 && r.corpo.codigo === 'nome_obrigatorio', 'cadastro sem nome -> 400 nome_obrigatorio');
  ok((await d.status()).modo === 'Reconhecimento', 'pedido recusado não iniciou cadastro');
  r = await postD('/api/cadastro', new URLSearchParams({ nome: 'Ana Souza', tipo: 'aluno', matricula: '2026001', curso: 'Engenharia', dedo: 'Polegar direito' }).toString());
  ok(r.http === 200 && r.corpo.codigo === 'iniciado', 'cadastro com dados -> 200 iniciado');
  r = await postD('/api/cadastro', 'nome=Outra');
  ok(r.http === 409, 'segundo cadastro durante o primeiro -> 409');
  await espera(400);
  for (let k = 0; k < 4; k++) await d.sim('avancar');
  st = await d.status();
  ok(st.resultado === 'sucesso' && st.id === 1 && st.usuarios === 1 && st.versao > 0, 'sucesso grava a pessoa (ID 1) e sobe a versão');
  const us = await getJ('/api/usuarios');
  ok(us.length === 1 && us[0].nome === 'Ana Souza' && us[0].tipo === 'aluno' && us[0].presente === false && us[0].matricula === '2026001' && us[0].curso === 'Engenharia' && us[0].criadoEm > 0, 'GET /api/usuarios devolve os dados do formulário (com tipo e presença)');
  let ev = await getJ('/api/eventos');
  ok(ev.some((e) => e.tipo === 'cadastro' && e.id === 1 && e.nome === 'Ana Souza' && e.t > 0), 'evento "cadastro" no histórico, com data');

  console.log('\n# Cadastro sem dados (rota antiga) vira "Sem nome"');
  await d.modo('cadastro'); await espera(400);
  for (let k = 0; k < 4; k++) await d.sim('avancar');
  const us2 = await getJ('/api/usuarios');
  ok(us2.length === 2 && us2.find((u) => u.id === 2).nome === 'Sem nome (ID 2)', 'pessoa sem dados recebe "Sem nome (ID 2)"');

  console.log('\n# Rotas que alteram dados exigem o administrador');
  for (const [rota, corpo] of [['/api/usuario', 'id=2&nome=X'], ['/api/usuario/excluir', 'id=2'], ['/api/usuarios/excluir', 'ids=2'], ['/api/usuarios/excluir-todos', 'confirmar=APAGAR'],
    ['/api/sincronizar', ''], ['/api/eventos/limpar', ''], ['/api/led', 'cor_rec_sucesso=%230000ff&efeito_rec_sucesso=fixo'], ['/api/led/padrao', ''], ['/api/admin/senha', 'nova=abcd']]) {
    const x = await postD(rota, corpo);
    ok(x.http === 401 && x.corpo.codigo === 'nao_autorizado', 'sem login: POST ' + rota + ' -> 401');
  }
  ok((await getJ('/api/usuarios')).length === 2 && (await d.status()).admin === false, 'nada foi alterado e o status informa admin=false');
  r = await entrar('errada');
  ok(r.http === 401 && r.corpo.codigo === 'senha_incorreta', 'senha errada -> 401 senha_incorreta');
  r = await entrar('admin');
  ok(r.http === 200 && r.corpo.senhaPadrao === true && /^bc_sessao=\w+/.test(r.cookie), 'senha certa -> 200, cookie de sessão e aviso de senha de fábrica');
  ok((await getJ('/api/status')).admin === true, 'com o cookie, o status informa admin=true');
  const abertas = await Promise.all([postD('/api/hora', 'epoch=' + Math.floor(Date.now() / 1000)), postD('/api/led/testar', 'cor=%23ff0000')]);
  ok(abertas.every((x) => x.http === 200), 'hora e teste de LED continuam sem senha');

  console.log('\n# Edição e exclusão');
  const v0 = (await d.status()).versao;
  r = await postD('/api/usuario', 'id=2&nome=Bruno%20Lima&curso=Direito&tipo=professor');
  ok(r.http === 200 && (await getJ('/api/usuarios')).find((u) => u.id === 2).nome === 'Bruno Lima' && (await getJ('/api/usuarios')).find((u) => u.id === 2).tipo === 'professor' && (await d.status()).versao > v0, 'editar pessoa (inclui tipo) -> 200 e versão sobe');
  r = await postD('/api/usuario', 'id=2&nome=');
  ok(r.http === 400, 'nome vazio -> 400');
  r = await postD('/api/usuario', 'id=99&nome=X');
  ok(r.http === 404, 'pessoa inexistente -> 404');
  await d.modo('cadastro');
  r = await postD('/api/usuario/excluir', 'id=2');
  ok(r.http === 409 && r.corpo.codigo === 'cadastro_em_andamento', 'excluir durante cadastro -> 409');
  await d.cancelar();
  r = await postD('/api/usuario/excluir', 'id=2');
  ok(r.http === 200 && (await getJ('/api/usuarios')).length === 1 && (await d.status()).usuarios === 1, 'excluir pessoa -> 200 e some da lista');
  ev = await getJ('/api/eventos');
  ok(ev.some((e) => e.tipo === 'exclusao' && e.id === 2) && ev.some((e) => e.tipo === 'cadastro_cancelado'), 'exclusão e cancelamento ficam no histórico');

  console.log('\n# Exportação e histórico');
  const bruto = new Uint8Array(await (await fetch(d.base + '/eventos.csv')).arrayBuffer());   // text() descartaria o BOM
  const csv = new TextDecoder('utf-8', { ignoreBOM: true }).decode(bruto);
  ok(bruto[0] === 0xEF && bruto[1] === 0xBB && bruto[2] === 0xBF && csv.split('\n')[0].includes('epoch;data_hora;uptime_s;tipo;id;nome;confianca;detalhe'), 'eventos.csv com BOM e cabeçalho com ";"');
  const csvU = await (await fetch(d.base + '/usuarios.csv')).text();
  ok(csvU.split('\n')[0].replace('\uFEFF', '') === 'id;nome;matricula;curso;tipo;dedo;criado_em;criado_em_data;presente' && csvU.includes('Ana Souza;2026001;Engenharia;aluno;Polegar direito'), 'usuarios.csv traz os campos do cadastro, com tipo e presença');
  ok((await getJ('/api/eventos?limite=2')).length === 2, 'limite do histórico respeitado');
  r = await postD('/api/eventos/limpar');
  ok(r.http === 200 && (await getJ('/api/eventos')).length === 0 && (await getJ('/api/usuarios')).length === 1, 'apagar histórico mantém as pessoas');

  console.log('\n# LEDs');
  const led = await getJ('/api/led');
  ok(led.length === 9 && led[0].chave === 'rec_aguardando' && led[2].chave === 'rec_saida' && /^#[0-9A-F]{6}$/.test(led[0].cor), 'GET /api/led lista as 9 situações (inclui saída)');
  r = await postD('/api/led', 'cor_rec_sucesso=vermelho&efeito_rec_sucesso=fixo');
  ok(r.http === 400 && (await getJ('/api/led'))[1].cor === '#00FF00', 'cor inválida -> 400 e nada muda');
  r = await postD('/api/led', 'cor_rec_sucesso=%230000ff&efeito_rec_sucesso=pisca&int_rec_sucesso=300');
  const led2 = (await getJ('/api/led'))[1];
  ok(r.http === 200 && led2.cor === '#0000FF' && led2.efeito === 'pisca' && led2.intervaloMs === 300, 'salvar LED -> 200 e valores novos');
  r = await postD('/api/led/testar', 'cor=%23ff0000&efeito=fixo');
  ok(r.http === 200, 'testar LED -> 200');
  r = await postD('/api/led/padrao');
  ok(r.http === 200 && (await getJ('/api/led'))[1].cor === '#00FF00', 'restaurar padrão volta às cores originais');

  console.log('\n# Presença: entrada, saída e leitura repetida');
  // Ana (ID 1) está no banco. A hora do simulador corre sozinha; a repetição em < 60 s é ignorada.
  await d.sim('ler?id=1');
  let evs = await getJ('/api/eventos');
  ok(evs.filter((e) => e.tipo === 'reconhecido' && e.id === 1).at(-1)?.d === 'entrada' && (await getJ('/api/usuarios'))[0].presente === true, '1ª leitura do dia = entrada; pessoa fica presente');
  await d.sim('ler?id=1');
  evs = await getJ('/api/eventos');
  ok(evs.filter((e) => e.tipo === 'reconhecido' && e.id === 1).at(-1).d === '', 'leitura repetida em menos de 1 min não marca nada');
  await d.sim('tempo?s=120');
  await d.sim('ler?id=1');
  evs = await getJ('/api/eventos');
  const usA = (await getJ('/api/usuarios')).find((u) => u.id === 1);
  ok(evs.filter((e) => e.tipo === 'reconhecido' && e.id === 1).at(-1).d === 'saida' && usA.presente === false && usA.ultimaMarca > 0, 'depois de 1 min: saída; pessoa deixa de estar presente');
  await d.sim('tempo?s=120');
  await d.sim('ler?id=1');
  ok((await getJ('/api/usuarios')).find((u) => u.id === 1).presente === true, 'nova leitura volta a marcar entrada');
  await d.sim('ler');
  ok((await getJ('/api/eventos')).at(-1).tipo === 'negado', 'digital desconhecida gera "negado"');

  console.log('\n# Digitais só no sensor, sincronização e exclusão em lote');
  await d.sim('sensor?id=40&on=1'); await d.sim('sensor?id=41&on=1'); await d.sim('sensor?id=42&on=1');
  st = await d.status();
  ok(st.templates === st.usuarios + 3, 'o leitor tem 3 digitais a mais que o banco', st.templates + ' x ' + st.usuarios);
  r = await postD('/api/sincronizar');
  ok(r.http === 200 && r.corpo.codigo === 'iniciado', 'sincronizar -> 200 iniciado');
  r = await postD('/api/sincronizar');
  ok(r.http === 409 && r.corpo.codigo === 'manutencao_em_andamento', 'outra tarefa durante a sincronização -> 409');
  r = await postD('/api/usuarios/excluir', 'ids=1');
  ok(r.http === 409 && r.corpo.codigo === 'manutencao_em_andamento', 'excluir em lote durante a sincronização -> 409');
  st = await d.status();
  ok(st.manut === 1 && st.manutTotal === 162, 'status mostra manut=1 e o total de posições');
  for (let i = 0; i < 60 && (await d.status()).manut; i++) await espera(100);
  st = await d.status();
  ok(st.manut === 0 && st.manutResultado === 'ok' && st.manutNovas === 3, 'sincronização termina com 3 novas', JSON.stringify([st.manut, st.manutResultado, st.manutNovas]));
  let usr = await getJ('/api/usuarios');
  ok(['Sem nome (ID 40)', 'Sem nome (ID 41)', 'Sem nome (ID 42)'].every((n) => usr.some((u) => u.nome === n)), 'as 3 digitais aparecem como "Sem nome (ID n)"');
  ok((await getJ('/api/eventos')).some((e) => e.tipo === 'sincronizacao' && e.d === 'achadas=4'), 'evento "sincronizacao" registrado');
  r = await postD('/api/usuarios/excluir', 'ids=');
  ok(r.http === 400 && r.corpo.codigo === 'lista_invalida', 'lote vazio -> 400');
  r = await postD('/api/usuarios/excluir', 'ids=40,41,42');
  ok(r.http === 200, 'excluir 3 selecionadas -> 200 iniciado');
  for (let i = 0; i < 60 && (await d.status()).manut; i++) await espera(100);
  usr = await getJ('/api/usuarios');
  ok(!usr.some((u) => u.id >= 40) && (await d.status()).templates === usr.length, 'as 3 foram apagadas do banco e do leitor');
  ok((await getJ('/api/eventos')).filter((e) => e.tipo === 'exclusao' && e.d === 'lote').length === 3, '3 eventos de exclusão em lote');
  r = await postD('/api/usuarios/excluir-todos', '');
  ok(r.http === 400 && r.corpo.codigo === 'confirmacao' && (await getJ('/api/usuarios')).length > 0, 'apagar tudo sem "APAGAR" -> 400 e nada some');
  r = await postD('/api/usuarios/excluir-todos', 'confirmar=APAGAR');
  st = await d.status();
  ok(r.http === 200 && (await getJ('/api/usuarios')).length === 0 && st.templates === 0, 'apagar tudo com confirmação limpa o leitor e a lista');
  ok((await getJ('/api/eventos')).some((e) => e.tipo === 'exclusao' && e.d === 'todas'), 'evento "exclusao/todas" registrado');

  console.log('\n# Sessão, logout e troca de senha');
  r = await postD('/api/logout');
  ok(r.http === 200, 'logout -> 200');
  r = await postD('/api/sincronizar');
  ok(r.http === 401, 'com o cookie antigo (sessão encerrada) -> 401');
  r = await entrar('admin');
  r = await postD('/api/admin/senha', 'nova=abc');
  ok(r.http === 400 && r.corpo.codigo === 'senha_invalida', 'senha nova curta -> 400');
  r = await postD('/api/admin/senha', 'nova=segredo1');
  ok(r.http === 200, 'trocar a senha -> 200');
  r = await postD('/api/sincronizar');
  ok(r.http === 401, 'a troca encerra as sessões');
  r = await entrar('admin');
  ok(r.http === 401, 'a senha antiga deixa de valer');
  r = await entrar('segredo1');
  ok(r.http === 200 && r.corpo.senhaPadrao === false, 'a senha nova vale e não é mais a de fábrica');
  sair();
  let ultimo = 0;
  for (let i = 0; i < 5; i++) ultimo = (await postD('/api/login', 'senha=x' + i)).http;
  r = await postD('/api/login', 'senha=segredo1');
  ok(ultimo === 401 && r.http === 429 && r.corpo.codigo === 'bloqueado', '5 senhas erradas bloqueiam o login (429), até com a senha certa');
  await d.sim('tempo?s=31');
  r = await entrar('segredo1');
  ok(r.http === 200, 'passados 30 s o login volta a funcionar');
} finally {
  d.parar();
}

// ---------------------------------------------------------------- sensor ausente
const a = await iniciar(8091, ['--sensor-ausente']);
try {
  console.log('\n# Sensor indisponível');
  let st = await a.status();
  ok(st.leitor === 'indisponivel' && st.modo === 'Reconhecimento', 'status mostra leitor indisponível');
  const r = await a.modo('cadastro');
  ok(r.http === 503 && r.corpo.codigo === 'sensor_indisponivel', 'pedido de cadastro -> 503', r.corpo.mensagem);
  st = await a.status();
  ok(st.modo === 'Reconhecimento' && st.tentativa === 0, 'nada foi iniciado');
  const c = await a.cancelar();
  ok(c.http === 409, 'cancelar sem cadastro -> 409');
} finally {
  a.parar();
}

// ---------------------------------------------------------------- tempo real (31 s)
if (!RAPIDO) {
  const t = await iniciar(8092);
  try {
    console.log('\n# Prazo em tempo real: 30 s de verdade, sem nenhuma consulta no meio');
    await t.modo('cadastro');
    const ini = Date.now();
    await espera(31000);
    const st = await t.status();
    const dec = (Date.now() - ini) / 1000;
    ok(st.modo === 'Reconhecimento' && st.resultado === 'expirado', 'depois de ' + dec.toFixed(1) + ' s reais: Reconhecimento, expirado');
  } finally {
    t.parar();
  }
}

console.log('\n' + (falhas ? 'FALHAS: ' + falhas + ' de ' + total : 'Todos os ' + total + ' testes passaram') + ' (simulação, não o ESP32)');
process.exit(falhas ? 1 : 0);
