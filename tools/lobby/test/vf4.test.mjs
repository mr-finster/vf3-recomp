// VF4 Recomp's five sets (vf4, vf4cart, vf4evo, vf4evoct, vf4tuned) on the lobby: each a game of its own, its players
// meeting only the same set on the same version (vf4-online-26), in Quick match, a room by code and a Rooms 2 room;
// never a VF1-VF3 player, nor another VF4 set, nor an older VF4 version. In /v1/online each set counted under its own
// key (an older version's player as "older"), its listed rooms with its game; VF1-VF3's counts as they were.
//   cd tools/lobby && npm test   (node test/vf4.test.mjs src/index.js)
import { lobby, settle, queued } from './standin.mjs';
const { worker, env } = await lobby(process.argv[2]);
env.SWITCH_ROOMS2 = 'on';
env.ROOMS2_MIN_BUILD = '6';   // (as live: every game's Rooms 2 needs build 6 unless its own is set)
let fails = 0;
function check(what, got, want) {
	const ok = JSON.stringify(got) === JSON.stringify(want);
	if (!ok) fails++;
	console.log((ok ? 'ok   ' : 'FAIL ') + what + ': ' + JSON.stringify(got) + (ok ? '' : ' (wanted ' + JSON.stringify(want) + ')'));
}
async function call(method, path, body, from = '198.51.100.1') {
	const init = { method, headers: { 'cf-connecting-ip': from, 'x-test-country': 'JP' } };
	if (body !== undefined) init.body = JSON.stringify(body);
	const req = new Request('http://lobby' + path, init);
	Object.defineProperty(req, 'cf', { value: { latitude: '35.7', longitude: '139.7', continent: 'AS' } });
	const r = await worker.fetch(req, env);
	const type = r.headers.get('content-type') || '';
	return { status: r.status, body: type.includes('json') ? await r.json() : null };
}
const online = async () => { await settle(); return (await call('GET', '/v1/online')).body; };
const C = '0123456789abcdef', V4 = 'vf4-online-26', V3 = 'v0.1.7-online-preview+host1';
let ip = 1;
const addr = () => '198.51.' + (100 + (ip >> 8)) + '.' + (ip++ & 255);
// a VF4 player as its game sends itself: its set as the game, its NET_VERSION as the version (no pool needed)
const vf4 = (name, game = 'vf4', extra = {}) => ({ game, version: V4, content: C, name, cands: ['203.0.113.9:7700'], relay: '', from: addr(), ...extra });
const vf3 = (name, extra = {}) => ({ game: 'vf3', version: V3, content: C, name, cands: ['203.0.113.7:7700'], relay: '', pool: V3, accepts: ['stage', 'dural3', 'dural2'], from: addr(), ...extra });
const SETS = ['vf4', 'vf4cart', 'vf4evo', 'vf4evoct', 'vf4tuned'];

// ---- Quick match: a VF4 searcher meets only the same set on the same version ----
const a = vf4('Q4A');
const ra = await call('POST', '/v1/random', a, a.from);
check('Quick match: a VF4 searcher waits', [ra.status, typeof ra.body.ticket, ra.body.role], [200, 'string', undefined]);
const wait = call('POST', '/v1/random/wait', { ...a, ticket: ra.body.ticket }, a.from);
await queued(env, ra.body.ticket);
const others = [vf4('Q4EVO', 'vf4evo'), vf4('Q4TUNED', 'vf4tuned'), vf4('Q4OLD', 'vf4', { version: 'vf4-online-6' }), vf3('Q3'), vf3('Q3TB', { game: 'vf3tb' })];
const theirs = [];
for (const p of others) theirs.push(await call('POST', '/v1/random', p, p.from));
check('Quick match: another VF4 set, an older VF4 version, VF3 and Team Battle: none of them matched with it (each waits)',
	theirs.map((r) => [r.status, typeof r.body.ticket, r.body.role]), others.map(() => [200, 'string', undefined]));
