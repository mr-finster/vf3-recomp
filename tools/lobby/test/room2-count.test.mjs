// A Rooms 2 room's head count on the rooms list: its row's members (everyone in the room, as enter counts them for the
// room's max: the table's, the line's, its watchers) and max (its players at most, 0 none), told to the online count by
// the room; none on a /v1 room's row; an older room's telling without them counted from its members' ids.
//   node test/room2-count.test.mjs src/index.js
import { lobby, settle } from './standin.mjs';
const { worker, env } = await lobby(process.argv[2]);
const PRINT = process.argv.includes('--print');
env.SWITCH_ROOMS2 = 'on';
env.ROOMS2_MSG_BURST = '100000';   // (a member's calls' rate: test/room2-review.test.mjs has it; here each member's calls come all at once)
const real_now = Date.now;
let skew = 0;
Date.now = () => real_now() + skew;   // (time moved on by advance(): a ready check's 15 s, an empty room's minute)
const advance = (ms) => { skew += ms; };
let fails = 0, checks = 0;
function check(what, got, want, quiet = !PRINT) {
	const ok = JSON.stringify(got) === JSON.stringify(want);
	checks++;
	if (!ok) fails++;
	if (!ok || !quiet) console.log((ok ? 'ok   ' : 'FAIL ') + what + ': ' + JSON.stringify(got) + (ok ? '' : ' (wanted ' + JSON.stringify(want) + ')'));
}
let ipn = 1;
async function call(method, path, body, from = '198.51.100.1') {
	const init = { method, headers: { 'cf-connecting-ip': from, 'x-test-country': 'KR' } };
	if (body !== undefined) init.body = body instanceof Uint8Array ? body : JSON.stringify(body);
	const req = new Request('http://lobby' + path, init);
	Object.defineProperty(req, 'cf', { value: { latitude: '37.5', longitude: '127.0', continent: 'AS' } });
	const r = await worker.fetch(req, env);
	const type = r.headers.get('content-type') || '';
	const out = { status: r.status, body: type.includes('json') ? await r.json() : null };
	await settle();
	return out;
}
const C = '0123456789abcdef', V = 'v0.1.7-online-preview+host1';
const me = (name, extra = {}) => ({ game: 'vf3', version: V, content: C, name, cands: ['203.0.113.' + (ipn % 200 + 1) + ':7700'], relay: '', pool: V, accepts: ['stage'], rb: 6, ...extra });
const old_game = (name, extra = {}) => ({ game: 'vf3', version: 'v0.1.7-online-preview', content: C, name, cands: ['203.0.113.8:7700'], relay: '', ...extra });
const obj = (code) => env.ROOMS.objs.get(code);
const rec = (code) => (obj(code) ? obj(code).r : null);

// ---- members: each from an address of its own, on a socket (as a game is) unless asked not to be ----
async function socket_for(m) {
	const r = await worker.fetch(new Request(`http://lobby/v2/room/ws?code=${m.code}&mid=${m.mid}&mkey=${m.mkey}`, { headers: { upgrade: 'websocket', 'cf-connecting-ip': m.ip } }), env);
	if (r.status !== 101) return r.status;
	m.ws = r.webSocket;
	m.ws.accept();
	m.said = [];
	m.ws.addEventListener('message', (e) => { if (e.data === 'pong') return; const d = JSON.parse(e.data); m.said.push(d); if (d.state) m.state = d.state; });
	await settle();
	return 101;
}
async function create(name, extra = {}, sock = true) {
	const ip = '198.51.' + (100 + (ipn >> 8)) + '.' + (ipn++ & 255);
	const r = await call('POST', '/v2/room/create', me(name, extra), ip);
	if (r.status !== 200) return { status: r.status, body: r.body };
	const m = { name, ip, code: r.body.code, mid: r.body.mid, mkey: r.body.mkey, owner_key: r.body.owner_key, wid: r.body.wid, state: r.body.state, status: 200 };
	if (sock) await socket_for(m);
	return m;
}
async function enter(code, name, extra = {}, sock = true, ip) {
	ip = ip || '198.51.' + (100 + (ipn >> 8)) + '.' + (ipn++ & 255);
	const r = await call('POST', '/v2/room/enter', { ...me(name, extra), code }, ip);
	if (r.status !== 200) return { status: r.status, body: r.body };
	const m = { name, ip, code, mid: r.body.mid, mkey: r.body.mkey, state: r.body.state, status: 200 };
	if (sock) await socket_for(m);
	return m;
}
const act = (m, op, extra = {}) => call('POST', '/v2/room/' + op, { code: m.code, mid: m.mid, mkey: m.mkey, ...extra }, m.ip);
const alarm = async (code) => { if (obj(code)) await obj(code).alarm(); await settle(); };
// (the online count told of a room's last change now (told at most every 10 s, the last always, by its alarm): its last
// telling taken as long ago, its alarm run, the clock not moved)
const told = async (...codes) => { for (const c of codes) { if (obj(c)) obj(c).told2 = 0; await alarm(c); } };
// (the room as the lobby holds it, in a line: "PHASE A/B [line] sN", an AWAY member with a *, and while one's getting
// ready " r:NAME")
function show(code) {
	const r = rec(code);
	if (!r) return 'GONE';
	const n = (mid) => (mid && r.members[mid] ? r.members[mid].who.name + (r.members[mid].away ? '*' : '') : '-');
	return `${r.t.phase} ${n(r.t.a)}/${n(r.t.b)} [${r.line.map(n).join(',')}] s${r.t.streak}` + (r.ready ? ' r:' + n(r.ready.mid) : '');
}
const said = (res) => (res.status === 200 ? (res.body && res.body.ok === false ? res.body.error : 'ok') : res.status + ' ' + (res.body && res.body.error));
const stats = () => env.STATS.objs.get('all');
// (the room's row on the list as the online count has it now: its last change told first)
const row = async (m) => { await told(m.code); return stats().rooms().find((x) => x.v === 2 && x.room2 && x.room2.code === m.code); };
const hc = (x) => (x ? x.members + '/' + x.max : 'none');

