// fntest: functions/api/online.js against a stand-in lobby (fetch and the edge cache replaced): what it passes on,
// and how it asks: given 4 s, its last answer kept up to 2 min while the lobby fails, a failure remembered 5 s.
//   node tools/online/fntest.mjs
import { fileURLToPath } from "node:url";

let lobby = { mode: "ok", body: null, fetches: 0, delay: 0 };
const store = new Map();
globalThis.caches = { default: {
	match: async (k) => { const e = store.get(k.url); return e ? new Response(e) : undefined; },
	put: async (k, r) => { store.set(k.url, await r.text()); },
} };
globalThis.fetch = (url, init) => {
	lobby.fetches++;
	return new Promise((ok, no) => {
		const signal = init && init.signal;
		if (signal) signal.addEventListener("abort", () => no(signal.reason));
		if (lobby.mode === "hang") return;
		if (lobby.mode === "down") return setTimeout(() => no(new TypeError("fetch failed: lobby.example.com")), 1);
		setTimeout(() => ok(lobby.mode === "500" ? new Response("error at lobby.example.com", { status: 500 }) : new Response(JSON.stringify(lobby.body()), { status: 200 })), lobby.delay);
	});
};
const now_s = () => Math.floor(Date.now() / 1000);
const room = (state, extra) => ({ game: "vf3", state, name: "KOREA FINALS", code: "ABCDEF", p1: { name: "HOST", country: "KR" }, ...(state === "playing" ? { watch: "GHJKMN", p2: { name: "GUEST", country: "JP" }, score: [1, 0] } : {}), ...extra });
const answer = (extra) => () => ({ updated: now_s(), games: { vf3: { total: 3, queued: 1, watching: 5 } }, countries: { KR: 2 }, rooms: [room("waiting"), room("playing", { code: "PQRSTU" })], features: { rooms: true, watch: true }, ...extra });

let bad = 0, n = 0;
const check = (ok, what, got) => { n++; if (!ok) bad++; console.log((ok ? "ok   " : "FAIL ") + what + (got !== undefined ? ": " + JSON.stringify(got) : "")); };
// (a new copy of the function: its memory and the cache emptied)
const fresh_copy = async () => { store.clear(); return import(fileURLToPath(new URL("functions/api/online.js", import.meta.url)) + "?" + Math.random()); };
let f = null;
const run = async (continent) => {
	const request = new Request("https://vf-online.example/api/online");
	Object.defineProperty(request, "cf", { value: continent ? { continent } : {} });
	const r = await Promise.race([f.onRequestGet({ request, env: { LOBBY_URL: "https://lobby.example.com" }, waitUntil: (p) => p }),
		new Promise((ok) => setTimeout(() => ok(new Response("still waiting at 8 s", { status: 599 })), 8000))]);
	const text = await r.text();
	let json = null;
	try { json = JSON.parse(text); } catch (e) {}
	return { status: r.status, cc: r.headers.get("cache-control"), text, json };
};
const reset = async (mode, body) => { f = await fresh_copy(); lobby = { mode, body: body || answer(), fetches: 0, delay: 0 }; };

const alive = setInterval(() => {}, 1000);   // (AbortSignal.timeout's timer keeps no Node process up by itself)

// what's passed on
await reset("ok");
let r = await run("EU");
check(r.status === 200 && r.json.rooms.length === 2, "rooms and a match passed on", r.json && r.json.rooms.length);
check(r.json.games.vf3.total === 3 && r.json.games.vf3.queued === 1 && r.json.games.vf3.watching === 5 && r.json.games.vf1.total === 0 && r.json.games.vf1.watching === 0, "the counts passed on: players (a room's line among them), watchers apart", r.json.games.vf3);
check(r.json.you === "EU" && /^private/.test(r.cc), "the viewer's own answer (with you) kept private", r.cc);
check(!/workers\.dev/.test(r.text), "nothing of the lobby's address");
r = await run("");
check(/^public/.test(r.cc) && !("you" in r.json), "without a continent, public", r.cc);
await reset("ok", answer({ features: undefined }));
r = await run();
check(r.json.features.rooms === false && !("rooms" in r.json), "no features (an older lobby): rooms off", r.json.features);
await reset("ok", answer({ features: { watch: true } }));
r = await run();
check(r.json.features.rooms === false && !("rooms" in r.json), "features without rooms: true: rooms off", r.json.features);
await reset("ok", answer({ features: { rooms: true, watch: false } }));
r = await run();
check(r.json.features.watch === false && r.json.rooms.length === 1 && r.json.rooms[0].state === "waiting", "watching off: open rooms only", r.json.rooms.map((x) => x.state));
await reset("ok", answer({ updated: now_s() + 86400 * 365 }));
r = await run();
check(r.json.updated <= now_s(), "a time from the future taken as now", r.json.updated - now_s());