const b = vf4('Q4B');
const rb = await call('POST', '/v1/random', b, b.from);
const wa = (await wait).body;
check('Quick match: the same set and version: matched, on vf4-online-26', [rb.body.role !== undefined, wa.role !== undefined, rb.body.role !== wa.role, rb.body.as || wa.as], [true, true, true, V4]);
check('Quick match: each told the other\'s name', [rb.body.name, wa.name], ['Q4A', 'Q4B']);
// (each set has its own queue: two Evolution players meet each other)
{
	const e1 = vf4('E1', 'vf4evo'), e2 = vf4('E2', 'vf4evo');
	const r1 = await call('POST', '/v1/random', e1, e1.from);
	const w1 = call('POST', '/v1/random/wait', { ...e1, ticket: r1.body.ticket }, e1.from);
	await queued(env, r1.body.ticket);
	const r2 = await call('POST', '/v1/random', e2, e2.from);
	check('Quick match: another set\'s players meet each other (vf4evo with vf4evo)', [r2.body.role !== undefined, (await w1).body.role !== undefined, r2.body.as], [true, true, V4]);
}

// ---- a room by code (/v1/host, /v1/join): the same set and version only ----
const h4 = vf4('H4', 'vf4', { watchable: true });
const h = (await call('POST', '/v1/host', { ...h4, listed: true }, h4.from)).body;
check('Room by code: a VF4 room opened, watchable', [typeof h.code, typeof h.wid], ['string', 'string']);
const joins = [];
for (const p of [vf4('J4EVO', 'vf4evo'), vf4('J4CART', 'vf4cart'), vf3('J3'), vf4('J4OLD', 'vf4', { version: 'vf4-online-6' }), vf4('J4ROM', 'vf4', { content: 'fedcba9876543210' })])
	joins.push((await call('POST', '/v1/join', { ...p, code: h.code }, p.from)));
check('Room by code: another set, VF3, an older VF4 version, another ROM: refused', joins.map((r) => [r.status, r.body.error]), [[412, 'game'], [412, 'game'], [412, 'game'], [412, 'version'], [412, 'rom']]);
{
	const h3p = vf3('H3');
	const h3 = (await call('POST', '/v1/host', h3p, h3p.from)).body;
	const j = vf4('J4TO3');
	check('Room by code: a VF4 player into a VF3 room: refused', [await call('POST', '/v1/join', { ...j, code: h3.code }, j.from)].map((r) => [r.status, r.body.error]), [[412, 'game']]);
	const j3 = vf3('J3OK');
	check('Room by code: VF3 into VF3 as before', (await call('POST', '/v1/join', { ...j3, code: h3.code }, j3.from)).status, 200);
}
const listed = vf4('L4', 'vf4tuned');
await call('POST', '/v1/host', { ...listed, listed: true }, listed.from);
{
	const d = await online();
	const rows = (d.rooms || []).filter((r) => r.state === 'waiting').map((r) => [r.game, r.p1 && r.p1.name]).sort();
	check('The rooms list: VF4\'s listed rooms under their own set', rows.filter(([g]) => g.startsWith('vf4')), [['vf4', 'H4'], ['vf4tuned', 'L4']]);
}
const g4 = vf4('G4');
const j = await call('POST', '/v1/join', { ...g4, code: h.code }, g4.from);
check('Room by code: the same set and version: in', [j.status, typeof j.body.token, j.body.as], [200, 'string', V4]);