// a room for 6: its count rises with each who enters, a watcher not counted (the max is of players), down as
// one leaves; at 6 the next is in as a watcher, the row 6/6
{
	const A = await create('AAA', { listed: true, room: 'SIX', rules: { max: 6 } });
	check('a room for 6, its creator alone: 1/6', hc(await row(A)), '1/6');
	const B = await enter(A.code, 'BBB');
	check('one more: 2/6', hc(await row(A)), '2/6');
	const Cm = await enter(A.code, 'CCC'), D = await enter(A.code, 'DDD');
	check('four: 4/6 (two in the line)', [hc(await row(A)), (await row(A)).line], ['4/6', 2]);
	await act(Cm, 'leave_line');
	check('one out of the line, watching in the room: 3/6 (a watcher isn\'t a player), the line 1', [rec(A.code).members[Cm.mid].watcher, hc(await row(A)), (await row(A)).line], [true, '3/6', 1]);
	await act(D, 'leave');
	check('one left the room: 2/6', hc(await row(A)), '2/6');
	const E = await enter(A.code, 'EEE'), F = await enter(A.code, 'FFF'), G = await enter(A.code, 'GGG');
	check('three more: 5/6', [E.status, F.status, G.status, hc(await row(A))], [200, 200, 200, '5/6']);
	check('one more: 6/6', [(await enter(A.code, 'III')).status, hc(await row(A))], [200, '6/6']);
	const H = await enter(A.code, 'HHH');
	check('the 7th player in as a watcher, the row 6/6 still', [H.status, H.state && H.state.you.watcher, hc(await row(A))], [200, true, '6/6']);
	check('the row\'s count is the room\'s players (as its max counts them), not its watchers', [(await row(A)).members, Object.keys(rec(A.code).members).length], [6, 8]);
	// (the creator's settings: a new max told)
	await call('POST', '/v2/room/settings', { code: A.code, owner_key: A.owner_key, rules: { max: 8 } }, A.ip);
	check('settings: max 8, the row 6/8', hc(await row(A)), '6/8');
	await call('POST', '/v2/room/settings', { code: A.code, owner_key: A.owner_key, rules: { max: 0 } }, A.ip);
	check('settings: no limit, the row 6/0 (the page shows "6")', hc(await row(A)), '6/0');
	const rows = (await call('GET', '/v1/online')).body.rooms || [];
	const mine = rows.find((x) => x.v === 2 && x.room2 && x.room2.code === A.code);
	check('/v1/online\'s row has them', mine ? [typeof mine.members, typeof mine.max] : 'not listed', ['number', 'number']);
}
// a room with max 0, and one without rules (an older build's create): max 0, the count as ever
{
	const A = await create('NOLIMIT', { listed: true, rules: { max: 0 } }), B = await enter(A.code, 'BBB');
	check('max 0: no limit, max reported 0', hc(await row(A)), '2/0');
	const O = await create('NORULES', { listed: true });
	await enter(O.code, 'XXX'); await enter(O.code, 'YYY');
	check('no rules (an older build\'s room): max 0', hc(await row(O)), '3/0');
}
// a /v1 room's row: neither (a listed host, as an older build makes)
{
	const v1 = await call('POST', '/v1/host', { ...me('V1H'), listed: true, persist: true }, '198.51.77.1');
	const x = stats().rooms().find((y) => y.code === v1.body.code);
	check('a /v1 room\'s row: listed, no members or max', x ? ['members' in x, 'max' in x, x.v === 2] : 'not listed', [false, false, false]);
}
// an older room's telling (no members or max: a room object from before this, until it's told again): counted from its
// members' ids, max 0
{
	await env.STATS.get(env.STATS.idFromName('all')).fetch('https://stats/tell', { method: 'POST', body: JSON.stringify({ game: 'vf3', version: V, op: 'room2', code: 'KDRMR2', listed: true, table: [['OLD', 'KR'], ['TWO', 'JP']],
		sids: ['1000000000000001', '1000000000000002', '1000000000000003'], countries: ['KR', 'JP', 'KR'], aid: '2000000000000001' }) });
	const x = stats().rooms().find((y) => y.v === 2 && y.room2 && y.room2.code === 'KDRMR2');
	check('an older telling: 3 by its members\' ids, max 0', hc(x), '3/0');
	// (a row kept from before this (no members stored): counted from its sid, guest and line)
	const h = stats().s.hosts.KDRMR2;
	delete h.members; delete h.max;
	const y = stats().rooms().find((z) => z.v === 2 && z.room2 && z.room2.code === 'KDRMR2');
	check('a row stored before this: 3 from its members, max 0', hc(y), '3/0');
	// (hostile numbers from a telling: kept to the room's limits)
	await env.STATS.get(env.STATS.idFromName('all')).fetch('https://stats/tell', { method: 'POST', body: JSON.stringify({ game: 'vf3', version: V, op: 'room2', code: 'KDRMR3', listed: true, table: [['BIG', 'KR'], null],
		sids: ['1000000000000009'], countries: ['KR'], members: 1e6, max: -4, aid: '2000000000000002' }) });
	check('a telling\'s numbers kept in range', hc(stats().rooms().find((z) => z.v === 2 && z.room2 && z.room2.code === 'KDRMR3')), '34/0');
}

console.log((fails ? fails + ' FAILED' : 'all passed') + ' (' + checks + ' checks)');
process.exit(fails ? 1 : 0);
