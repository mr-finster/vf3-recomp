// Max ping in a room (19 Dec, GodEater's: Online's max ping held in Quick match, not in a room): the creator's rule
// (rules.ping, ms). A new pair's games measure their ping once connected and, over it, say "far" in place of started:
// the newcomer back to the front of the line READY, the match void (why far), and the two not seated together again
// while both are there on the same addresses and the rule stands; the next READY member plays the one who stays.
// Fails on the code before it (far: an op it doesn't know; no ping among the rules or on the list).
//   cd tools/lobby && node test/room2-far.test.mjs src/index.js   (in npm test)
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
	return { name, ip, code: r.body.code || extra.code, mid: r.body.mid, mkey: r.body.mkey, owner_key: r.body.owner_key, state: r.body.state, status: 200 };
}
const act = async (m, op, extra = {}) => { const r = await call('POST', '/v2/room/' + op, { code: m.code, mid: m.mid, mkey: m.mkey, ...extra }, m.ip); if (r.body && r.body.state) m.state = r.body.state; return r; };
const alarm = async (code) => { if (obj(code)) await obj(code).alarm(); await settle(); };
function show(code) {
	const r = rec(code);
	if (!r) return 'GONE';
	const n = (mid) => (mid && r.members[mid] ? r.members[mid].who.name + (r.members[mid].away ? '*' : '') : '-');
	return `${r.t.phase} ${n(r.t.a)}/${n(r.t.b)} [${r.line.map(n).join(',')}] s${r.t.streak}` + (r.ready ? ' r:' + n(r.ready.mid) : '');
}
const said = (r) => r.status + (r.body && r.body.error ? ' ' + r.body.error : '');
const you_far = (m) => (m.state && m.state.you && m.state.you.far ? m.state.you.far : null);
const started = async (code, ...ms) => { for (const m of ms) await act(m, 'started', { n: rec(code).t.n }); };
const won = async (code, w, ...ms) => { const n = rec(code).t.n; for (const m of ms) await act(m, 'result', { winner: w, n }); };