// Rooms 2 rows (v: 2): the table's two, streak, line, room2's codes; every field checked, hostile ones dropped
const r2 = (extra) => ({ v: 2, game: "vf3", state: "playing", name: "WINNER STAYS", locked: false, region: "EU", since: 120, older: false, table: [{ name: "AKIRA", country: "JP" }, { name: "LAU", country: "CN" }],
	streak: 3, line: 2, ready: 1, phase: "PLAYING", watchers: 4, score: [1, 0], round: 2, room2: { code: "QRS2TU", watch: "VWXY34" }, ...extra });
const r2s = (list, f) => answer({ rooms: list, ...(f ? { features: f } : {}) });
await reset("ok", r2s([r2(), r2({ state: "waiting", table: [{ name: "JACKY", country: "US" }, null], streak: 0, line: 0, phase: "SOLO", watchers: 0, score: undefined, round: undefined, room2: { code: "ABC234" } }), room("waiting")]));
r = await run();
let got = r.json.rooms;
check(got.length === 3 && got[0].v === 2 && got[1].v === 2 && !("v" in got[2]), "Rooms 2 rows passed on beside the others", got.map((x) => x.v || 1));
check(JSON.stringify(got[0]) === JSON.stringify({ v: 2, game: "vf3", state: "playing", name: "WINNER STAYS", locked: false, region: "EU", since: 120, older: false, table: [{ name: "AKIRA", country: "JP" }, { name: "LAU", country: "CN" }],
	streak: 3, line: 2, ready: 1, phase: "PLAYING", watchers: 4, score: [1, 0], round: 2, room2: { code: "QRS2TU", watch: "VWXY34" } }), "a playing Rooms 2 room written out field by field", got[0]);
check(got[1].state === "waiting" && got[1].table[1] === null && got[1].room2.code === "ABC234" && !("watch" in got[1].room2) && !("score" in got[1]), "a waiting one: an empty seat null, no watch code, no score", got[1]);
check(!("p1" in got[0]) && !("code" in got[0]) && !("watch" in got[0]), "no p1, code or watch of a Rooms 2 row's own", Object.keys(got[0]));
// (hostile fields)
await reset("ok", r2s([r2({ name: "<script>", region: "XX", since: -5, streak: 12345, line: 500, ready: "9", phase: "<b>", watchers: 1.5, score: [1e6, -1], round: 1000, extra: "lobby.example.com",
	table: [{ name: "AKIRA<img>", country: "jp" }, { name: "LAU", country: "CN", ip: "10.0.0.1" }], room2: { code: "QRS2TU", watch: "OIL000", host: "lobby.example.com" } })]));
r = await run();
got = r.json.rooms[0];
check(got && got.name === "" && got.region === "" && got.since === 0 && got.streak === 9999 && got.line === 99 && got.ready === 0 && got.phase === "" && got.watchers === 0, "hostile fields: name, region, numbers, phase cleaned", got);
check(got && got.state === "waiting" && got.table[0] === null && JSON.stringify(got.table[1]) === '{"name":"LAU","country":"CN"}' && !("score" in got) && !("round" in got), "a bad name's seat empty: no match without two, no score", got && got.table);
check(got && JSON.stringify(got.room2) === '{"code":"QRS2TU"}' && !/lobby\.example|10\.0\.0/.test(r.text), "a bad watch code dropped, nothing else of the lobby's passed on", got && got.room2);
await reset("ok", r2s([r2({ room2: { code: "abc234" } }), r2({ room2: undefined }), r2({ table: [null, null] }), r2({ table: "AKIRA" }), r2({ state: "open" }), r2({ game: "vf5" })]));
r = await run();
check(r.json.rooms.length === 0, "no code (not locked), no one at the table, a bad state or game: not listed", r.json.rooms);
await reset("ok", r2s([r2({ game: "vf4tuned" }), r2({ game: "vf4cart", room2: { code: "MNB8WQ" } })]));
r = await run();
check(r.json.rooms.length === 2 && r.json.rooms[0].game === "vf4tuned" && r.json.rooms[1].game === "vf4cart", "VF4 Recomp's sets: listed, each as its own", r.json.rooms.map((x) => x.game));
// (locked: listed with no code, none of its codes passed on even if the lobby sent them)
await reset("ok", r2s([r2({ locked: true, room2: { code: "QRS2TU", watch: "VWXY34" } }), r2({ locked: true, room2: undefined, state: "waiting", score: undefined })]));
r = await run();
got = r.json.rooms;
check(got.length === 2 && got.every((x) => x.locked === true && !("room2" in x)), "locked Rooms 2 rooms: listed, no code, no watch code", got.map((x) => [x.locked, x.room2]));
// (watching off: a Rooms 2 room still listed, to join (its line), without its watch code, score or watchers)
await reset("ok", r2s([r2(), room("playing")], { rooms: true, watch: false }));
r = await run();
got = r.json.rooms;
check(got.length === 1 && got[0].v === 2 && got[0].state === "playing" && JSON.stringify(got[0].room2) === '{"code":"QRS2TU"}' && got[0].watchers === 0 && !("score" in got[0]), "watching off: a Rooms 2 room to join only", got);
// (who's in the room and its players at most: passed on as whole numbers, at most 34; none from an older lobby)
await reset("ok", r2s([r2({ members: 2, max: 6 }), r2({ members: 6, max: 6 }), r2({ members: 5, max: 0 }), r2(), r2({ members: 1e6, max: -3 }), r2({ members: "4", max: 6 }), r2({ members: 0, max: 6 })]));
r = await run();
got = r.json.rooms;
check(JSON.stringify(got.map((x) => ("members" in x ? x.members + "/" + x.max : "-"))) === JSON.stringify(["2/6", "6/6", "5/0", "-", "34/0", "-", "-"]),
	"a room's members and max passed on (cleaned; none from an older lobby, none for a bad count)", got.map((x) => [x.members, x.max]));
{ const { members: _m, max: _x, ...rest } = got[0]; check(JSON.stringify(rest) === JSON.stringify(got[3]), "with members and max, the row otherwise the same", Object.keys(got[0])); }

