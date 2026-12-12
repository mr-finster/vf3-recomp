// Random: two whose ping was over either's limit name their match's room (avoid): kept apart a minute from the match's
// making (RANDOM_APART_MS), then matched again; a ticket taken while apart is free of it once the minute's up.
//   cd tools/lobby && node test/random-apart.test.mjs src/index.js   (the clock moved by hand: Date.now)
import { lobby, queued } from './standin.mjs';
const { worker, env } = await lobby(process.argv[2]);
const real = Date.now;
let ahead = 0;
Date.now = () => real() + ahead;
async function post(path, body, from) {
	const req = new Request('http://lobby' + path, { method: 'POST', body: JSON.stringify(body), headers: { 'cf-connecting-ip': from, 'x-test-country': 'JP' } });
	Object.defineProperty(req, 'cf', { value: { latitude: '35.6', longitude: '139.7' } });
	const r = await worker.fetch(req, env);
	return { status: r.status, body: await r.json() };
}
const V = 'vf4-online-30';
const mk = (name, n) => ({ game: 'vf4tuned', version: V, content: '0123456789abcdef', name, cands: ['203.0.113.' + n + ':7700'], relay: '', from: '198.51.100.' + n });
// a in first (its wait open), b in: matched at once, or both left
async function pair(a, b, a_extra = {}, b_extra = {}) {
	const ra = await post('/v1/random', { ...a, ...a_extra }, a.from);
	if (!ra.body.ticket) return { said: 'a: ' + JSON.stringify(ra.body) };
	const wait = post('/v1/random/wait', { ...a, ticket: ra.body.ticket }, a.from);
	await queued(env, ra.body.ticket);
	const rb = await post('/v1/random', { ...b, ...b_extra }, b.from);
	if (rb.body.role) { const wa = await wait; return { said: 'matched', code: wa.body.code || rb.body.code }; }
	await post('/v1/random/leave', { ...b, ticket: rb.body.ticket }, b.from);
	await post('/v1/random/leave', { ...a, ticket: ra.body.ticket }, a.from);   // (its wait left open: answered when its 20 s are up, nobody's)
	return { said: 'apart' };
}
let fails = 0;
function check(what, got, want) {
	const ok = got === want;
	if (!ok) fails++;
	console.log((ok ? 'ok   ' : 'FAIL ') + what + ': ' + got + (ok ? '' : ' (wanted ' + want + ')'));
}
const A = mk('AAA', 1), B = mk('BBB', 2), C = mk('CCC', 3);
const m1 = await pair(A, B);
const made = real();
const at = (s) => { ahead = made + s * 1000 - real(); };   // (the clock put s seconds after the match's making)
check('the two, the first time', m1.said, 'matched');
check('the room\'s code given', typeof m1.code === 'string' && m1.code.length > 0, true);
check('the same two again, neither naming a room (a match that ended, a disconnect)', (await pair(A, B)).said, 'matched');
check('the first in names the room: apart', (await pair(A, B, { avoid: [m1.code] })).said, 'apart');
check('the second in names it: apart', (await pair(A, B, {}, { avoid: [m1.code] })).said, 'apart');
at(50);
check('50 s after the match\'s making: apart still', (await pair(B, A, { avoid: [m1.code] })).said, 'apart');
{   // a ticket taken while apart: its wait open, the minute passes, the other in: matched
	const ra = await post('/v1/random', { ...A, avoid: [m1.code] }, A.from);
	const wait = post('/v1/random/wait', { ...A, ticket: ra.body.ticket }, A.from);
	await queued(env, ra.body.ticket);
	at(62);
	const rb = await post('/v1/random', { ...B, avoid: [m1.code] }, B.from);
	check('a ticket from while apart, the other in after the minute', rb.body.role ? 'matched' : 'apart', 'matched');
	if (!rb.body.role) { await post('/v1/random/leave', { ...B, ticket: rb.body.ticket }, B.from); await post('/v1/random/leave', { ...A, ticket: ra.body.ticket }, A.from); }
	await wait;
}
check('both naming it, the minute past', (await pair(A, B, { avoid: [m1.code] }, { avoid: [m1.code] })).said, 'matched');
// (last: a host's next random room has its code from before, so the pair that code names is this new one from here on)
check('one naming it and another player: matched', (await pair(A, C, { avoid: [m1.code] })).said, 'matched');
console.log(fails ? fails + ' FAILED' : 'all passed');
process.exit(fails ? 1 : 0);