{   // the rule kept, told and on the list; a pair over it: the newcomer to the line READY, not seated again; a third plays on
	const A = await member('/v2/room/create', 'AAA', { listed: true, rules: { ping: 150 } }), code = A.code;
	check('the rule kept with the room\'s others', [rec(code).rules.ping, A.state.room.rules.ping, rec(code).rules.stage], [150, 150, true]);
	const B = await member('/v2/room/enter', 'BBB', { code });
	check('the pair seated', show(code), 'CONNECTING AAA/BBB [] s0');
	const n1 = rec(code).t.n;
	check('far within the rule (150 of 150): refused, nothing changed', [said(await act(B, 'far', { n: n1, ms: 150 })), show(code)], ['200 not_now', 'CONNECTING AAA/BBB [] s0']);
	check('far for another match: stale', [said(await act(B, 'far', { n: n1 + 5, ms: 180 })), show(code)], ['200 stale', 'CONNECTING AAA/BBB [] s0']);
	check('far, 181.6 ms of 150: taken', said(await act(B, 'far', { n: n1, ms: 181.6 })), '200');
	const L = rec(code).t.last;
	check('... the match void for it, the newcomer named, at the front of the line READY (not AWAY)', [show(code), L.result, L.why, L.ms, L.limit, L.name, L.n], ['SOLO AAA/- [BBB] s0', 'void', 'far', 182, 150, 'BBB', n1]);
	check('... not a failure to connect: nothing counted', [rec(code).members[B.mid].connect_fails || 0, rec(code).pf || null, rec(code).bar || null, rec(code).t.hf || null], [0, null, null, null]);
	await act(A, 'poll'); await act(B, 'poll');
	check('... BBB told who and how far (you.far), AAA not', [you_far(B), you_far(A)], [{ name: 'AAA', ms: 182, limit: 150 }, null]);
	check('the holder\'s far for the same match, late: nothing more', [said(await act(A, 'far', { n: n1, ms: 190 })), show(code)], ['200 not_now', 'SOLO AAA/- [BBB] s0']);
	await act(B, 'away'); await act(B, 'ready');
	for (let i = 0; i < 3; i++) { advance(10000); await act(A, 'poll'); await act(B, 'poll'); await alarm(code); }
	check('AWAY and READY again, 30 s on: still not seated against AAA (no loop)', [show(code), rec(code).t.n], ['SOLO AAA/- [BBB] s0', n1]);
	const E = await member('/v2/room/enter', 'EEE', { code });
	check('a third member: seated against the holder, BBB passed over', show(code), 'CONNECTING AAA/EEE [BBB] s0');
	await started(code, A, E); await won(code, 'b', A, E);
	check('EEE won: BBB is next (not far from EEE), called', show(code), 'READY AAA/EEE [BBB] s1 r:BBB');
	await act(B, 'ready');
	check('... seated against EEE, AAA to the back', show(code), 'CONNECTING BBB/EEE [AAA] s1');
	await act(A, 'poll'); await act(B, 'poll');
	check('... nobody told far now (the two aren\'t next to each other)', [you_far(A), you_far(B)], [null, null]);
	await started(code, E, B); await won(code, 'a', E, B);
	check('BBB won: AAA, too far from BBB, passed over: BBB and EEE play on', show(code).replace(/ r:\w+/, ''), 'PLAYING BBB/EEE [AAA] s1');
	await act(A, 'poll');
	check('... AAA told (you.far names BBB)', you_far(A), { name: 'BBB', ms: 182, limit: 150 });
	const rows = (await call('GET', '/v1/online')).body.rooms || [];
	const mine = rows.find((x) => x.v === 2 && x.name !== undefined && x.ping);
	check('the list\'s row has the rule', mine ? mine.ping : 'no row with ping', 150);
}
{   // the holder's word sends the newcomer off too; the one left alone when the other goes takes the table
	const A = await member('/v2/room/create', 'HHH', { rules: { ping: 100 } }), code = A.code;
	const B = await member('/v2/room/enter', 'NNN', { code });
	await act(A, 'started', { n: rec(code).t.n });   // (the holder's game within its measure, the other's over: either's word)
	check('far said by the holder: the newcomer off the table all the same', [said(await act(A, 'far', { n: rec(code).t.n, ms: 130 })), show(code)], ['200', 'SOLO HHH/- [NNN] s0']);
	await act(A, 'leave');
	check('the holder leaves: the one in line takes the table', show(code), 'SOLO NNN/- [] s0');
	const Cc = await member('/v2/room/enter', 'CCC', { code });
	check('... and plays the next to enter', show(code), 'CONNECTING NNN/CCC [] s0');
	await started(code, B, Cc);
	check('far once the match is on (both said started): nothing', [said(await act(Cc, 'far', { n: rec(code).t.n, ms: 400 })), show(code)], ['200', 'PLAYING NNN/CCC [] s0']);
}
{   // no rule: far is nothing; a rule set later binds the next pair; raised: the pair too far tried again
	const A = await member('/v2/room/create', 'PPP', {}), code = A.code;
	const B = await member('/v2/room/enter', 'QQQ', { code });
	check('a room with no Max ping: far refused, the pair as it was', [rec(code).rules ? rec(code).rules.ping || 0 : 0, said(await act(B, 'far', { n: rec(code).t.n, ms: 300 })), show(code)], [0, '200 not_now', 'CONNECTING PPP/QQQ [] s0']);
	const set = await call('POST', '/v2/room/settings', { code, owner_key: A.owner_key, rules: { ping: 80 } }, A.ip);
	check('the creator sets it (the other rules as they were)', [set.status, rec(code).rules.ping, rec(code).rules.stage, rec(code).rules.max], [200, 80, true, 0]);
	check('far now: taken', [said(await act(B, 'far', { n: rec(code).t.n, ms: 95 })), show(code)], ['200', 'SOLO PPP/- [QQQ] s0']);
	const same = await call('POST', '/v2/room/settings', { code, owner_key: A.owner_key, rules: { ping: 80, stage: false } }, A.ip);
	check('another rule changed, Max ping the same: still apart', [same.status, show(code)], [200, 'SOLO PPP/- [QQQ] s0']);
	const up = await call('POST', '/v2/room/settings', { code, owner_key: A.owner_key, rules: { ping: 120 } }, A.ip);
	check('Max ping raised: the two seated again (measured again)', [up.status, show(code), (rec(code).far || []).length], [200, 'CONNECTING PPP/QQQ [] s0', 0]);
	for (const [given, want] of [[5000, 1000], [-20, 0], [149.6, 150], ['90', 0]]) {
		await call('POST', '/v2/room/settings', { code, owner_key: A.owner_key, rules: { ping: 0 } }, A.ip);
		await call('POST', '/v2/room/settings', { code, owner_key: A.owner_key, rules: { ping: given } }, A.ip);
		check('Max ping given as ' + JSON.stringify(given), rec(code).rules.ping, want);
	}
}
{   // let go when the one in line comes back on another network (not for a new port alone)
	const A = await member('/v2/room/create', 'XXX', { rules: { ping: 150 } }), code = A.code;
	const B = await member('/v2/room/enter', 'YYY', { code });
	await act(B, 'far', { n: rec(code).t.n, ms: 200 });
	check('apart', show(code), 'SOLO XXX/- [YYY] s0');
	const port = await call('POST', '/v2/room/enter', { ...me('YYY', { cands: [rec(code).members[B.mid].who.cands[0].replace(/:\d+$/, ':7799')] }), code, mid: B.mid, mkey: B.mkey }, B.ip);
	await alarm(code);
	check('YYY\'s link gathered again on the same network (a new port): still apart', [port.status, show(code)], [200, 'SOLO XXX/- [YYY] s0']);
	const again = await call('POST', '/v2/room/enter', { ...me('YYY', { cands: ['203.0.113.251:7701'] }), code, mid: B.mid, mkey: B.mkey }, B.ip);
	await alarm(code);
	check('YYY on another network: measured again (seated)', [again.status, show(code), (rec(code).far || []).length], [200, 'CONNECTING XXX/YYY [] s0', 0]);
}
{   // a member gone: its pairs forgotten; many pairs: the oldest forgotten
	const A = await member('/v2/room/create', 'MMM', { rules: { ping: 150 } }), code = A.code;
	const B = await member('/v2/room/enter', 'OOO', { code });
	await act(B, 'far', { n: rec(code).t.n, ms: 200 });
	await act(B, 'leave'); await alarm(code);
	check('the one too far left: no pair kept', [(rec(code).far || []).length, show(code)], [0, 'SOLO MMM/- [] s0']);
}
{   // on a socket, as the games say it (19 Dec: the socket's message lost its ms, every far refused "not_now")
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
	const A = await member('/v2/room/create', 'SSS', { rules: { ping: 100 } }), code = A.code;
	const B = await member('/v2/room/enter', 'TTT', { code });
	check('sockets for the two', [await socket_for(A), await socket_for(B)], [101, 101]);
	const n1 = rec(code).t.n;
	A.said.length = 0;
	A.ws.send(JSON.stringify({ op: 'far', n: n1, ms: 99 })); await settle();
	check('far on a socket within the rule: refused, said so', [show(code), A.said.filter((d) => d.error).map((d) => d.error + ' ' + d.op)], ['CONNECTING SSS/TTT [] s0', ['not_now far']]);
	A.said.length = 0;
	A.ws.send(JSON.stringify({ op: 'far', n: n1, ms: 142 })); await settle();
	const L = rec(code).t.last;
	check('far on a socket, 142 ms of 100, the holder\'s: taken, the newcomer back in the line', [show(code), L.why, L.ms, L.limit, L.name, A.said.filter((d) => d.error).length], ['SOLO SSS/- [TTT] s0', 'far', 142, 100, 'TTT', 0]);
	B.ws.send(JSON.stringify({ op: 'poll' })); await settle();
	check('... the newcomer told on its socket', you_far(B), { name: 'SSS', ms: 142, limit: 100 });
}
{   // the one passed over isn't READY in anyone's line: the two at the table play on, no game waiting for them (19 Dec, the review)
	const line_of = (m) => (m.state.line || []).map((w) => w.name + (w.ready ? ' READY' : ' not') + (w.far ? ' far' : ''));
	const A = await member('/v2/room/create', 'FA1', { rules: { ping: 100 } }), code = A.code;
	const Cc = await member('/v2/room/enter', 'FC1', { code });
	await act(Cc, 'far', { n: rec(code).t.n, ms: 140 });
	const B = await member('/v2/room/enter', 'FB1', { code });
	check('one too far in the line, a third seated', show(code), 'CONNECTING FA1/FB1 [FC1] s0');
	await act(A, 'poll'); await act(B, 'poll'); await act(Cc, 'poll');
	check('... in the line as each sees it: not READY, far (its own READY as it was)', [line_of(A), line_of(B), line_of(Cc), Cc.state.you.ready], [['FC1 not far'], ['FC1 not far'], ['FC1 not far'], true]);
	await started(code, A, B); await won(code, 'a', A, B);
	check('the holder wins: the two play on', show(code), 'PLAYING FA1/FB1 [FC1] s1');
	await act(A, 'poll'); await act(B, 'poll');
	check('... nobody READY in the line for their games (no Start held back for FC1)', [line_of(A), line_of(B), A.state.ready, B.state.ready], [['FC1 not far'], ['FC1 not far'], null, null]);
	await started(code, A, B); await won(code, 'b', A, B);
	check('the other wins: FC1, not far from them, is next', show(code), 'READY FA1/FB1 [FC1] s1 r:FC1');
	await act(A, 'poll'); await act(B, 'poll');
	check('... READY in the line again, not far', [line_of(A), line_of(B)], [['FC1 READY'], ['FC1 READY']]);
}
{   // the one at the table too far from everyone READY in line, two of them able to play each other: the table is theirs (19 Dec, the review)
	const H = await member('/v2/room/create', 'HH2', { rules: { ping: 100 } }), code = H.code;
	const X = await member('/v2/room/enter', 'XX2', { code });
	await act(X, 'far', { n: rec(code).t.n, ms: 150 });
	check('one in line, too far: the one at the table stays (two only)', show(code), 'SOLO HH2/- [XX2] s0');
	const Y = await member('/v2/room/enter', 'YY2', { code });
	check('a second: seated against the one at the table', show(code), 'CONNECTING HH2/YY2 [XX2] s0');
	const n2 = rec(code).t.n;
	check('too far as well (the holder\'s word)', said(await act(H, 'far', { n: n2, ms: 140 })), '200');
	const L = rec(code).t.last;
	check('... the two in line take the table, the one who was at it to the front of the line, READY', [show(code), rec(code).members[H.mid].away], ['CONNECTING YY2/XX2 [HH2] s0', false]);
	check('... the no-match names the one who waits now', [L.why, L.n, L.ms, L.limit, L.name], ['far', n2, 140, 100, 'HH2']);
	await act(H, 'poll'); await act(X, 'poll'); await act(Y, 'poll');
	check('... HH2 told who (the new holder), the two at the table not', [you_far(H), you_far(X), you_far(Y)], [{ name: 'YY2', ms: 140, limit: 100 }, null, null]);
	check('... HH2 not READY for their games', (Y.state.line || []).map((w) => w.name + (w.ready ? ' READY' : ' not') + (w.far ? ' far' : '')), ['HH2 not far']);
	await started(code, Y, X); await won(code, 'b', Y, X);
	check('XX2 wins: HH2 too far from XX2, the two play on', show(code), 'PLAYING YY2/XX2 [HH2] s1');
	await act(Y, 'leave'); await alarm(code);
	check('YY2 leaves: XX2 at the table, HH2 in line, nothing seated', show(code), 'SOLO -/XX2 [HH2] s1');
	const Z = await member('/v2/room/enter', 'ZZ2', { code });
	check('a newcomer plays the one at the table', show(code), 'CONNECTING ZZ2/XX2 [HH2] s1'.replace('ZZ2/XX2', rec(code).t.a === Z.mid ? 'ZZ2/XX2' : 'XX2/ZZ2'));
}
{   // ... not when the two in line are too far from each other, or one of them is AWAY
	const H = await member('/v2/room/create', 'HH3', { rules: { ping: 100 } }), code = H.code;
	const X = await member('/v2/room/enter', 'XX3', { code });
	await act(X, 'far', { n: rec(code).t.n, ms: 150 });
	await act(X, 'away');
	const Y = await member('/v2/room/enter', 'YY3', { code });
	await act(Y, 'far', { n: rec(code).t.n, ms: 150 });
	check('the other in line AWAY: the one at the table stays', show(code), 'SOLO HH3/- [YY3,XX3*] s0');
	// (the second review, 19 Dec: two both come from the line each took the other for the one who stays, and neither game
	// was pressed in. The table changes hands only as a no-match's next step, its newcomer the one who stays)
	await act(X, 'ready');
	check('READY again: two both from the line are NOT seated together (their games would wait on each other)', show(code), 'SOLO HH3/- [YY3,XX3] s0');
	const n3 = rec(code).t.n;
	for (let i = 0; i < 3; i++) { advance(10000); await act(H, 'poll'); await act(X, 'poll'); await act(Y, 'poll'); await alarm(code); }
	check('... 30 s on: as it was (no loop)', [show(code), rec(code).t.n], ['SOLO HH3/- [YY3,XX3] s0', n3]);
	// one more enters, is measured against the one at the table and turned away: THEN the table changes hands, to it and the first it can play
	const Z = await member('/v2/room/enter', 'ZZ3', { code });
	check('one more enters: seated against the one at the table', show(code), 'CONNECTING HH3/ZZ3 [YY3,XX3] s0');
	await act(Z, 'far', { n: rec(code).t.n, ms: 150 });
	check('... turned away too: the table is its and the first in line it can play, the one who was there to the front of the line', show(code), 'CONNECTING ZZ3/YY3 [HH3,XX3] s0');
	await act(Y, 'far', { n: rec(code).t.n, ms: 150 });
	check('... those two too far as well: the one who stays (the newcomer before) and the next it can play', show(code), 'CONNECTING ZZ3/XX3 [YY3,HH3] s0');
	await act(X, 'far', { n: rec(code).t.n, ms: 150 });
	check('... and those: the one sent off and the next it can play (never measured against each other)', show(code), 'CONNECTING XX3/YY3 [ZZ3,HH3] s0');
	await act(Y, 'far', { n: rec(code).t.n, ms: 150 });
	check('... everyone too far from everyone: the one who stays keeps the table, the rest wait', show(code), 'SOLO XX3/- [YY3,ZZ3,HH3] s0');
	const n4 = rec(code).t.n;
	for (let i = 0; i < 3; i++) { advance(10000); await act(H, 'poll'); await act(X, 'poll'); await act(Y, 'poll'); await act(Z, 'poll'); await alarm(code); }
	check('... 30 s on: as it was (no loop)', [show(code), rec(code).t.n], ['SOLO XX3/- [YY3,ZZ3,HH3] s0', n4]);
}
{   // the table isn't lost to a bar: one READY in line only kept apart a while from the one at the table, another too far
	const H = await member('/v2/room/create', 'HH4', { rules: { ping: 100 } }), code = H.code;
	const X = await member('/v2/room/enter', 'XX4', { code });
	for (let i = 0; i < 2; i++) {   // (the same two, a seat that never starts, twice: kept apart a while)
		await act(H, 'connecting', { n: rec(code).t.n });
		advance(26000); await alarm(code);
		await act(X, 'ready');
	}
	check('the two kept apart a while (the bar), the one barred READY in line', [show(code), !!rec(code).bar], ['SOLO HH4/- [XX4] s0', true]);
	const Z = await member('/v2/room/enter', 'ZZ4', { code });
	check('one more enters: seated against the one at the table (the barred one passed over)', show(code), 'CONNECTING HH4/ZZ4 [XX4] s0');
	await act(Z, 'far', { n: rec(code).t.n, ms: 150 });
	check('... too far: back in the line, the one at the table keeps it (the other there is only kept apart a while)', show(code), 'SOLO HH4/- [ZZ4,XX4] s0');
}