// ---- Rooms 2: the same set and version only; the build check as VF1-VF3's ----
{
	const c = vf4('R4NOB', 'vf4evoct');
	check('Rooms 2: a VF4 build that sends no build number, ROOMS2_MIN_BUILD 6: told to update', [await call('POST', '/v2/room/create', c, c.from)].map((r) => [r.status, r.body.error, r.body.update]), [[412, 'version', true]]);
	env.ROOMS2_MIN_BUILD_VF4 = '0';
	const c2 = vf4('R4NOB2', 'vf4evoct');
	check('Rooms 2: ROOMS2_MIN_BUILD_VF4 0: VF4\'s builds without a number let in, every set of it', (await call('POST', '/v2/room/create', c2, c2.from)).status, 200);
	const c3 = vf3('R3NOB');
	check('Rooms 2: ... and VF3 still held to ROOMS2_MIN_BUILD', (await call('POST', '/v2/room/create', c3, c3.from)).status, 412);
	delete env.ROOMS2_MIN_BUILD_VF4;
}
const r4p = vf4('R4', 'vf4', { rb: 6 });
const r4 = (await call('POST', '/v2/room/create', { ...r4p, listed: true, room: 'VF4 ROOM' }, r4p.from)).body;
check('Rooms 2: a VF4 room made (build 6)', typeof r4.code, 'string');
const enters = [];
for (const p of [vf4('E4EVO', 'vf4evo', { rb: 6 }), vf3('E3', { rb: 6 }), vf4('E4OLD', 'vf4', { rb: 6, version: 'vf4-online-6' })])
	enters.push(await call('POST', '/v2/room/enter', { ...p, code: r4.code }, p.from));
check('Rooms 2: another set, VF3, an older VF4 version: refused', enters.map((r) => [r.status, r.body.error]), [[412, 'game'], [412, 'game'], [412, 'version']]);
const e4 = vf4('E4', 'vf4', { rb: 6 });
check('Rooms 2: the same set and version: in', (await call('POST', '/v2/room/enter', { ...e4, code: r4.code }, e4.from)).status, 200);