// 30 at once with nothing kept: each asks for itself (no promise shared between requests), all answered
await reset("ok");
lobby.delay = 50;
let all = await Promise.all(Array.from({ length: 30 }, () => run("EU")));
check(all.every((x) => x.status === 200), "30 requests at once with nothing kept: all answered", lobby.fetches);
lobby.fetches = 0;
// (kept: the next 10 none)
for (let i = 0; i < 10; i++) await run("EU");
check(lobby.fetches === 0, "while fresh: no fetch", lobby.fetches);

// a hung lobby: given up at 4 s
await reset("hang");
let t0 = Date.now();
r = await run();
check(r.status === 502 && Date.now() - t0 >= 3900 && Date.now() - t0 < 5000, "a hung lobby given up after 4 s (unavailable)", [r.status, Date.now() - t0]);
// (while it's down: asked again only after 5 s, everyone else told at once)
t0 = Date.now();
all = await Promise.all(Array.from({ length: 10 }, () => run()));
check(lobby.fetches === 1 && all.every((x) => x.status === 502) && Date.now() - t0 < 100, "10 more within 5 s of the failure: no fetch, answered at once", [lobby.fetches, Date.now() - t0]);

// the lobby down after an answer: the last one passed on, stale, up to 2 min
await reset("ok");
r = await run("EU");
lobby.mode = "down";
const realNow = Date.now;
const shift = (ms) => { Date.now = () => realNow() + ms; };   // (the clock moved on)
shift(20000);   // (the answer 20 s old: not fresh)
r = await run("EU");
check(r.status === 200 && r.json.stale === true && r.json.you === "EU" && r.cc === "no-store" && r.json.rooms.length === 2, "lobby down, answer 20 s old: passed on stale", [r.status, r.json && r.json.stale, r.cc]);
const fetches = lobby.fetches;
for (let i = 0; i < 10; i++) await run();
check(lobby.fetches === fetches, "10 more during the outage within 5 s: no fetch", lobby.fetches - fetches);
shift(30000);
r = await run();
check(lobby.fetches === fetches + 1 && r.json && r.json.stale === true, "after 5 s: asked again, still stale", lobby.fetches - fetches);
lobby.mode = "500";
shift(130000);   // (2 min 10 s: too old to pass on)
r = await run();
check(r.status === 502 && r.text === '{"error":"unavailable"}', "lobby down, answer over 2 min old: unavailable", [r.status, r.text]);
check(!/workers\.dev/.test(r.text), "the lobby's error text not passed on");
lobby.mode = "ok";
shift(140000);
r = await run();
check(r.status === 200 && !r.json.stale, "the lobby back: fresh again", r.json && r.json.stale);
Date.now = realNow;
clearInterval(alive);

console.log(bad ? `fntest: ${bad} failed of ${n}` : `fntest: all ${n} passed`);
process.exit(bad ? 1 : 0);