{   // a play-on's loser made way (out) for one READY in line who is too far from the winner: the two play on, and one who enters mid-match waits
	const B = await member('/v2/room/create', 'BB5', { rules: { ping: 100 } }), code = B.code;
	const C5 = await member('/v2/room/enter', 'CC5', { code });
	await act(C5, 'far', { n: rec(code).t.n, ms: 150 });   // (CC5 too far from BB5 only)
	await act(C5, 'away');
	const A = await member('/v2/room/enter', 'AA5', { code });
	await started(code, B, A); await won(code, 'b', B, A);
	check('AA5 wins, nobody READY: the two play on', show(code), 'PLAYING BB5/AA5 [CC5*] s1');
	await started(code, B, A);
	await act(C5, 'ready');
	const n1 = rec(code).t.n;
	check('CC5 READY mid-match: waits', show(code), 'PLAYING BB5/AA5 [CC5] s1');
	await won(code, 'a', B, A);
	check('BB5 wins, the one in line too far from it: the two play on', [show(code), rec(code).t.n], ['PLAYING BB5/AA5 [CC5] s1', n1 + 1]);
	await act(A, 'out', { out: n1 });   // (the loser's game saw CC5 READY as the match ended, and made way)
	await started(code, B, A);
	await member('/v2/room/enter', 'DD5', { code });
	advance(5000); await act(A, 'poll'); await act(B, 'poll'); await alarm(code);
	check('one enters mid-match: the two play it through (the loser not unseated), the newcomer waits', show(code), 'PLAYING BB5/AA5 [CC5,DD5] s1');
}


console.log(`\nroom2-far: ${checks - fails} of ${checks} checks passed`);
Date.now = real_now;
process.exit(fails ? 1 : 0);