// ---- /v1/online: each set its own count; VF1-VF3's keys as they were ----
{
	const d = await online();
	const total = Object.fromEntries(Object.entries(d.games).map(([g, c]) => [g, c.total]));
	check('/v1/online: every game\'s key, VF1-VF3\'s then VF4\'s five', Object.keys(d.games), ['vf1', 'vf2', 'vf3', 'vf3tb', ...SETS]);
	// vf4: Q4A and Q4B (their match), Q4OLD searching, H4 and G4 (their room's match), R4 (its Rooms 2 room's creator,
	// hosting; E4 just entered, off the table, not told yet) = 6; vf4evo: Q4EVO searching, E1 and E2
	// (their match) = 3; vf4evoct: R4NOB2's room; vf4tuned: Q4TUNED searching, L4 hosting
	check('/v1/online: each VF4 set\'s players under its own key', SETS.map((g) => total[g]), [6, 0, 3, 1, 2]);
	check('/v1/online: an older VF4 version counted as older, under its set', SETS.map((g) => d.games[g].older), [1, 0, 0, 0, 0]);
	// vf3: Q3 searching, H3 and J3OK in their match = 3 (J3's and E3's refusals never counted); vf3tb: Q3TB searching
	check('/v1/online: VF1-VF3 counted as ever, none of VF4\'s players among them', ['vf1', 'vf2', 'vf3', 'vf3tb'].map((g) => total[g]), [0, 0, 3, 1]);
	check('/v1/online: every count\'s parts add up', Object.values(d.games).every((c) => c.searching + c.random + c.hosting + c.queued + c.room === c.total), true);
	const r2 = (d.rooms || []).filter((r) => r.v === 2).map((r) => [r.game, r.name]);
	check('/v1/online: the VF4 Rooms 2 room listed under its set', r2, [['vf4', 'VF4 ROOM']]);
	// ("N online" by Quick match: the set's own total)
	const counts = [];
	for (const g of SETS) { const p = vf4('ASK', g); counts.push((await call('POST', '/v1/random/count', p, p.from)).body.players); }
	check('"N online": each VF4 set\'s own', counts, SETS.map((g) => total[g]));
}
// (10 Dec: the next VF4 version, vf4-online-27, current with 26 while players move over: its listed Rooms 2 room
// on the list, not marked older, its player not counted as older (the online page hides an older version's rooms))
{
	const n = vf4('N27', 'vf4cart', { rb: 6, version: 'vf4-online-27' });
	const r = (await call('POST', '/v2/room/create', { ...n, listed: true, room: 'NEW ROOM' }, n.from)).body;
	check('vf4-online-27: a Rooms 2 room made', typeof r.code, 'string');
	const d = await online();
	const row = (d.rooms || []).find((x) => x.v === 2 && x.name === 'NEW ROOM');
	check('vf4-online-27: its listed room on the list, not older', [!!row, row && row.older], [true, false]);
	check('vf4-online-27: its player counted as current', [d.games.vf4cart.total, d.games.vf4cart.older], [1, 0]);
}
// (vf4-online-28 likewise: its listed room current; and its players meet only each other, never a 27's, whose matches
// can't play together)
{
	const before = (await online()).games.vf4evo;
	const n = vf4('N28', 'vf4evo', { rb: 7, version: 'vf4-online-28' });
	const r = (await call('POST', '/v2/room/create', { ...n, listed: true, room: 'NEWER ROOM' }, n.from)).body;
	check('vf4-online-28: a Rooms 2 room made', typeof r.code, 'string');
	const d = await online();
	const row = (d.rooms || []).find((x) => x.v === 2 && x.name === 'NEWER ROOM');
	check('vf4-online-28: its listed room on the list, not older', [!!row, row && row.older], [true, false]);
	check('vf4-online-28: its player counted as current', [d.games.vf4evo.total - before.total, d.games.vf4evo.older], [1, 0]);
	const a = vf4('Q28', 'vf4tuned', { rb: 8, version: 'vf4-online-28' }), b = vf4('Q27', 'vf4tuned', { rb: 9, version: 'vf4-online-27' });
	const ra = (await call('POST', '/v1/random', a, a.from)).body, rb2 = (await call('POST', '/v1/random', b, b.from)).body;
	check('Quick match: a 28 and a 27 not matched (each waits)', [typeof ra.ticket, ra.role, typeof rb2.ticket, rb2.role], ['string', undefined, 'string', undefined]);
}
// (vf4-online-29 likewise, rc2's: its listed room current, its players meeting only each other, never a 28's)
{
	const before = (await online()).games.vf4tuned;
	const n = vf4('N29', 'vf4tuned', { rb: 10, version: 'vf4-online-29' });
	const r = (await call('POST', '/v2/room/create', { ...n, listed: true, room: 'RC2 ROOM' }, n.from)).body;
	check('vf4-online-29: a Rooms 2 room made', typeof r.code, 'string');
	const d = await online();
	const row = (d.rooms || []).find((x) => x.v === 2 && x.name === 'RC2 ROOM');
	check('vf4-online-29: its listed room on the list, not older', [!!row, row && row.older], [true, false]);
	check('vf4-online-29: its player counted as current', [d.games.vf4tuned.total - before.total, d.games.vf4tuned.older], [1, 0]);
	const a = vf4('Q29', 'vf4tuned', { rb: 11, version: 'vf4-online-29' }), b = vf4('Q28B', 'vf4tuned', { rb: 12, version: 'vf4-online-28' });
	const ra = (await call('POST', '/v1/random', a, a.from)).body, rb2 = (await call('POST', '/v1/random', b, b.from)).body;
	check('Quick match: a 29 and a 28 not matched (each waits)', [typeof ra.ticket, ra.role, typeof rb2.ticket, rb2.role], ['string', undefined, 'string', undefined]);
}
// (none of it a game the lobby doesn't know: a VF4 version's name with another set's spelling is refused, as any)
{
	const p = vf4('BAD', 'vf4final');
	check('An unknown set: refused as any unknown game', (await call('POST', '/v1/random', p, p.from)).status, 400);
}
console.log(fails ? fails + ' FAILED' : 'all passed');
process.exit(fails ? 1 : 0);
