// Rooms 2 hotfix 6h: the same two whose session never started, seated again and again (the owner's 3-player test, 28 Nov: a
// challenger whose game never reached the holder's, seated against it again each time it turned READY again, matches 7-12
// all void (connect), 25 s each). Now: PAIR_FAILS in a row and the two are barred from each other for PAIR_BAR_MS (while the
// one who stays is at the table and neither's addresses change): the next READY member plays the holder meanwhile; the one
// unseated told (you.bar) and both (table.last.twice). Fails on the code before 6h (the pair seated a third time at once).
//   cd tools/lobby && node test/room2-pair.test.mjs src/index.js   (in npm test)
import { lobby, settle } from './standin.mjs';
const { worker, env } = await lobby(process.argv[2]);
env.SWITCH_ROOMS2 = 'on';
env.ROOMS2_MSG_BURST = '100000';
const real_now = Date.now;
let skew = 0;
Date.now = () => real_now() + skew;
const advance = (ms) => { skew += ms; };
let fails = 0, checks = 0;
function check(what, got, want) {
	const ok = JSON.stringify(got) === JSON.stringify(want);
	checks++;
	if (!ok) fails++;
	console.log((ok ? 'ok   ' : 'FAIL ') + what + ': ' + JSON.stringify(got) + (ok ? '' : ' (wanted ' + JSON.stringify(want) + ')'));
}
let ipn = 1;
const next_ip = () => '198.18.' + (ipn >> 8) + '.' + (ipn++ & 255);
async function call(method, path, body, from = '198.51.100.1') {
	const init = { method, headers: { 'cf-connecting-ip': from, 'x-test-country': 'KR' } };
	if (body !== undefined) init.body = JSON.stringify(body);
	const req = new Request('http://lobby' + path, init);
	Object.defineProperty(req, 'cf', { value: { latitude: '37.5', longitude: '127.0', continent: 'AS' } });
	const r = await worker.fetch(req, env);
	const t = await r.text();
	let j = null;
	try { j = JSON.parse(t); } catch (e) {}
	await settle();
	return { status: r.status, body: j };
}
const C = '0123456789abcdef', V = 'v0.1.7-online-preview+host1';
const me = (name, extra = {}) => ({ game: 'vf3', version: V, content: C, name, cands: ['203.0.113.' + (ipn % 200 + 1) + ':7700'], relay: '', pool: V, accepts: ['stage'], rb: 6, ...extra });
const obj = (code) => env.ROOMS.objs.get(code);
const rec = (code) => (obj(code) ? obj(code).r : null);
async function member(path, name, extra) {
	const ip = next_ip();
	const r = await call('POST', path, me(name, extra), ip);
	if (r.status !== 200) return { status: r.status, body: r.body };
	return { name, ip, code: r.body.code || extra.code, mid: r.body.mid, mkey: r.body.mkey, state: r.body.state, status: 200 };
}
const act = async (m, op, extra = {}) => { const r = await call('POST', '/v2/room/' + op, { code: m.code, mid: m.mid, mkey: m.mkey, ...extra }, m.ip); if (r.body && r.body.state) m.state = r.body.state; return r; };
const alarm = async (code) => { if (obj(code)) await obj(code).alarm(); await settle(); };
function show(code) {
	const r = rec(code);
	if (!r) return 'GONE';
	const n = (mid) => (mid && r.members[mid] ? r.members[mid].who.name + (r.members[mid].away ? '*' : '') : '-');
	return `${r.t.phase} ${n(r.t.a)}/${n(r.t.b)} [${r.line.map(n).join(',')}] s${r.t.streak}` + (r.ready ? ' r:' + n(r.ready.mid) : '');
}
// (a seat that never starts: the holder's game says connecting, 26 s go by)
async function fail_once(H, code) {
	await act(H, 'connecting', { n: rec(code).t.n });
	advance(26000); await alarm(code);
}

{   // the same two, twice: barred; READY again waits; a third member plays the holder; the bar's time up: the two again
	const A = await member('/v2/room/create', 'AAA', {}), code = A.code;
	const B = await member('/v2/room/enter', 'BBB', { code });
	check('the pair seated', show(code), 'CONNECTING AAA/BBB [] s0');
	await fail_once(A, code);
	check('void once: the newcomer AWAY at the front', [show(code), rec(code).t.last.why, !!rec(code).t.last.twice], ['SOLO AAA/- [BBB*] s0', 'connect', false]);
	await act(B, 'ready');
	check('READY again: the two seated again (a second try)', show(code), 'CONNECTING AAA/BBB [] s0');
	await fail_once(A, code);
	check('void twice: AWAY, last.twice', [show(code), rec(code).t.last.why, !!rec(code).t.last.twice], ['SOLO AAA/- [BBB*] s0', 'connect', true]);
	await act(B, 'ready');
	await act(B, 'poll'); await act(A, 'poll');
	check('READY a third time: not seated against AAA again (the loop), waiting in line READY', show(code), 'SOLO AAA/- [BBB] s0');
	check('... BBB told: you.bar names AAA', [B.state && B.state.you && B.state.you.bar ? B.state.you.bar.name : null, A.state && A.state.you && A.state.you.bar ? 'A barred' : 'A not'], ['AAA', 'A not']);
	const E = await member('/v2/room/enter', 'EEE', { code });
	check('a third member READY: seated against the holder, BBB passed over', show(code), 'CONNECTING AAA/EEE [BBB] s0');
	await act(A, 'started', { n: rec(code).t.n }); await act(E, 'started', { n: rec(code).t.n });
	await act(A, 'result', { winner: 'a', n: rec(code).t.n }); await act(E, 'result', { winner: 'a', n: rec(code).t.n });
	check('EEE lost to AAA: BBB still passed over (AAA holds the table), EEE and AAA play on', show(code).replace(/ r:\w+/, ''), 'PLAYING AAA/EEE [BBB] s1');
	await act(A, 'poll'); await act(E, 'poll'); await act(B, 'poll');
	const line_of = (m) => (m.state.line || []).map((w) => w.name + (w.ready ? ' READY' : ' not'));
	check('... BBB not READY in the line as the games see it (no Start held back for them; 19 Dec, the review), its own READY as it was', [line_of(A), line_of(E), B.state.you.ready], [['BBB not'], ['BBB not'], true]);
	for (let i = 0; i < 10; i++) { advance(18100); for (const m of [A, B, E]) await act(m, 'poll'); }   // (all three still there, polling)
	await alarm(code);
	check('the bar\'s time up: BBB next in line again (called)', [rec(code).bar || null, show(code)], [null, 'READY AAA/EEE [BBB] s1 r:BBB']);
}
{   // the bar let go when the one barred gathers its link again (new addresses): seated at once
	const A = await member('/v2/room/create', 'PPP', {}), code = A.code;
	const B = await member('/v2/room/enter', 'QQQ', { code });
	await fail_once(A, code); await act(B, 'ready'); await fail_once(A, code);
	await act(B, 'ready');
	check('barred', show(code), 'SOLO PPP/- [QQQ] s0');
	const port = await call('POST', '/v2/room/enter', { ...me('QQQ', { cands: [rec(code).members[B.mid].who.cands[0].replace(/:\d+$/, ':7799')] }), code, mid: B.mid, mkey: B.mkey }, B.ip);
	await alarm(code);
	check('QQQ\'s link gathered again, the same network (a new port only, as after any failed start): still barred', [port.status, show(code)], [200, 'SOLO PPP/- [QQQ] s0']);
	const again = await call('POST', '/v2/room/enter', { ...me('QQQ', { cands: ['203.0.113.250:7701'] }), code, mid: B.mid, mkey: B.mkey }, B.ip);
	await alarm(code);
	check('QQQ\'s link gathered again on another network (new addresses): the bar let go, the two seated', [again.status, show(code)], [200, 'CONNECTING PPP/QQQ [] s0']);
}
{   // a pair that did start between two failures: never barred (in a row only)
	const A = await member('/v2/room/create', 'XXX', {}), code = A.code;
	const B = await member('/v2/room/enter', 'YYY', { code });
	await fail_once(A, code); await act(B, 'ready');
	await act(A, 'started', { n: rec(code).t.n }); await act(B, 'started', { n: rec(code).t.n });
	await act(A, 'result', { winner: 'desync', n: rec(code).t.n }); await act(B, 'result', { winner: 'desync', n: rec(code).t.n });
	await fail_once(A, code);
	check('one failure, a start, one failure: not barred', [!!rec(code).t.last.twice, !!rec(code).bar], [false, false]);
}

console.log(`\nroom2-pair: ${checks - fails} of ${checks} checks passed`);
Date.now = real_now;
process.exit(fails ? 1 : 0);
