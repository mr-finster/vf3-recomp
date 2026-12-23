#include "online.h"
#include "../net/http.h"
#include "../net/json.h"
#include "version.h"
#include "flags.h"   // VF_LOBBY_URL (made by the Makefile)
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <thread>
#include <set>

namespace {

// The lobby built in (tools/lobby, deployed: tools/lobby/README.md; the build's VF_LOBBY_URL); settings.ini's
// online_lobby, or VF_LOBBY in the environment, for another
const char *const LOBBY = VF_LOBBY_URL;
const char *const STUN_HOST = "stun.cloudflare.com";
const int STUN_PORT = 3478;
const std::string CODE_LETTERS = "ABCDEFGHJKMNPQRSTUVWXYZ23456789";   // (the lobby's: no 0/O, 1/I/L)

// An address for the log, which players post with their reports: the last part of it hidden
std::string mask(const std::string &a)
{
	if (a.empty()) return "none";
	if (a[0] == '[') return a.substr(0, std::min<size_t>(a.size(), 10)) + "...]" + a.substr(a.find(']') + 1);
	const size_t dot = a.rfind('.'), colon = a.rfind(':');
	if (dot == std::string::npos || colon == std::string::npos || colon < dot) return a;
	return a.substr(0, dot + 1) + "x" + a.substr(colon);
}

// A lobby on this machine (tests): plain http allowed for it, and the other game's addresses its own
tr::line lobby_says(const vfnet::http::Reply &r, const std::string &code, const std::string &mine);   // (below: the lobby's answer in words)

bool lobby_on_this_machine(const std::string &url)
{
	for (const char *p : { "http://127.0.0.1", "http://localhost", "http://[::1]" })
		if (url.rfind(p, 0) == 0 && (url.size() == strlen(p) || url[strlen(p)] == ':' || url[strlen(p)] == '/')) return true;
	return false;
}

std::string masked(const std::vector<std::string> &v)
{
	std::string s;
	for (const std::string &a : v) s += (s.empty() ? "" : ", ") + mask(a);
	return s.empty() ? "none" : s;
}

std::string hex64(uint64_t v)
{
	char b[24];
	snprintf(b, sizeof b, "%016llx", (unsigned long long)v);
	return b;
}

// Every address in a line for the log hidden as mask hides one, wherever it is in the line (an IPv4's last part,
// an IPv6's all but its first two groups): log.txt is what players post with a report
std::string masked_text(const std::string &t)
{
	std::string out;
	for (size_t i = 0; i < t.size();) {
		// an IPv4: four numbers, dots between, not inside a longer run of them
		size_t j = i, parts = 0, last = 0;
		if (isdigit(uint8_t(t[i])) && (i == 0 || (!isdigit(uint8_t(t[i - 1])) && t[i - 1] != '.'))) {
			while (parts < 4) {
				size_t k = j;
				while (k < t.size() && k - j < 3 && isdigit(uint8_t(t[k]))) k++;
				if (k == j) break;
				parts++;
				if (parts == 4) { last = j; j = k; break; }
				if (k >= t.size() || t[k] != '.') break;
				j = k + 1;
			}
		}
		if (parts == 4 && (j >= t.size() || (!isdigit(uint8_t(t[j])) && t[j] != '.'))) {
			out.append(t, i, last - i);
			out += 'x';
			i = j;
			continue;
		}
		// an IPv6 in brackets: its first two groups kept
		if (t[i] == '[') {
			const size_t close = t.find(']', i);
			if (close != std::string::npos && close - i > 3 && t.find_first_not_of("0123456789abcdefABCDEF:.", i + 1) == close) {
				const size_t c1 = t.find(':', i + 1), c2 = c1 == std::string::npos ? c1 : t.find(':', c1 + 1);
				out.append(t, i, (c2 != std::string::npos && c2 < close ? c2 : i + 1) - i);
				out += ":...]";
				i = close + 1;
				continue;
			}
		}
		out += t[i++];
	}
	return out;
}

void log_line(const std::string &t) { fprintf(stderr, "online: %s\n", masked_text(t).c_str()); }

} // namespace

std::string Online::log_masked(const std::string &t) { return masked_text(t); }

// (for online_room.cpp: the helpers above, the same in both)
namespace online_detail {
std::string mask_list(const std::vector<std::string> &v) { return masked(v); }
bool lobby_local(const std::string &url) { return lobby_on_this_machine(url); }
tr::line lobby_answer(const vfnet::http::Reply &r, const std::string &code, const std::string &mine) { return lobby_says(r, code, mine); }
std::string hex(uint64_t v) { return hex64(v); }
void log(const std::string &t) { log_line(t); }
bool lobby_key(const std::string &s, size_t n);
bool lobby_room_code(const std::string &s);
void goodbye(const std::string &url, const std::string &body);   // (a farewell: counted, a quit waits a moment for it)
void farewell_hold(int d);   // (+1 / -1: a thread that may send a goodbye later, counted as one so a quit waits for it)
bool quitting_now();         // (flush's time up: a waiting thread gives up)
} // namespace online_detail


Online::~Online() = default;

// Goodbyes to the lobby (a room closed, a search left): on threads of their own, counted, so a quit can wait a
// moment for them (a game closed mid-search would otherwise be left in the queue, matched with someone)
static std::atomic<int> farewells{ 0 };
static std::atomic<bool> quitting{ false };   // (flush's time up: the waits for a reply given up)
// (what the lobby hands back that goes into a URL: only its own form, checked, never whatever came)
static bool lobby_hex(const std::string &s, size_t n = 0)   // (a key: hex; n its length, 0 any up to 64)
{
	if (s.empty() || s.size() > 64 || (n && s.size() != n)) return false;
	for (char c : s) if (!isxdigit(uint8_t(c))) return false;
	return true;
}
static bool lobby_code(const std::string &s) { return s.size() == 6 && online_menu::clean_code(s) == s; }   // (a room's or a watch code)
bool online_detail::lobby_key(const std::string &s, size_t n) { return lobby_hex(s, n); }
bool online_detail::lobby_room_code(const std::string &s) { return lobby_code(s); }

static void farewell(const std::string &url, const std::string &body)
{
	farewells++;
	std::thread([url, body] { vfnet::http::request("POST", url, body, 5000); farewells--; }).detach();
}
void online_detail::goodbye(const std::string &url, const std::string &body) { farewell(url, body); }
void online_detail::farewell_hold(int d) { farewells += d; }
bool online_detail::quitting_now() { return quitting.load(); }

void Online::flush(int ms)
{
	for (int waited = 0; farewells.load() > 0 && waited < ms; waited += 20) std::this_thread::sleep_for(std::chrono::milliseconds(20));
	quitting = true;
	// (and any request still on its way given up, a moment for them to let go: no thread inside libcurl's or
	// OpenSSL's as the program's ending, a crash at the quit otherwise)
	vfnet::http::cancel_all();
	for (int waited = 0; vfnet::http::active() > 0 && waited < 1200; waited += 10) std::this_thread::sleep_for(std::chrono::milliseconds(10));
}

std::string Online::lobby_default()
{
	const char *e = getenv("VF_LOBBY");
	std::string s = e && *e ? e : LOBBY;
	while (!s.empty() && s.back() == '/') s.pop_back();
	return s;
}

// ---- the match ----

vfnet::Config Online::config(const OnlineSettings &s) const
{
	vfnet::Config c;
	c.delay = s.delay < 0 ? 2 : std::clamp(s.delay, 0, 10);   // (Auto starts at 2, then follows the ping)
	c.checksum_every = 120;   // (the desync check's hash, 27 MB, every 2 s: every half second it was a frame's worst cost on a Steam Deck)
	c.clock = clock;   // (main's: packets dated as they're read)
	c.soft_sync = true;   // (main's frame clock slows a little while ahead: no frame held back, no hitch)
	return c;
}

// Customize's looks for a match by address: none (no lobby's word that the other's game knows them), and nothing left of
// the last match's or watch's (room_session sets its own). Left, a watched looks match's watch_looks made this match's
// start read the host's blob as a watch blob, and fail; a played one's extras and side went with this match's hello
void Online::no_looks(bool host)
{
	identity.extra.clear();
	adapter.own_extra.clear();
	adapter.their_extra.clear();
	adapter.hosting = host;
	adapter.watch_looks = false;
}

// (terms with Customize's flag, "+looks1", last, taken off: a match by address's)
static std::string without_looks(std::string t)
{
	const size_t n = strlen(vf3net::LOOKS_FLAG);
	if (t.size() > n && t.compare(t.size() - n, n, vf3net::LOOKS_FLAG) == 0) t.resize(t.size() - n);
	return t;
}

bool Online::open_host(tr::line &error)
{
	drop_session();
	link = std::make_unique<vfnet::UdpLink>();
	std::string e;
	if (!link->bind(uint16_t(port), e)) { error = e; link.reset(); return false; }
	if (adapter.settle) adapter.settle();
	identity.name = started_with.name;
	use_terms("");
	// (by address no look is sent (no_looks), and a build before Customize says its version without "+looks1":
	// the hello's terms without it, so the two still meet, as two builds of the plain version always have)
	terms = without_looks(terms);
	no_looks(true);
	snapper.stop();
	session = std::make_unique<vfnet::Session>(lagged(*link), adapter, match_identity(), config(started_with), true, adapter.host_blob());
	session->trace = log_line;
	ph = Phase::hosting;
	return true;
}

void Online::ended(const tr::line &why, bool lost)
{
	last.any = true;
	last.was_host = is_host;
	last.by_code = rooms;
	last.lost = lost;
	last.relay = via_relay();
	last.code = rooms ? code : "";
	last.address = rooms ? "" : joining_to;
	last.why = why;
	last.random = random;
	last.country[is_host ? 0 : 1] = country_me;
	last.country[is_host ? 1 : 0] = country_peer;
	last.wins[0] = score.matches[0];
	last.wins[1] = score.matches[1];
	last.opponent = opponent();
	last.seconds = int((now - began_at) / 1000);
	last.ping = ping();
	fprintf(stderr, "online: the match with %s ended after %d s: %s\n", last.opponent.c_str(), last.seconds, why.en().c_str());
	feed_last();
}

// A private network's address (192.168.x.x, 10.x.x.x, 172.16-31.x.x: an iPhone's hotspot is 172.20.10.x; 169.254.x.x):
// reachable only from the same network. (Not 100.64-127.x.x: Tailscale's, which reach across the internet.)
bool Online::local_address(const std::string &a)
{
	unsigned b[4];
	char tail = 0;
	if (sscanf(a.c_str(), "%u.%u.%u.%u%c", &b[0], &b[1], &b[2], &b[3], &tail) < 4) return false;
	return b[0] == 10 || (b[0] == 192 && b[1] == 168) || (b[0] == 172 && b[1] >= 16 && b[1] <= 31) || (b[0] == 169 && b[1] == 254);
}

std::string Online::opponent() const
{
	if (!session) return "";
	std::string n = online_menu::clean_name(session->opponent_name());
	if (n.empty()) n = online_menu::clean_name(peer_name);
	return n.empty() ? std::string(is_host ? "PLAYER 2" : "PLAYER 1") : n;   // (the HUD's: its letters only, never translated)
}

bool Online::host(const OnlineSettings &s, tr::line &error)
{
	stop();
	last = {};
	failure.clear();
	fail_step = Step::none;
	peer_name.clear();   // (the last try's other player: not this one's)
	note.clear();
	random = false;
	ticket.clear();
	country_peer.clear();
	country_me.clear();   // (by address: no lobby to say where either is)
	tried = Try::host;
	patient_until = 0;
	started_with = s;
	is_host = true;
	auto_delay = s.delay < 0;
	auto_done = false;
	port = std::clamp(s.port, 1024, 65535);
	lans = lan_list::addresses(vfnet::lan_address());
	lan = lans.empty() ? std::string() : lans[0].ip;
	if (!open_host(error)) return false;
	std::string at;
	for (const lan_list::Address &a : lans) at += (at.empty() ? "" : ", ") + a.ip + (a.adapter.empty() ? "" : " on " + a.adapter);
	log_line("hosting on UDP port " + std::to_string(port) + " (" + (at.empty() ? std::string("no network address") : at) + ")");
	return true;
}

bool Online::join(const OnlineSettings &s, tr::line &error)
{
	stop();
	last = {};
	failure.clear();
	fail_step = Step::none;
	peer_name.clear();   // (the last try's other player: not this one's)
	note.clear();
	random = false;
	ticket.clear();
	country_peer.clear();
	country_me.clear();   // (by address: no lobby to say where either is)
	tried = Try::join;
	patient_until = 0;
	started_with = s;
	is_host = false;
	auto_delay = s.delay < 0;
	auto_done = false;
	// "host", "host:port", "[v6]:port" or a bare IPv6 address
	std::string host = s.address;
	int p = 7700;
	const size_t colons = size_t(std::count(host.begin(), host.end(), ':'));
	if (!host.empty() && host[0] == '[') {
		const size_t close = host.find(']');
		if (close == std::string::npos) { error = tr::ADDR_NO_BRACKET; return false; }
		if (close + 2 < host.size() && host[close + 1] == ':') p = atoi(host.c_str() + close + 2);
		host = host.substr(1, close - 1);
	} else if (colons == 1) {
		p = atoi(host.c_str() + host.find(':') + 1);
		host = host.substr(0, host.find(':'));
	}
	if (host.empty()) { error = tr::ADDR_TYPE_FIRST; return false; }
	if (p < 1 || p > 65535) { error = tr::ADDR_BAD_PORT; return false; }
	link = std::make_unique<vfnet::UdpLink>();
	if (std::string e; !link->connect(host, uint16_t(p), e)) { error = e; link.reset(); return false; }
	identity.name = s.name;
	use_terms("");
	// (by address no look is sent (no_looks), and a build before Customize says its version without "+looks1":
	// the hello's terms without it, so the two still meet, as two builds of the plain version always have)
	terms = without_looks(terms);
	no_looks(false);
	snapper.stop();
	session = std::make_unique<vfnet::Session>(lagged(*link), adapter, match_identity(), config(s), false);
	session->trace = log_line;
	joining_to = host + (p != 7700 ? ":" + std::to_string(p) : "");
	ph = Phase::joining;
	log_line("joining " + host + ", port " + std::to_string(p));
	return true;
}

// ---- a room code's match ----

bool Online::find_random(const OnlineSettings &s, tr::line &error)
{
	stop();
	last = {};
	failure.clear();
	fail_step = Step::none;
	peer_name.clear();
	note.clear();
	ticket.clear();
	country_peer.clear();
	tried = Try::random;
	want_code.clear();
	patient_until = 0;
	started_with = s;
	is_host = false;   // (until the lobby says: the one who waited longer hosts)
	auto_delay = s.delay < 0;
	auto_done = false;
	lobby = s.lobby.empty() ? lobby_default() : s.lobby;
	if (lobby.empty()) { error = tr::NO_LOBBY; return false; }
	if (lobby.rfind("https://", 0) != 0 && !lobby_on_this_machine(lobby)) { error = tr::LOBBY_NOT_HTTPS; return false; }
	room = std::make_unique<vfnet::RoomLink>();
	room->allow_loopback(lobby_on_this_machine(lobby));
	if (std::string e; !room->open(0, e)) { error = e; room.reset(); return false; }
	room->set_relay_only(s.hide_ip);
	identity.name = s.name;
	rooms = true;
	random = true;
	random_misses = 0;
	code.clear();
	ph = Phase::joining;
	st = Step::getting_ready;
	step_at = now;
	players = 0;
	log_line("finding a random opponent: getting ready (" + identity.build + ", game files " + hex64(identity.content) + ")");
	start_job(gather(lobby, turn_json()));
	return true;
}

bool Online::host_room(const OnlineSettings &s, tr::line &error, const std::string &want)
{
	stop();
	last = {};
	failure.clear();
	fail_step = Step::none;
	peer_name.clear();   // (the last try's other player: not this one's)
	note.clear();
	random = false;
	ticket.clear();
	country_peer.clear();
	tried = Try::host_room;
	want_code = online_menu::clean_code(want);
	reopening = false;
	patient_until = 0;
	started_with = s;
	is_host = true;
	auto_delay = s.delay < 0;
	auto_done = false;
	lobby = s.lobby.empty() ? lobby_default() : s.lobby;
	if (lobby.empty()) { error = tr::NO_LOBBY; return false; }
	if (lobby.rfind("https://", 0) != 0 && !lobby_on_this_machine(lobby)) { error = tr::LOBBY_NOT_HTTPS; return false; }
	room = std::make_unique<vfnet::RoomLink>();
	room->allow_loopback(lobby_on_this_machine(lobby));   // (two games on one machine: a test)
	if (std::string e; !room->open(0, e)) { error = e; room.reset(); return false; }
	room->set_relay_only(s.hide_ip);
	identity.name = s.name;
	rooms = true;
	ph = Phase::hosting;
	st = Step::getting_ready;
	step_at = now;
	log_line("hosting with a room code: getting ready (" + identity.build + ", game files " + hex64(identity.content) + ")");
	start_job(gather(lobby, turn_json()));
	return true;
}

bool Online::join_room(const OnlineSettings &s, const std::string &c, tr::line &error, bool patient)
{
	const std::string want = online_menu::clean_code(c);
	if (want.size() != 6) { error = tr::ROOM_CODE_BAD; return false; }
	const std::string waited_for = patient ? last.opponent : "";   // (kept: stop() and the rest forget the last match)
	stop();
	last = {};
	failure.clear();
	fail_step = Step::none;
	peer_name.clear();   // (the last try's other player: not this one's)
	note.clear();
	random = false;
	ticket.clear();
	country_peer.clear();
	tried = Try::join_room;
	patient_until = patient ? now + 60000 : 0;
	queue_at = queue_len = 0;
	patient_for = waited_for;
	retry_at = 0;
	started_with = s;
	is_host = false;
	auto_delay = s.delay < 0;
	auto_done = false;
	lobby = s.lobby.empty() ? lobby_default() : s.lobby;
	if (lobby.empty()) { error = tr::NO_LOBBY; return false; }
	if (lobby.rfind("https://", 0) != 0 && !lobby_on_this_machine(lobby)) { error = tr::LOBBY_NOT_HTTPS; return false; }
	room = std::make_unique<vfnet::RoomLink>();
	room->allow_loopback(lobby_on_this_machine(lobby));   // (two games on one machine: a test)
	if (std::string e; !room->open(0, e)) { error = e; room.reset(); return false; }
	room->set_relay_only(s.hide_ip);
	identity.name = s.name;
	rooms = true;
	code = want;
	ph = Phase::joining;
	st = Step::getting_ready;
	step_at = now;
	log_line("joining room " + room_code() + ": getting ready (" + identity.build + ", game files " + hex64(identity.content) + ")");
	start_job(gather(lobby, turn_json()));
	return true;
}

// Getting ready for a room's match: the STUN server's address, and a relay's login (with this side's country)
std::function<void(Online::Job &)> Online::gather(const std::string &base, const std::string &body)
{
	return [base, body](Online::Job &j) {
		j.stun = vfnet::RoomLink::resolve(STUN_HOST, STUN_PORT);
		j.reply = vfnet::http::request("POST", base + "/v1/turn", body, 8000);
		vfnet::json::Value v;
		if (j.reply.status == 200 && vfnet::json::parse(j.reply.body, v)) {
			j.country = v["country"].str();
			for (const vfnet::json::Value &sv : v["servers"].items) {
				const std::string ip = vfnet::RoomLink::resolve(sv["host"].str(), int(std::clamp(sv["port"].n, 0.0, 65535.0)));
				if (!ip.empty()) { j.turn = ip; j.user = sv["username"].str(); j.password = sv["credential"].str(); break; }
			}
		}
	};
}

bool Online::try_again(const OnlineSettings &s, tr::line &error)
{
	switch (tried) {
	case Try::host_room: { const std::string w = want_code; return host_room(s, error, w); }   // (a Play again's code still wanted)
	case Try::join_room: { const std::string c = code; return join_room(s, c, error); }
	case Try::host: return host(s, error);
	case Try::join: return join(s, error);
	case Try::random: return find_random(s, error);
	case Try::watch: { const std::string w = watch_tried; return watch(s, w, error); }
	case Try::room2_create: {   // (a Rooms 2 room's again: made, or entered by the same code; the rules the room was
		// asked with, the create form's, not the ones saved)
		OnlineSettings w = s;
		w.rule_side = false;   // (Winner may change side: no longer offered (the owner, 2 Dec; VF4 too): a room is always made and set with it Off; one an older build made with it On still plays it as the lobby says, rule_side)
		w.rule_change = started_with.rule_change;
		w.rule_dural = started_with.rule_dural;
		w.rule_custom = started_with.rule_custom;
		w.rule_stage = started_with.rule_stage;
		w.rule_max = started_with.rule_max;
		w.rule_ping = started_with.room_ping();
		return room2_create(w, error);
	}
	case Try::room2_enter: { const std::string c = r2_tried; return room2_enter(s, c, error); }
	default: error = tr::NOTHING_TO_TRY; return false;
	}
}

bool Online::play_again(const OnlineSettings &s, tr::line &error)
{
	const LastMatch m = last;   // (a copy: hosting or joining forgets it)
	if (!m.any) { error = tr::NO_MATCH_AGAIN; return false; }
	if (m.by_code) return m.was_host ? host_room(s, error, m.code) : join_room(s, m.code, error, true);
	return m.was_host ? host(s, error) : join(s, error);
}

// Player p's cursor on the character select (D-18, the winner's fighter kept): the select's own (the mode's byte + 8 at 18,
// not the stage screen), its row (0, 1) and column (0-5, 6 Dural's) at the profile's place, player 2's 0x80 on. Checked on
// the ROM (vf3net): player 1 from row 0 column 0, player 2 column 5, a step a press of the stick
bool Online::sel_cursor(int p, int &row, int &col) const
{
	const m3::Profile &pr = *board.profile;
	if (!pr.select_cursor || !pr.mode || board.ram[(pr.mode + 8) ^ 3] != 18) return false;
	const uint32_t a = pr.select_cursor + (p ? 0x80u : 0u);
	row = board.ram[(a - 1) ^ 3] & 1;
	col = board.ram[a ^ 3];
	return col <= 6;
}

// Player p in by Start (the select's or a fight's): the byte the game sets at Start (vf3net::joined)
bool Online::sel_joined(int p) const
{
	return vf3net::joined(board) >> p & 1;
}

// Player p's fighter as picked, its outfit in it (13 on for the other: a Start held), the byte 3 before the cursor's
// (0x108042, player 2's 0x80 on; found by RAM diffs on the ROM: columns 0, 1, 2 gave 0, 6, 4 and column 1 with Start 19)
int Online::sel_fighter(int p) const
{
	const uint32_t at = board.profile->select_cursor;
	return at ? board.ram[(at - 3 + (p ? 0x80u : 0u)) ^ 3] : -1;
}

int Online::start_wait() const
{
	if (!session || ph != Phase::playing) return 0;
	for (int p = 0; p < 2; p++) {
		const std::vector<uint16_t> &in = session->inputs(p);
		for (; start_scan[p] < in.size() && !start_seen[p]; start_scan[p]++)
			if (in[start_scan[p]] & vf3net::START_BUTTON) start_seen[p] = true;
	}
	const int me = local_player();
	if (r2 && r2->in_seat && !both_in) return 0;   // (a room's seat: both put in by their own games, nothing to press or wait for)
	if (!start_seen[me] || !start_seen[me ^ 1]) return !start_seen[me] ? 1 : 2;
	// after both have been in: one out of the game (a match lost; the winner plays on against the computer), until
	// they press Start (the game's back in only once a fighter's chosen: nothing to say over its character select)
	const int in = score.players();
	if (!both_in) return 0;
	bool out[2];
	for (int p = 0; p < 2; p++) {
		const std::vector<uint16_t> &inputs = session->inputs(p);
		if (in >> p & 1) { out_scan[p] = SIZE_MAX; out_pressed[p] = false; out[p] = false; continue; }
		// (back in as the RAM has it this frame: the held reading's half a second behind, and the banner stayed over
		// the challenger's own way back in)
		if (score.players_now() >> p & 1) { out[p] = false; continue; }
		// (from the frame the RAM had them out, the held reading seconds later at a match's end, its round counts
		// changing then too: a Start pressed meanwhile took them to the character select, and was missed, so the
		// banner asked again there. A press, not a Start held through the match's end: up from not pressed.)
		// (and a Start pressed in the 3 s before they went out counts too: from the KO on, a Start takes the loser out
		// 2 frames later, straight to New Challenger and the character select (checked on the ROM), so a quick tap's
		// up again by the time they're out (and out_from can be the input delay later still). Missed before: a player's
		// log, a Korean opponent back in a second after losing, twice, with no press seen; the player mashing Start after
		// a loss, the banner up over his own way back in)
		if (out_scan[p] == SIZE_MAX) {
			const size_t from = std::min(out_from[p], inputs.size());
			out_scan[p] = from;
			for (size_t j = from; j > 0 && from - j < 172 && !out_pressed[p]; j--)   // (the last press first)
				if ((inputs[j - 1] & vf3net::START_BUTTON) && (j == 1 || !(inputs[j - 2] & vf3net::START_BUTTON))) {
					out_pressed[p] = true;
					fprintf(stderr, "online: player %d pressed Start at frame %zu, %zu frames before they went out at %zu\n", p + 1, j - 1, from - (j - 1), from);
				}
			out_held_at[p] = inputs.size();
			fprintf(stderr, "online: player %d out of the game at frame %zu (seen at %zu)\n", p + 1, out_scan[p], out_held_at[p]);
		}
		for (; out_scan[p] < inputs.size() && !out_pressed[p]; out_scan[p]++)
			if ((inputs[out_scan[p]] & vf3net::START_BUTTON) && (out_scan[p] == 0 || !(inputs[out_scan[p] - 1] & vf3net::START_BUTTON))) {
				out_pressed[p] = true;
				fprintf(stderr, "online: player %d pressed Start at frame %zu%s\n", p + 1, out_scan[p], out_scan[p] < out_held_at[p] ? " (before the reading caught up: missed before)" : "");
			}
		out[p] = !out_pressed[p];
	}
	return out[me] ? 3 : out[me ^ 1] ? 4 : 0;
}

// After a match decided: the player out at the decision (decided_in) has pressed Start since they went out (start_wait's
// reading: the only way back in), while its winner is still in: a rematch on its way. The winner beaten by the computer
// since and going on (its Start) is no rematch, nor anything once the winner's out; a draw (both out): either one's.
// (Not the RAM's reading this frame: VF1's has the computer's side in at moments of a fight against it)
bool Online::rematch_coming() const
{
	if (!session || ph != Phase::playing || !both_in || decided_in == 3) return false;
	(void)start_wait();   // (the presses since each went out looked through)
	const int in = score.players(), winner = decided_in;
	if ((in & winner) != winner) return false;   // (the winner out since: beaten by the computer)
	for (int p = 0; p < 2; p++)
		if (!(winner >> p & 1) && !(in >> p & 1) && out_pressed[p]) return true;
	return false;
}

int Online::players_online(const OnlineSettings &s)
{
	using namespace std::chrono;
	const double now = duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
	if (ph == Phase::off && !online_asking->load() && now - online_asked > 30000 && !identity.game.empty()) {
		const std::string where = s.lobby.empty() ? lobby_default() : s.lobby;
		if (!where.empty() && where != "none") {
			online_asked = now;
			online_asking->store(true);
			const std::string url = where + "/v1/random/count", body = "{\"game\":" + vfnet::json::quote(identity.game) + ",\"version\":" +
				vfnet::json::quote(identity.build) + ",\"content\":" + vfnet::json::quote(hex64(identity.content)) +
				(pool.empty() ? std::string() : ",\"pool\":" + vfnet::json::quote(pool) + ",\"accepts\":" + vfnet::json::list(accepts)) + "}";   // (the count: those this side can meet)
			std::thread([url, body, count = online_count, asking = online_asking] {
				const vfnet::http::Reply r = vfnet::http::request("POST", url, body, 5000);
				vfnet::json::Value v;
				if (r.status == 200 && vfnet::json::parse(r.body, v) && v["players"].kind == vfnet::json::Value::number) count->store(int(std::clamp(v["players"].n, 0.0, 1e6)));
				asking->store(false);
			}).detach();
		}
	}
	return online_count->load();
}

std::string Online::peer() const
{
	if (session && !session->opponent_name().empty()) return opponent();
	return online_menu::clean_name(peer_name);
}

std::string Online::room_code() const
{
	if (code.size() != 6) return "";
	return code.substr(0, 3) + "-" + code.substr(3);
}

void Online::start_job(std::function<void(Job &)> work)
{
	auto j = std::make_shared<Job>();
	job = j;
	std::thread([j, work] {   // (it keeps its own copy: a stop meanwhile leaves it to finish and be forgotten)
		work(*j);
		j->done = true;
	}).detach();
}

// What a relay's login is asked with: which game, its version, its ROM's hash (the lobby gives none to an empty ask)
std::string Online::turn_json() const
{
	return "{\"game\":" + vfnet::json::quote(identity.game) + ",\"version\":" + vfnet::json::quote(identity.build) + ",\"content\":" +
	       vfnet::json::quote(hex64(identity.content)) + "}";
}

std::string Online::me_json(const std::string &extra) const
{
	std::vector<std::string> cands = room ? room->candidates() : std::vector<std::string>();
	// (a stranger isn't told this side's own network's address: only a friend by code, who may share it. A Rooms 2 room's
	// match is with strangers too (its room joined by anyone): the same. Two on the same network still meet by the hint)
	if (random || r2) {
		auto lan = [](const std::string &a) {
			unsigned b[4];
			if (sscanf(a.c_str(), "%u.%u.%u.%u", &b[0], &b[1], &b[2], &b[3]) == 4)
				return b[0] == 10 || (b[0] == 172 && b[1] >= 16 && b[1] <= 31) || (b[0] == 192 && b[1] == 168) || (b[0] == 169 && b[1] == 254);
			return a.size() > 3 && a[0] == '[' && (tolower(uint8_t(a[1])) == 'f') && strchr("cdeCDE", a[2]) != nullptr;
		};
		cands.erase(std::remove_if(cands.begin(), cands.end(), lan), cands.end());
		if (const std::string h = room ? room->lan_hint() : std::string(); !h.empty()) cands.push_back(h);   // (readable on this network only)
	}
	return "{\"game\":" + vfnet::json::quote(identity.game) + ",\"version\":" + vfnet::json::quote(identity.build) + ",\"content\":" +
	       vfnet::json::quote(hex64(identity.content)) + ",\"name\":" + vfnet::json::quote(identity.name) + ",\"cands\":" + vfnet::json::list(cands) +
	       ",\"relay\":" + vfnet::json::quote(room ? room->relay_address() : "") +
	       (pool.empty() ? std::string() : ",\"pool\":" + vfnet::json::quote(pool) + ",\"accepts\":" + vfnet::json::list(accepts)) + ",\"watchable\":true" +
	       (random ? std::string(",\"qm_listed\":") + (started_with.quick_listed ? "true" : "false") : std::string()) + extra + "}";
}

// Tests: VF3_TEST_NET_DROP=S,D[,N]: every packet each way dropped from S seconds after a session's made for D seconds, the
// first N sessions (default 1): a connection lost with both games still up (a router's hiccup), as a real one is
class DropLink : public vfnet::Link
{
public:
	DropLink(vfnet::Link &in, double from_s, double for_s) : inner(in), from(now() + from_s * 1000), to(from + for_s * 1000) {}
	void send(const uint8_t *p, size_t n) override { if (!dropping()) inner.send(p, n); }
	bool recv(std::vector<uint8_t> &out) override
	{
		while (inner.recv(out)) if (!dropping()) return true;
		return false;
	}
	void lock() override { inner.lock(); }
private:
	vfnet::Link &inner;
	double from, to;
	static double now() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
	bool dropping() const { const double t = now(); return t >= from && t < to; }
};

vfnet::Link &Online::lagged(vfnet::Link &l)
{
	drop_session();   // (the session before, on the old lag link, gone first)
	drop.reset();
	lag = vfnet::LagLink::from_env(l);   // (tests: VF3_NET_LAG)
	vfnet::Link &base = lag ? static_cast<vfnet::Link &>(*lag) : l;
	if (lag) log_line(lag->describe());
	static int drops_left = -1;
	if (const char *e = getenv("VF3_TEST_NET_DROP"); e && *e) {
		double s = 0, d = 0, n = 1;
		sscanf(e, "%lf,%lf,%lf", &s, &d, &n);
		if (drops_left < 0) drops_left = int(n);
		if (drops_left > 0 && d > 0) {
			drops_left--;
			drop = std::make_unique<DropLink>(base, s, d);
			log_line("(test) this session's packets dropped from " + std::to_string(int(s)) + " s for " + std::to_string(int(d)) + " s, each way");
			return *drop;
		}
	}
	return base;
}

void Online::room_session(bool host)
{
	if (adapter.settle) adapter.settle();
	{   // (tests, VF3_TEST_DESYNC_AT=F: this process's first room session out of step from its frame F, the hash's way)
		static int desync_sessions = 0;
		const char *e = getenv("VF3_TEST_DESYNC_AT");
		adapter.test_desync_from = e && *e && desync_sessions++ == 0 ? uint32_t(std::max(1, atoi(e))) : 0;
		if (adapter.test_desync_from) log_line("(test) this session's desync check out of step from frame " + std::to_string(adapter.test_desync_from));
	}
	vfnet::Config c = config(started_with);
	c.token = room_token;
	// (round 11c) a room seat: the handshake given the holder's arcade ending too (room2_win_sequence's cap, 25 s): the holder's
	// game connects only once its last match's ending is over, and a challenger who gave up first was voided and set AWAY
	// (hotfix 4) 25 s to connect, counted from the holder's start: the holder connects once its arcade ending is over, so its
	// game gives up 25 s after that; the newcomer, who starts at once, is given the ending's allowance too (25 s at most).
	// The lobby told it's connecting: its deadline then 25 s on (else 50 s from the pair's start, an older game's)
	if (r2) {
		const bool holder = r2->holder == (host ? "a" : "b");
		c.handshake_ms = holder ? 25000 : 50000;
		room2_send("connecting", ",\"n\":" + std::to_string(r2->n), false, r2->n);
	}
	// (Customize's look: its form only to a game that knows looks, the lobby's word; the match plays both when both send one)
	// (and none in a Rooms 2 room whose Random and custom fighters rule is Off, by the room's rule: the select's fighters as made)
	identity.extra = vf3net::CUSTOMIZE_ON && peer_looks > 0 && !room_rule_off() ? started_with.look : std::string();
	adapter.own_extra = identity.extra;
	adapter.their_extra.clear();
	adapter.hosting = host;
	adapter.watch_looks = false;
	if (peer_looks > 0 || started_with.look.size() > 1)
		log_line(std::string("Customize's looks: the other's game ") + (peer_looks > 0 ? "knows them" : "doesn't know them, or not known yet") +
		         (room_rule_off() ? " (the room's Random and custom fighters rule is Off: none sent)" : "") + "; this side's extra \"" + identity.extra + "\"");
	snapper.stop();
	session = std::make_unique<vfnet::Session>(lagged(*room), adapter, match_identity(), c, host, host ? adapter.host_blob() : std::vector<uint8_t>());
	session->trace = log_line;
}

bool Online::use_terms(const std::string &as, const std::string &them)
{
	// (the other player's own Dural, from its version as the lobby sends it, "them": only for what the match says)
	// (any build's Dural flag: this one's, or an older version's, legacy_dural_flag)
	their_dural = -1;
	peer_looks = 0;
	for (size_t at = them.find('+'); at != std::string::npos; at = them.find('+', at + 1))   // (Customize's: its looks' flag)
		if (them.compare(at, strlen(vf3net::LOOKS_FLAG), vf3net::LOOKS_FLAG) == 0 && (at + strlen(vf3net::LOOKS_FLAG) == them.size() || them[at + strlen(vf3net::LOOKS_FLAG)] == '+'))
			peer_looks = vf3net::CUSTOMIZE_ON ? 1 : 0;   // (Customize off: no game's looks known, none sent)
	if (!them.empty()) {
		their_dural = 0;
		for (const std::string &flag : { std::string(vf3net::DURAL_FLAG), std::string(vf3net::legacy_dural_flag(tb)) })
			for (size_t at = them.find('+'); at != std::string::npos; at = them.find('+', at + 1))
				if (them.compare(at, flag.size(), flag) == 0 && (at + flag.size() == them.size() || them[at + flag.size()] == '+')) their_dural = 1;
	}
	const std::string t = as.empty() ? identity.build : as;
	vf3net::Terms m;
	if (!vf3net::terms_of(t, identity.build, pool, tb, m)) return false;
	terms = t;
	adapter.host_terms = m.host_terms;
	adapter.team_one = m.team_one;
	adapter.dural = m.dural;   // (the terms': a pool's marked when either player has Dural on; a guest refuses a host's blob that says otherwise)
	adapter.dural_legacy = m.dural_legacy;   // (an older version's Dural flag: its patches, as it plays them)
	adapter.stage_select_on = m.host_terms ? own_stage : m.stage;
	if (t != identity.build) log_line("the match's terms: " + t + (m.host_terms ? " (the host's settings)" : " (the other player's version)"));
	return true;
}

tr::line Online::match_said() const
{
	// (each setting a phrase of its own, put together by the language's list: TERMS_2, TERMS_3)
	std::vector<tr::line> v{ tr::line(adapter.stage_select_on ? tr::TERM_STAGE_ON : tr::TERM_STAGE_OFF) };
	if (adapter.dural) {   // (whose: a pool's Dural is on when either player has her on)
		const bool both = own_dural && their_dural == 1, yours = own_dural && !both, theirs = their_dural == 1 && !both;
		v.push_back(adapter.dural_legacy ? (both ? tr::TERM_DURAL_OLD_BOTH : yours ? tr::TERM_DURAL_OLD_YOURS : theirs ? tr::TERM_DURAL_OLD_THEIRS : tr::TERM_DURAL_OLD)
		                                 : (both ? tr::TERM_DURAL_BOTH : yours ? tr::TERM_DURAL_YOURS : theirs ? tr::TERM_DURAL_THEIRS : tr::TERM_DURAL_ON));
	} else if (own_dural) v.push_back(tr::TERM_DURAL_OFF);
	if (tb) {
		const size_t o = size_t(board.profile->settings.team_mode), at = board.profile->settings.at + o;
		const int one = adapter.team_one >= 0 ? adapter.team_one : o && board.backup.size() > at && board.backup[at] <= 1 ? board.backup[at] : -1;
		if (one >= 0) v.push_back(one ? tr::TERM_1V1 : tr::TERM_3V3);
	}
	const tr::line all = v.size() == 1 ? v[0] : v.size() == 2 ? tr::line(tr::TERMS_2, { { "a", v[0] }, { "b", v[1] } }) : tr::line(tr::TERMS_3, { { "a", v[0] }, { "b", v[1] }, { "c", v[2] } });
	if (!adapter.host_terms) return tr::line(tr::THIS_MATCH, { { "terms", all } });
	return tr::line(is_host ? tr::THIS_MATCH_YOURS : tr::THIS_MATCH_HOSTS, { { "terms", all } });
}

void Online::room_failed(const tr::line &why)
{
	log_line("room: " + why.en());
	failure = why;
	fail_step = st;
	notices.push_back({ Notice::refused, why });
	close_room();
	drop_session();
	room.reset();
	job.reset();
	ph = Phase::off;
	st = Step::none;
	rooms = false;
}

void Online::close_room()
{
	room_ws_drop();
	if (!rooms || !is_host || key.empty()) return;
	farewell(lobby_url("/v1/close"), "{\"code\":" + vfnet::json::quote(code) + ",\"key\":" + vfnet::json::quote(key) + "}");
	kept_code = code;   // (a Play again opens it again: the lobby keeps the code for its host, by this key)
	kept_key = key;
	key.clear();
}


// ---- watching (src/net/watch.h): this match's watchers, and watching another ----

// A watcher's least buffer: the frames held ahead of the one shown, 1.5 s at least. The Spectator's own least (50 ms)
// kept a watcher on a steady link about 0.2 s behind, where the odd late reply had it hold a frame (a little slower,
// the buffer nearly gone) or run one unseen (a quarter faster, too much held): about 140 frames unseen in 2.5 minutes,
// a stutter (a VF3 watcher's log, 9 Nov). Watching isn't playing: 1.5 s behind is nothing, and covers it (watchsim, 50 watchers: at 0.75 s still a held frame every 11 s on a good link, at 1.5 s none). (A
// watcher from a snapshot, or catching up from the match's start, buffers this much before its first picture.)
constexpr double WATCH_BUFFER_MIN_MS = 1500;


std::shared_ptr<Online::Fetch> Online::fetch(const std::string &method, const std::string &url, std::string body, int timeout_ms, size_t most)
{
	auto f = std::make_shared<Fetch>();
	std::thread([f, method, url, body = std::move(body), timeout_ms, most] {   // (its own copy: a stop meanwhile leaves it to finish and be forgotten)
		f->reply = vfnet::http::request(method, url, body, timeout_ms, most);
		f->done = true;
	}).detach();
	return f;
}

// A code the rooms list has as a Rooms 2 room's (its own code or its match's watch code)
bool Online::watching_room2(const std::string &c) const
{
	const std::string k = online_menu::clean_code(c);
	for (const RoomRow &r : rooms_rows)
		if (r.v2 && !k.empty() && (r.code == k || r.watch == k)) return true;
	return false;
}

std::string Online::watch_code() const
{
	if (wid.size() != 6) return "";
	return wid.substr(0, 3) + "-" + wid.substr(3);
}

std::string Online::player_name(int p) const
{
	if (ph == Phase::watching) return online_menu::clean_name(watch_meta.name[p & 1]);
	if (!session) return "";
	return p == local_player() ? online_menu::clean_name(identity.name) : opponent();
}

std::string Online::player_country(int p) const
{
	if (ph == Phase::watching) return country(watch_meta.country[p & 1]);
	return p == local_player() ? country_me : country_peer;
}

int Online::watchers() const
{
	if (ph == Phase::watching) return watch_watchers;
	if (ph != Phase::playing || wid.empty()) return -1;
	if (is_host) return feed.on() ? feed.watchers() : -1;
	return std::max(guest_watchers, 0);
}

void Online::drop_session()
{
	snapper.stop();   // (a copy reading the session's state stopped first: a megabyte's wait at most)
	for (SnapSlot &u : snap_slots) u = {};   // (a part on its way keeps its connection: the next on a new one, never two at once on one)
	session.reset();
}

// The host's: the match's start (the session's blob, who plays, the terms), then its frames once a second
void Online::feed_begin()
{
	vfnet::watch::Start s;
	s.match = vfnet::watch::new_match_id();
	s.meta.game = identity.game;
	// (a looks match: its terms with Customize's flag, which a game without looks takes for another version's, and
	// both players' looks after the start blob)
	s.meta.terms = terms + (adapter.looks_match ? vf3net::LOOKS_FLAG : "");
	s.meta.content = hex64(identity.content);
	s.meta.build = adapter.looks_match ? std::string("Customize") : identity.build;
	for (int p = 0; p < 2; p++) {
		s.meta.name[p] = player_name(p);
		s.meta.country[p] = player_country(p);
	}
	s.blob = adapter.looks_match ? vf3net::watch_blob_looks(session->blob(), adapter.extras[0], adapter.extras[1]) : session->blob();
	s.meta.snap = adapter.snap_format() != 0;   // (a watcher come late asks for its snapshot)
	snapper.stop();
	snap_logged = 0;
	feed.begin(s, now);
	log_line("this match may be watched: watch code " + watch_code());
}

// (how often the lobby asks the host to send: 5 a second while anyone watches, slower under load, every 30 s while
// nobody does)
static double feed_every(const vfnet::json::Value &v)
{
	return v["every"].kind == vfnet::json::Value::number ? std::clamp(v["every"].n, 200.0, 30000.0) : 200;
}

// (the lobby's month of watching used up: this match sent no more, quietly; it goes on as ever)
bool Online::lobby_off(const vfnet::json::Value &v)
{
	if (v["off"].kind != vfnet::json::Value::boolean || !v["off"].b) return false;
	log_line("watching: the lobby takes no more matches this month: this one isn't sent (it goes on)");
	feed = {};
	if (feed_ws) std::thread([w = std::move(feed_ws)] {}).detach();
	feed_ws_failed = true;
	feed_ws_waiting = false;
	return true;
}

// Why a room's host ended the match, said with the quit (Session::quit's reason): someone's in the room's line, the
// guest made way for them. src/net's QUIT_ reasons are 1 (QUIT_TOO_FAR) so far; a build that doesn't know this one
// reads a plain quit ("left the match"), as ever: the packet's the same, only the byte it already has for a reason.
constexpr uint8_t QUIT_NEXT_IN_LINE = 2;
static_assert(QUIT_NEXT_IN_LINE != vfnet::QUIT_TOO_FAR);
constexpr double LINE_ASK_MS = 10000;      // (the line asked about again this often while the match stays decided)
constexpr double MAKE_WAY_AFTER_MS = 3000; // (from the match decided to the guest making way: how it ended seen first)
constexpr double MAKE_WAY_SAID_MS = 2000;  // (the banner said at least this long first, however late the lobby's answer)

// A room that stays, with someone in its line (GitHub issue #42): after each match, whoever won, the guest makes way
// and the next in line plays the host, who stays. (The arcade's continue, the loser's Start, kept the line waiting
// till the guest left of their own accord.) Once the match is decided, one of the two out of the game as its RAM has
// it, the lobby's asked how many are in the line (/v1/hold's answer, the room's host's own, by its key), again every
// LINE_ASK_MS while it stays decided; someone there: a moment for both to see how it ended (the host's banner says
// what's coming), then the session quit with QUIT_NEXT_IN_LINE (the guest's game says it made way, not that the host
// left) and the room open again for the next in line as after any match (its watchers follow, as with a Play again).
// Nobody in the line, or a lobby that doesn't say: as before, the loser's Start plays on.
void Online::line_poll()
{
	if (!persist || !is_host || random || !rooms || key.empty() || ph != Phase::playing || !session || session->state() != vfnet::Session::State::running) return;
	if (make_way_at > 0) {
		if (now < make_way_at || session->interrupted()) return;   // (not while the guest's cut off: its game told why, not "stopped")
		make_way_at = 0;
		const std::string who = opponent();
		log_line("someone in the room's line: " + who + " makes way for them");
		ended(tr::line(tr::MADE_WAY_HOST, { { "name", who } }));
		session->quit(QUIT_NEXT_IN_LINE);   // (its ended event, next: the room open again, as after any match)
		return;
	}
	const bool decided = both_in && score.players() != 3;
	if (!decided) decided_at = 0;
	else if (decided_at <= 0) {
		decided_at = now;
		line_at = now;
		line_said = -2;
	}
	if (line_job && line_job->done) {
		vfnet::json::Value v;
		const bool ok = line_job->reply.status == 200 && vfnet::json::parse(line_job->reply.body, v) && v["queue"].kind == vfnet::json::Value::number;
		const int n = ok ? int(std::clamp(v["queue"].n, 0.0, 99.0)) : -1;
		line_job.reset();
		const double asked_for = line_for;   // (the decided match it was asked for: its answer holds though the loser's Start came first)
		line_for = 0;
		if (asked_for > 0 && n != line_said) log_line("the match decided: " + (n < 0 ? std::string("the room's line not known (the lobby didn't say): the loser's Start plays on") :
		                             n == 0 ? std::string("nobody in the room's line: the loser's Start plays on") : std::to_string(n) + " in the room's line: the guest makes way"));
		if (asked_for > 0) line_said = n;
		if (n > 0 && asked_for > 0) make_way_at = std::max(now + MAKE_WAY_SAID_MS, asked_for + MAKE_WAY_AFTER_MS);
		return;
	}
	if (decided_at > 0 && !line_job && now >= line_at) {
		line_at = now + LINE_ASK_MS;
		line_for = decided_at;
		line_job = fetch("POST", lobby_url("/v1/hold"), "{\"code\":" + vfnet::json::quote(code) + ",\"key\":" + vfnet::json::quote(key) + "}", 5000, 4096);
	}
}

void Online::feed_poll()
{
	for (FeedSlot &f : feed_slots)
		if (f.job && f.job->done) {   // (the lobby's answer: what it has, how many watch)
			vfnet::json::Value v;
			const vfnet::http::Reply &r = f.job->reply;
			if (r.status == 200) snapper.heard(now - f.at, now);   // (the lobby's round trip, for the snapshot's pace)
			const bool ok = r.status == 200 && vfnet::json::parse(r.body, v) && (f.up.start ? v["ok"].kind == vfnet::json::Value::boolean : v["has"].kind == vfnet::json::Value::number);
			const double has = v["has"].n;
			feed.done(f.up, ok, has < 0 ? vfnet::watch::NONE : uint32_t(std::clamp(has, 0.0, 1e9)), int(std::clamp(v["watchers"].n, 0.0, 1e7)), now);
			if (ok) feed.interval_ms = feed_every(v);   // (nobody watching, or the lobby busy: sending less often)
			if (ok && v["snap"].kind == vfnet::json::Value::boolean && v["snap"].b) snapper.want(now);   // (a watcher come late)
			if (lobby_off(v)) { f.job.reset(); return; }
			if (!ok && feed.failed()) log_line("watching: the lobby wasn't reached for a minute: this match can't be watched any more (it goes on)");
			f.job.reset();
		}
	if (persist && is_host && ph == Phase::playing && !key.empty()) {   // (a room that stays: still there, its match on)
		vfnet::http::Reply ignored;
		if (!random && !room_ws_failed) while (room_ws_poll(ignored)) {}   // (its socket kept: it holds the room; what comes on it means nothing now)
		if (!room_ws_open() && now >= hold_at) {   // (no socket: held over HTTPS, every 15 s)
			hold_at = now + 15000;
			farewell(lobby_url("/v1/hold"), "{\"code\":" + vfnet::json::quote(code) + ",\"key\":" + vfnet::json::quote(key) + "}");
		}
	}
	// (the snapshot's parts, paced by the Snapper: each on a connection of its own kept open, two on their way at most)
	for (SnapSlot &u : snap_slots)
		if (u.job && u.job->done) {
			const bool ok = u.job->reply.status == 200;
			snapper.done(u.part, ok, now - u.at, now);
			if (!ok) log_line("watching: a part of the snapshot wasn't taken (" + std::to_string(u.job->reply.status) + ")");
			u.job.reset();
		}
	for (SnapSlot &u : snap_slots) {
		if (u.job || !feed.on() || wid.empty() || !snapper.next(now, u.part)) continue;
		u.at = now;
		if (!u.client) u.client = std::make_shared<vfnet::http::Client>();
		auto job = std::make_shared<Fetch>();
		const std::string url = lobby_url("/v1/watch/snap?w=" + wid + "&k=" + wkey + "&m=" + hex64(u.part.match) + "&f=" + std::to_string(u.part.frame) +
		                                  "&i=" + std::to_string(u.part.index) + "&n=" + std::to_string(u.part.count));
		std::thread([job, client = u.client, url, body = std::string(u.part.body.begin(), u.part.body.end())] {
			job->reply = client->request("POST", url, body, 20000, 4096);
			job->done = true;
		}).detach();
		u.job = job;
	}
	if (snapper.failed != snap_failed_logged) {
		const bool slow = snapper.aborted != snap_aborted_logged;
		snap_failed_logged = snapper.failed;
		snap_aborted_logged = snapper.aborted;
		log_line(std::string("watching: the snapshot let go") + (slow ? ": at its pace it wouldn't be sent in time" : "") + " (a watcher come late catches up from the match's start)");
	}
	if (snapper.sent != snap_logged) {
		snap_logged = snapper.sent;
		char b[220];
		snprintf(b, sizeof b, "watching: a snapshot for a watcher come late, frame %u: %.1f MB, %.2f MB packed; copied in %.0f ms, packed in %.0f ms (on its own thread), sent in %.1f s",
		         snapper.last_frame, double(snapper.last_raw) / 1e6, double(snapper.last_packed) / 1e6, snapper.last_copy_ms, snapper.last_pack_ms, snapper.last_upload_ms / 1000.0);
		log_line(b);
	}
	if (feed.on() && !wid.empty() && !feed_ws && !feed_ws_failed)   // (the host's WebSocket: the uploads on it, from now on)
		feed_ws = std::make_shared<vfnet::http::Socket>(lobby_url("/v1/watch/feed?w=" + wid + "&k=" + wkey));
	if (feed_ws) {
		const vfnet::http::Socket::State fs = feed_ws->state();
		vfnet::http::Socket::Message msg;
		while (feed_ws->take(msg)) {   // (the answer to the last upload, as a POST's; or the lobby's word that a watcher came)
			if (msg.binary) continue;
			vfnet::json::Value v;
			const bool parsed = vfnet::json::parse(msg.data, v);
			if (parsed && v["snap"].kind == vfnet::json::Value::boolean && v["snap"].b) snapper.want(now);   // (a watcher come late: a snapshot)
			if (parsed && v["wake"].kind == vfnet::json::Value::boolean && v["wake"].b) {   // (sent at once, not at the next idle upload)
				feed.interval_ms = feed_every(v);
				continue;
			}
			if (!feed_ws_waiting) continue;   // (nothing asked)
			if (parsed) snapper.heard(now - feed_ws_sent, now);   // (the lobby's round trip, for the snapshot's pace)
			const bool ok = parsed && (feed_ws_up.start ? v["ok"].kind == vfnet::json::Value::boolean : v["has"].kind == vfnet::json::Value::number);
			const double has = v["has"].n;
			feed.done(feed_ws_up, ok, has < 0 ? vfnet::watch::NONE : uint32_t(std::clamp(has, 0.0, 1e9)), int(std::clamp(v["watchers"].n, 0.0, 1e7)), now);
			if (ok) feed.interval_ms = feed_every(v);
			feed_ws_waiting = false;
			if (lobby_off(v)) return;
		}
		if (fs == vfnet::http::Socket::State::closed || (feed_ws_waiting && now - feed_ws_sent > 3000)) {   // (refused, gone, or too slow: the HTTPS way)
			log_line("watching: the host's WebSocket " + (fs == vfnet::http::Socket::State::closed ? "closed (" + feed_ws->error() + ")" : std::string("too slow")) + ": sending over HTTPS");
			if (feed_ws_waiting) feed.done(feed_ws_up, false, 0, 0, now);
			feed_ws_waiting = false;
			std::thread([w = std::move(feed_ws)] {}).detach();   // (let go on a thread: never a wait here)
			feed_ws_failed = true;
		} else {
			if (fs == vfnet::http::Socket::State::open && !feed_ws_waiting && feed.next(now, feed_ws_up)) {
				feed_ws->send(std::string(feed_ws_up.body.begin(), feed_ws_up.body.end()));
				feed_ws_waiting = true;
				feed_ws_sent = now;
			}
			return;   // (connecting, or sending on it: not over HTTPS as well)
		}
	}
	for (FeedSlot &f : feed_slots) {   // (each upload on a connection of its own, kept open: no new one, and its TLS, ten times a second)
		if (f.job || !feed.next(now, f.up)) continue;
		if (!f.client) f.client = std::make_shared<vfnet::http::Client>();
		auto job = std::make_shared<Fetch>();
		const std::string url = lobby_url(std::string("/v1/watch/") + (f.up.start ? "start" : "push") + "?w=" + wid + "&k=" + wkey), body(f.up.body.begin(), f.up.body.end());
		std::thread([job, client = f.client, url, body] { job->reply = client->request("POST", url, body, 3000, 4096); job->done = true; }).detach();
		f.job = job;
		f.at = now;
		break;   // (one a pass)
	}
	// (the guest: how many watch, asked once a minute while the figures at the top are shown; only shown)
	if (!is_host && !wid.empty() && ph == Phase::playing) {
		if (count_job && count_job->done) {
			vfnet::json::Value v;
			if (count_job->reply.status == 200 && vfnet::json::parse(count_job->reply.body, v)) guest_watchers = int(std::clamp(v["watchers"].n, 0.0, 1e7));
			count_job.reset();
		}
		if (!count_job && now >= count_at && now - cells_at < 2000) {
			count_at = now + 60000;
			count_job = fetch("GET", lobby_url("/v1/watch/count?w=" + wid), "", 5000, 4096);
		}
	}
}

void Online::feed_last()
{
	if (!feed.on()) return;
	// (uploads still on their way: let go, their answers not waited for (each on its own thread and connection, a new
	// connection for the next match's), so the match's over is said all the same: its watchers move on to the next
	// match at once, not left on this one if the next begins before the lobby took this one for over)
	for (FeedSlot &f : feed_slots)
		if (f.job) { feed.done(f.up, false, 0, 0, now); f.job.reset(); f.client.reset(); }
	feed.over();
	feed.interval_ms = 0;
	vfnet::watch::Feed::Upload u;
	if (feed.next(now, u)) farewell(lobby_url("/v1/watch/push?w=" + wid + "&k=" + wkey), std::string(u.body.begin(), u.body.end()));
}

bool Online::watch(const OnlineSettings &s, const std::string &c, tr::line &error)
{
	const std::string w = online_menu::clean_code(c);
	if (w.size() != 6) { error = tr::WATCH_CODE_BAD; return false; }
	if (identity.game.empty()) { error = tr::ONLINE_NOT_READY; return false; }
	stop();
	last = {};
	failure.clear();
	fail_step = Step::none;
	note.clear();
	random = false;
	tried = Try::watch;
	watch_tried = w;
	started_with = s;
	lobby = s.lobby.empty() ? lobby_default() : s.lobby;
	if (lobby.empty()) { error = tr::NO_LOBBY; return false; }
	if (lobby.rfind("https://", 0) != 0 && !lobby_on_this_machine(lobby)) { error = tr::LOBBY_NOT_HTTPS; return false; }
	watch_begin(w);
	return true;
}

void Online::watch_begin(const std::string &w)
{
	if (ph != Phase::off || session) stop_activity();
	wid = w;
	watch_sid = hex64(vfnet::watch::new_match_id());
	watch_match = watch_next = 0;
	watch_frame_was = 0; watch_frame_at = now; catch_t0 = 0;
	watch_catch_frame = 0; watch_catch_at = 0;
	snap_off = false;
	watch_gone = false;
	seen_at = -1e18;
	watch_since = watch_heard = now;
	watch_live_ok = true;
	over_at = 0;
	watch_shown = watch_quick = false;
	watch_watchers = watch_restarts = 0;
	watch_restarted = 0;
	watch_meta = {};
	score = {};
	is_host = false;
	rooms = false;
	ph = Phase::watching;
	log_line("watching " + watch_code());
}

void Online::watch_failed(const tr::line &why)
{
	log_line("watching " + watch_code() + ": " + why.en());
	if (r2) {   // (a Rooms 2 room's line: still in it; watched again in a moment, the room's next match)
		stop_activity();
		r2->watch_retry_at = now + 5000;
		return;
	}
	const std::string tried_code = wid;
	stop();
	failure = why;
	fail_step = Step::none;
	tried = Try::watch;
	watch_tried = tried_code;
	notices.push_back({ Notice::refused, why });
}

void Online::watch_over(const tr::line &why)
{
	if (r2) {   // (a Rooms 2 room's line: its next match watched as it comes)
		log_line("watching " + watch_code() + ": " + why.en() + " (still in the room's line)");
		stop_activity();
		r2->watch_retry_at = now + 1000;
		return;
	}
	LastMatch m;
	m.any = m.watched = true;
	m.why = why;
	for (int p = 0; p < 2; p++) {
		m.name[p] = player_name(p);
		m.country[p] = player_country(p);
		m.wins[p] = spec ? spec->info().wins[p] : 0;
	}
	m.seconds = int((now - watch_since) / 1000);
	m.watch = wid;
	log_line("watching " + watch_code() + ": " + why.en());
	stop();
	last = m;
	notices.push_back({ Notice::ended, why });
}

// The match's start, if this game can run it as the players do: the same game, ROM and terms (as a guest's)
bool Online::watch_start(const vfnet::watch::Start &st, tr::line &why)
{
	if (st.meta.game != identity.game) { why = st.meta.game == "vf3tb" ? tr::WATCH_IS_TEAM_BATTLE : tr::WATCH_IS_REVISION_D; return false; }
	if (st.meta.content != hex64(identity.content)) { why = tr::WATCH_OTHER_ROM; return false; }
	if (!use_terms(st.meta.terms)) { why = tr::line(tr::WATCH_OTHER_VERSION, { { "version", online_menu::clean_name(st.meta.build) } }); return false; }
	{   // (a looks match's: both players' looks from its start blob; Customize's patches on for a snapshot's. A match this
		// game played before left its own extras in the adapter: never a watched one's, whose looks are its blob's alone (a
		// match with none watched after a looks match played in a room went on with those looks, and out of step at once)
		adapter.own_extra.clear();
		adapter.their_extra.clear();
		vf3net::Terms m;
		adapter.watch_looks = vf3net::terms_of(st.meta.terms, identity.build, pool, tb, m) && m.looks;
		if (adapter.watch_looks && board.set_customize(true) == 0) { why = tr::line(tr::WATCH_OTHER_VERSION, { { "version", online_menu::clean_name(st.meta.build) } }); return false; }
	}
	watch_meta = st.meta;
	if (r2) { r2->watch_epoch = r2->epoch; r2->watch_started_at = now; }   // (a Rooms 2 room's: the seat it came in, its streak shown over it)
	score = {};
	adapter.mute = true;   // (catching up unseen: its sound dropped)
	if (adapter.settle) adapter.settle();
	if (!spec->start(st)) { why = tr::WATCH_START_BAD; return false; }
	log_line("watching " + online_menu::clean_name(st.meta.name[0]) + " vs " + online_menu::clean_name(st.meta.name[1]) + " (" + st.meta.terms + ")");
	return true;
}

std::string Online::watch_status() const
{
	if (ph != Phase::watching) return "";
	if (!spec) return watch_match ? std::string(tr::WATCH_GETTING) : tr::fill(tr::WATCH_LOOKING, { { "code", watch_code() } });
	if (watch_ended()) return tr::WATCH_BETWEEN;   // (over, or no more of it at the lobby: their next one waited for)
	switch (spec->state()) {
	case vfnet::watch::Spectator::State::waiting:
	case vfnet::watch::Spectator::State::starting: return tr::WATCH_STARTING;
	case vfnet::watch::Spectator::State::catching_up: return spec->total() ? tr::fill(tr::WATCH_CATCHING_UP, { { "pct", std::to_string(watch_progress()) } }) : std::string(tr::WATCH_STARTING);   // (6h: no 0% before its frames are known)
	case vfnet::watch::Spectator::State::buffering: return tr::WATCH_BUFFERING;
	case vfnet::watch::Spectator::State::over: return tr::WATCH_BETWEEN;
	default: return tr::WATCH_ON;
	}
}

bool Online::watch_ended() const
{
	if (!spec) return false;
	if (spec->state() == vfnet::watch::Spectator::State::over) return true;
	// (gone at the lobby: what came of it run first, its buffer's worth)
	return watch_gone && now - watch_got_at > 1000 + spec->buffer_ms();
}

int Online::watch_step() const
{
	if (!spec) return 0;
	switch (spec->state()) {
	case vfnet::watch::Spectator::State::waiting:
	case vfnet::watch::Spectator::State::starting: return 1;
	case vfnet::watch::Spectator::State::catching_up: return watch_shown ? 3 : 2;
	default: return watch_shown ? 3 : 2;
	}
}

// (6h, the owner's test: "Catching up 0%" on the room's versus screen with the watched match over, or the next one's frames not
// come yet: a percentage only while its frames are being run to the live one; else what the watch is doing, said)
uint32_t Online::watch_behind() const
{
	return spec && spec->total() > spec->frame() ? spec->total() - spec->frame() : 0;
}

bool Online::watch_catching() const
{
	return spec && spec->state() == vfnet::watch::Spectator::State::catching_up && spec->total() > 0 && !watch_ended();
}

int Online::watch_progress() const
{
	if (!spec || !spec->total()) return 0;
	return int(std::clamp(100.0 * double(spec->frame()) / double(spec->total()), 0.0, 100.0));
}

void Online::watch_poll()
{
	using vfnet::watch::Spectator;
	// (here every 15 s, every 2 till a match is on: the lobby counts the watchers, says which match is on and
	// whether it's a Quick match's)
	if (seen_job && seen_job->done) {
		vfnet::json::Value v;
		const vfnet::http::Reply r = seen_job->reply;
		seen_job.reset();
		const bool said = r.status >= 400 && vfnet::json::parse(r.body, v);
		// (watching switched off at the lobby, or an older lobby without it: said plainly)
		if (said && ((r.status == 503 && v["error"].str() == "off") || (r.status == 404 && v["error"].str() == "bad"))) { watch_failed(tr::WATCH_OFF); return; }
		if (r.status == 404 && !watch_match) { watch_failed(tr::line(tr::WATCH_NOTHING, { { "code", watch_code() } })); return; }
		if (said && r.status == 429 && v["error"].str() == "full") { watch_failed(tr::WATCH_FULL); return; }   // (400 watching already)
		if (said && r.status == 429 && v["error"].str() == "busy") { watch_failed(tr::WATCH_BUSY); return; }   // (too many watching, all matches together)
		if (r.status != 0) watch_heard = now;
		else if (now - watch_heard > 20000) { watch_failed(tr::WATCH_LOBBY_GONE); return; }   // (the lobby gone: said once, plainly; the players go on)
		if (r.status == 200 && vfnet::json::parse(r.body, v)) {
			// (the lobby busy: no stream for this one, the frames asked for less often)
			watch_live_ok = v["live"].kind != vfnet::json::Value::boolean || v["live"].b;
			if (v["poll_ms"].kind == vfnet::json::Value::number && spec) spec->ask_every(std::clamp(v["poll_ms"].n, 500.0, 10000.0));
			if (!watch_live_ok) stream_stop();
			watch_watchers = int(std::clamp(v["watchers"].n, 0.0, 1e7));
			watch_quick = v["random"].kind == vfnet::json::Value::boolean && v["random"].b;
			const std::string m = v["match"].str();
			if (m.size() == 16) watch_next = strtoull(m.c_str(), nullptr, 16);
		}
	}
	if (!seen_job && now >= seen_at) {
		seen_at = now + (spec && !watch_ended() ? 15000 : 2000);
		seen_job = fetch("POST", lobby_url("/v1/watch/seen?w=" + wid + "&s=" + watch_sid), "", 5000, 4096);
	}
	if (spec && spec->have() != watch_got) { watch_got = spec->have(); watch_got_at = now; }
	// a match on: the first, or the next once one's done with (a Play again: the same watch code). The one watched is
	// done with once it's over; or, a newer one on, once it's gone at the lobby (the newer one in its place: none of it
	// to be had, and maybe no word that it ended), or no frames of it came for a few seconds (a socket told only of the
	// newer one's), either way what came of it run first
	const bool newer = watch_next && watch_next != watch_match;
	if (newer && (!spec || watch_ended() || ((watch_gone || now - watch_got_at > 3000) && now - watch_got_at > 1000 + spec->buffer_ms()))) {
		if (spec) log_line("watching " + watch_code() + ": their next match" + (watch_ended() ? "" : watch_gone ? " (the lobby has no more of the last)" : " (no more frames of the last)"));
		if (watch_next != watch_restarted) watch_restarts = 0;   // (a Rooms 2 watch's later match: its own one start again)
		watch_match = watch_next;
		Spectator::Config c;
		c.buffer_min_ms = WATCH_BUFFER_MIN_MS;
		stream_stop();
		spec = std::make_unique<Spectator>(adapter, c);
		spec->on_catch_up = [this](bool on) { adapter.mute = on || !watch_shown; };   // (catching up, unseen: no sound, then none late)
		watch_job.reset();
		snap_ask.reset();
		snap_get.reset();
		snap_step = 0;
		snap_fetched = false;
		snap_old = -1;
		watch_shown = false;
		watch_gone = false;
		dsp_near = false;
		watch_got = 0;
		watch_got_at = spec_at = now;
		over_at = 0;
	}
	// (hotfix 4) a room's watcher: while the next pair connects no match is on (the one watched over, or one that will never
	// run on: the lobby's frames of it may stop short of its end), so none begun, the room's Connecting screen in its place,
	// and the next one taken from its start; and one shown that stands still 6 s (no frame) let go the same way, never a
	// frozen picture
	if (r2 && spec) {
		const uint32_t f = spec->frame();
		if (f != watch_frame_was) { watch_frame_was = f; watch_frame_at = now; }
		const bool stuck = watch_shown && now - watch_frame_at > 6000;
		// (6c: never one not shown yet: at a handover that's the next pair's match, its start on its way (the gate's VF2
		// explore lost it so, and waited for good); a joiner's old match caught up behind the versus screen ends by itself)
		if ((r2->phase == "CONNECTING" && watch_ended()) || stuck) {   // (one shown runs to its end first)
			log_line("watching " + watch_code() + (stuck ? ": no frame for 6 s: let go" : ": the next pair connecting: the last match let go"));
			stream_stop();
			spec.reset();
			watch_job.reset();
			snap_ask.reset();
			snap_get.reset();
			watch_shown = false;
			// (its id: the next one's, when it comes, a newer one. Stuck in a match still on (the host's frames held up): the same
			// one again from its start, caught up behind the versus screen, never the next match waited for meanwhile)
			watch_match = stuck && r2->phase == "PLAYING" && !watch_ended() ? 0 : watch_next;
			adapter.mute = true;
		}
	}
	// (release, N.Amel's "Catching up 0%" for good: a room's watch that doesn't get going while the table's match is on (no
	// frame caught up in 30 s, or no match to catch up with at all) let go, said, and not begun again by itself: the room's
	// page, its WATCH button to try again)
	if (r2) {
		const uint32_t f = spec ? spec->frame() : 0;
		if (watch_shown || r2->phase != "PLAYING" || (spec && f != watch_catch_frame) || !watch_catch_at) { watch_catch_frame = f; watch_catch_at = now; }
		else if (now - watch_catch_at > WATCH_GIVE_UP_MS) {
			log_line("watching " + watch_code() + ": no frame caught up in " + std::to_string(int(WATCH_GIVE_UP_MS / 1000)) + " s (" +
			         (spec ? "at frame " + std::to_string(f) + " of the lobby's " + std::to_string(spec->total()) : std::string("no match had")) + "): let go");
			r2->want_watch = false;
			stop_activity();
			notices.push_back({ Notice::watch_failed, tr::line(tr::ROOM2_WATCH_FAILED) });
			return;
		}
	}
	if (!spec) {
		if (adapter.dsp_skip) adapter.dsp_skip(false);   // (no catch-up: the DSP as ever)
		if (!r2 && now - watch_since > 120000) watch_failed(tr::line(tr::WATCH_NONE_STARTED, { { "code", watch_code() } }));
		return;
	}
	switch (spec->state()) {
	case Spectator::State::out_of_step:   // (once: from the match's start again, quietly; a second time, said)
		if (spec->snapped_at() || snap_fetched) snap_off = true;   // (from a snapshot, or one it couldn't load: again from the match's start, without one)
		if (watch_restarts++ == 0) { log_line("watching: " + spec->why + " From the start again"); stream_stop(); spec.reset(); watch_restarted = watch_match; watch_match = 0; return; }
		watch_failed(tr::WATCH_OUT_OF_STEP); return;
	case Spectator::State::failed: watch_failed(spec->why); return;
	case Spectator::State::waiting:
	case Spectator::State::starting:   // (its start, or its first frames, not had in two minutes: no match there to watch)
		if (!watch_gone && now - spec_at > 120000) { watch_failed(tr::line(tr::WATCH_NONE_STARTED, { { "code", watch_code() } })); return; }
		break;
	default: break;
	}
	if (watch_ended()) {
		if (!over_at) over_at = now;
		if (now - over_at > 45000) { watch_over(tr::WATCH_MATCH_OVER); return; }   // (no next one: back to the Online screen)
	}
	snap_poll();     // (a late watcher: the host's snapshot, the match from there)
	if (ph != Phase::watching || !spec) return;
	if (!snap_holds()) stream_poll();   // (the frames as they come, once its start's in)
	if (ph != Phase::watching) return;   // (told watching's off on its socket: stopped)
	// the lobby asked for what's next: the start, the frames from where this one is
	if (watch_job && watch_job->done) {
		const std::shared_ptr<Fetch> j = watch_job;
		watch_job.reset();
		const bool ok = j->reply.status == 200;
		if (j->reply.status != 0) watch_heard = now;
		if (vfnet::json::Value e; j->reply.status == 404 && vfnet::json::parse(j->reply.body, e) && e["error"].str() == "no_match" && !watch_gone) {
			watch_gone = true;   // (the lobby has none of it now: another in its place, or the host's long gone)
			log_line("watching " + watch_code() + ": the lobby has no more of this match");
		}
		const std::vector<uint8_t> b(j->reply.body.begin(), j->reply.body.end());
		if (watch_want == "start") {
			vfnet::watch::Start st;
			if (ok && vfnet::watch::decode(b, st)) {
				tr::line why;
				if (!watch_start(st, why)) { watch_failed(why); return; }
			}
		} else if (watch_want == "frames") {
			vfnet::watch::Reply r;
			if (ok && vfnet::watch::decode_reply(b, r)) {
				spec->reply(r, now);
				watch_watchers = int(r.watchers);
			}
		}
		spec->answered(now);
	}
	if (!watch_job && !watch_gone) {
		const std::string w = spec->want(now);
		if (!w.empty() && !(w == "frames" && snap_holds())) {   // (the frames from the snapshot's, if there's one)
			spec->asked(now);
			watch_want = w;
			const std::string q = "?w=" + wid + "&m=" + hex64(watch_match);
			if (w == "start") watch_job = fetch("GET", lobby_url("/v1/watch/start" + q), "", 10000, vfnet::watch::MAX_START + 8192);
			else if (w == "frames") watch_job = fetch("GET", lobby_url("/v1/watch/frames" + q + "&from=" + std::to_string(spec->ask_from())), "", 3000, 64 << 10);
		}
	}
	// (the log every 10 s: how it's going, what a report needs)
	if (watch_shown && now - logged_at >= 10000) {
		logged_at = now;
		char b[200];
		snprintf(b, sizeof b, "watching: frame %u of the lobby's %u, %.1f s behind, %u of the players' hashes matched, %d watching, %llu frames run unseen",
		         spec->frame(), spec->total(), spec->behind_s(), spec->hashes_checked, watch_watchers, (unsigned long long)spec->frames_unseen);
		log_line(b);
	}
}

// A watcher come late (the lobby has more than a few seconds of the match): the host's snapshot, if its game makes
// them (the start's meta says), asked for once its start's in; the frames held off till the lobby says (one there:
// fetched, then loaded, the frames from its frame on). One being made: asked again each second, the match caught up
// from its start meanwhile, and taken when it comes if it's still well ahead (not once caught up). None, or one that
// isn't taken: the match from its start, as ever. Its bytes inflated and checked on the fetch's own thread
struct Online::SnapGet
{
	std::atomic<bool> done{ false };
	int status = 0;
	bool ok = false;
	size_t bytes = 0;
	vfnet::watch::Snap snap;
};

void Online::snap_poll()
{
	using vfnet::watch::Spectator;
	if (!spec || snap_step == 3) return;
	const Spectator::State st = spec->state();
	if (st == Spectator::State::waiting || st == Spectator::State::failed || st == Spectator::State::out_of_step || st == Spectator::State::over) return;   // (its start first)
	const std::string q = "/v1/watch/snap?w=" + wid + "&m=" + hex64(watch_match);
	auto get = [&](int f) {
		snap_step = 2;
		snap_fetched = true;
		snap_get = std::make_shared<SnapGet>();
		const std::string url = lobby_url(q + "&f=" + std::to_string(f));
		const auto [least, most] = adapter.snap_state_bytes();   // (this build's states' lengths: nothing else inflated)
		std::thread([g = snap_get, url, least, most] {
			const vfnet::http::Reply r = vfnet::http::request("GET", url, "", 60000, vfnet::watch::MAX_SNAP + 4096);
			g->status = r.status;
			g->bytes = r.body.size();
			g->ok = r.status == 200 && vfnet::watch::decode_snap(std::vector<uint8_t>(r.body.begin(), r.body.end()), g->snap, least, most);
			g->done = true;
		}).detach();
	};
	if (snap_step == 0) {
		if (snap_off || !watch_meta.snap) { snap_step = 3; return; }   // (an older host's game: none)
		snap_step = 1;
		snap_since = now;
		snap_ask = fetch("GET", lobby_url(q), "", 5000, 4096);
		return;
	}
	if (snap_step == 4 && !snap_ask && now >= snap_ask_at) snap_ask = fetch("GET", lobby_url(q), "", 5000, 4096);
	if ((snap_step == 1 || snap_step == 4) && snap_ask && snap_ask->done) {
		vfnet::json::Value v;
		const bool ok = snap_ask->reply.status == 200 && vfnet::json::parse(snap_ask->reply.body, v);
		snap_ask.reset();
		const int f = ok && v["frame"].kind == vfnet::json::Value::number ? int(std::clamp(v["frame"].n, -1.0, 1e9)) : -1;
		const bool pending = ok && v["pending"].kind == vfnet::json::Value::boolean && v["pending"].b;
		const bool ahead = f >= 0 && uint32_t(f) > spec->frame() + 600;   // (ten seconds or more ahead of this one: worth it)
		if (f >= 0 && !pending && ahead) get(f);
		else if (pending && !watch_shown && now - snap_since < 90000) { snap_old = f; snap_step = 4; snap_ask_at = now + 1000; }   // (till it's caught up from the start meanwhile)
		else if (pending && snap_old >= 0 && uint32_t(snap_old) > spec->frame() + 600) get(snap_old);   // (still coming: the last one; none, as when switched off, means none)
		else {
			snap_step = 3;
			log_line(std::string("watching: ") + (pending ? "caught up from the start before the snapshot came" : ok ? "no snapshot needed" : "no snapshot (the lobby has none)") + ": the match from its start");
		}
		return;
	}
	if (snap_step == 2 && snap_get && snap_get->done) {
		const std::shared_ptr<SnapGet> g = snap_get;
		snap_get.reset();
		snap_step = 3;
		if (!g->ok) { log_line("watching: the snapshot couldn't be had (" + std::to_string(g->status) + "): the match from its start"); return; }
		if (watch_shown) { log_line("watching: caught up from the start before the snapshot came"); return; }   // (no jump in what's shown)
		const uint32_t was = spec->frame();
		if (spec->snapshot(g->snap)) {
			char b[220];
			snprintf(b, sizeof b, "watching: from the host's snapshot at frame %u (%.2f MB, %.1f s after asking): the match from there, not from its start (this one was at frame %u)",
			         g->snap.frame, double(g->bytes) / 1e6, (now - snap_since) / 1000.0, was);
			log_line(b);
			stream_stop();   // (the frames from its frame on)
			stream_retry = 0;
		} else
			log_line("watching: the host's snapshot wasn't taken (" + spec->why + ")" + (spec->state() == Spectator::State::out_of_step ? "" : ": the match from its start"));
	}
}

// The frames as they come (a watcher's): one response from the lobby that goes on as long as the match, read on a
// thread of its own, each message given to the watcher here as it's taken (its time the buffer's measure)
struct Online::Stream
{
	std::mutex lock;
	std::deque<std::vector<uint8_t>> messages;
	std::atomic<bool> stop{ false }, done{ false };
	int status = 0;
};

void Online::stream_stop()
{
	if (watch_ws) { std::thread([w = std::move(watch_ws)] {}).detach(); if (spec) spec->live = false; }
	if (!stream) return;
	stream->stop = true;   // (its thread lets go at its next piece, or the lobby's next "still here")
	stream.reset();
	if (spec) spec->live = false;
}

void Online::stream_poll()
{
	using vfnet::http::Socket;
	if (watch_ws) {
		Socket::Message msg;
		bool any = false;
		while (watch_ws->take(msg)) {
			any = true;
			if (msg.binary) {
				vfnet::watch::Reply r;
				if (spec && vfnet::watch::decode_reply(std::vector<uint8_t>(msg.data.begin(), msg.data.end()), r)) { spec->reply(r, now); watch_watchers = int(r.watchers); watch_ws_frames_at = now; }
			} else {   // (the lobby's word, as /seen's answer: how many watch, the match on, whether it's a Quick match's)
				vfnet::json::Value v;
				if (!vfnet::json::parse(msg.data, v)) continue;
				if (v["error"].str() == "off") { watch_failed(tr::WATCH_OFF); return; }   // (watching switched off at the lobby)
				watch_watchers = int(std::clamp(v["watchers"].n, 0.0, 1e7));
				watch_quick = v["random"].kind == vfnet::json::Value::boolean && v["random"].b;
				const std::string mm = v["match"].str();
				if (mm.size() == 16) watch_next = strtoull(mm.c_str(), nullptr, 16);
			}
		}
		if (any) watch_heard = now;
		const Socket::State ws = watch_ws->state();
		if (ws == Socket::State::closed) {   // (refused: the lobby busy, the edge's pieces asked; gone: again in a moment)
			const int st = watch_ws->status();
			log_line("watching: the WebSocket " + std::string(st == 429 ? "wasn't taken (busy)" : "ended (" + watch_ws->error() + ")") + ": asking over HTTPS meanwhile");
			std::thread([w = std::move(watch_ws)] {}).detach();
			if (st != 101) watch_ws_failed = true;   // (never taken: refused, or no WebSocket through this network: the HTTPS stream)
			else stream_retry = now + 3000;          // (it was open and ended: a new one in a moment)
			if (spec) spec->live = false;
			return;
		}
		if (ws == Socket::State::open) {
			// (no frames on it for 45 s, longer than the host's slowest pace: asked for over HTTPS meanwhile, once a
			// second, whose answer says if the match is over; the lobby tells a socket only of new frames, so a match
			// that ended with none, or whose host's game closed, would otherwise hold this watcher on its last picture)
			if (spec) spec->live = now - watch_ws_frames_at < 45000;
			seen_at = std::max(seen_at, now + 15000);   // (counted by its socket: no /seen while it's open)
		}
		return;
	}
	if (stream) {
		std::deque<std::vector<uint8_t>> got;
		{
			std::lock_guard<std::mutex> l(stream->lock);
			got.swap(stream->messages);
		}
		for (const std::vector<uint8_t> &m : got) {
			vfnet::watch::Reply r;
			if (!m.empty() && vfnet::watch::decode_reply(m, r) && spec) { spec->reply(r, now); watch_watchers = int(r.watchers); }
		}
		if (!got.empty()) watch_heard = now;
		if (stream->done) {   // (ended: the lobby's too busy, or the connection went: asked for by the frames meanwhile, a stream again soon)
			stream_retry = now + (stream->status == 429 ? 60000 : 3000);
			log_line(std::string("watching: the stream ended (") + std::to_string(stream->status) + "): asking for the frames meanwhile");
			stream_stop();
		}
		return;
	}
	if (!spec || !watch_live_ok || now < stream_retry || spec->state() == vfnet::watch::Spectator::State::waiting || spec->state() == vfnet::watch::Spectator::State::starting ||
	    spec->state() == vfnet::watch::Spectator::State::over || watch_gone)
		return;
	if (!watch_ws_failed && watch_live_ok) {   // (a WebSocket first: hibernating at the lobby, the cheapest way; the HTTPS stream if it's refused)
		watch_ws = std::make_shared<Socket>(lobby_url("/v1/watch/ws?w=" + wid + "&m=" + hex64(watch_match) + "&from=" + std::to_string(spec->ask_from()) + "&s=" + watch_sid));
		watch_ws_frames_at = now;
		return;
	}
	auto box = std::make_shared<Stream>();
	const std::string url = lobby_url("/v1/watch/live?w=" + wid + "&m=" + hex64(watch_match) + "&from=" + std::to_string(spec->ask_from()) + "&s=" + watch_sid);
	std::thread([box, url] {
		std::vector<uint8_t> buf;
		const vfnet::http::Reply r = vfnet::http::stream(url, [box, &buf](const char *p, size_t n) {
			if (box->stop) return false;
			buf.insert(buf.end(), p, p + n);
			size_t at = 0;   // (each message: its length, then it; a length of 0, the lobby still there)
			while (buf.size() - at >= 4) {
				uint32_t len = 0;
				memcpy(&len, buf.data() + at, 4);
				if (len > (8u << 20)) return false;
				if (buf.size() - at - 4 < len) break;
				if (len) {
					std::lock_guard<std::mutex> l(box->lock);
					if (box->messages.size() > 4096) return false;   // (not being taken: let go)
					box->messages.emplace_back(buf.begin() + ptrdiff_t(at) + 4, buf.begin() + ptrdiff_t(at + 4 + len));
				}
				at += 4 + len;
			}
			buf.erase(buf.begin(), buf.begin() + ptrdiff_t(at));
			return true;
		}, 8000, 15000);
		box->status = r.status;
		box->done = true;
	}).detach();
	stream = box;
	spec->live = true;
}

// Enter code: what it is first (the lobby's peek), then a room open joined, a match on watched
bool Online::enter_code(const OnlineSettings &s, const std::string &c, tr::line &error)
{
	const std::string want = online_menu::clean_code(c);
	if (want.size() != 6) { error = tr::CODE_BAD; return false; }
	stop();
	last = {};
	failure.clear();
	fail_step = Step::none;
	started_with = s;
	lobby = s.lobby.empty() ? lobby_default() : s.lobby;
	if (lobby.empty()) { error = tr::NO_LOBBY; return false; }
	if (lobby.rfind("https://", 0) != 0 && !lobby_on_this_machine(lobby)) { error = tr::LOBBY_NOT_HTTPS; return false; }
	peek_code = want;
	code = want;
	tried = Try::join_room;
	rooms = true;   // (the Online screen's: joining a code, its room being found)
	ph = Phase::joining;
	st = Step::finding;
	peek_job = fetch("POST", lobby_url("/v1/peek"), "{\"code\":" + vfnet::json::quote(want) + "}", 8000, 4096);
	log_line("the code " + room_code() + ": asking the lobby what it is");
	return true;
}

void Online::peek_poll()
{
	if (!peek_job || !peek_job->done) return;
	const vfnet::http::Reply r = peek_job->reply;
	peek_job.reset();
	vfnet::json::Value v;
	const std::string c = peek_code;
	tr::line err;
	ph = Phase::off;
	st = Step::none;
	rooms = false;
	if (r.status == 200 && vfnet::json::parse(r.body, v) && v["state"].str() == "playing" && v["watch"].kind == vfnet::json::Value::boolean && v["watch"].b) {
		if (!watch(started_with, c, err)) { failure = err; notices.push_back({ Notice::refused, err }); }
		return;
	}
	if (r.status == 200 || r.status == 404) {   // (open, or not known to the lobby: joined, as the code's always been)
		if (!join_room(started_with, c, err)) { failure = err; notices.push_back({ Notice::refused, err }); }
		return;
	}
	failure = lobby_says(r, room_code(), identity.build);
	fail_step = Step::finding;
	tried = Try::join_room;
	notices.push_back({ Notice::refused, failure });
}

// ---- the rooms list ----

const std::vector<Online::RoomRow> &Online::rooms_list(const OnlineSettings &s, bool again)
{
	using namespace std::chrono;
	const double t = duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
	if (now == 0) now = t;
	if (rooms_job && rooms_job->done) {
		vfnet::json::Value v;
		const std::vector<RoomRow> had = std::move(rooms_rows);
		const int said_was = rooms_said;
		const bool watch_was = lobby_watch_on;
		const std::string region_was = rooms_region;
		rooms_rows.clear();
		if (rooms_job->reply.status == 200 && vfnet::json::parse(rooms_job->reply.body, v)) {
			rooms_fails = 0;
			// (what the lobby has on: an older one says nothing, and has neither rooms nor watching)
			lobby_watch_on = v["features"]["watch"].kind == vfnet::json::Value::boolean && v["features"]["watch"].b;
			for (const vfnet::json::Value &r : v["rooms"].items) {
				if (r["game"].str() != identity.game) continue;   // (this game's: Revision D's or Team Battle's)
				RoomRow row;
				if (r["v"].kind == vfnet::json::Value::number && r["v"].n == 2) {   // (a Rooms 2 room: its table, streak and line)
					row.v2 = true;
					row.playing = r["state"].str() == "playing";
					row.code = online_menu::clean_code(r["room2"]["code"].str());
					row.watch = online_menu::clean_code(r["room2"]["watch"].str());
					row.locked = r["locked"].kind == vfnet::json::Value::boolean && r["locked"].b;
					if (row.code.size() != 6) row.code.clear();
					if (row.watch.size() != 6) row.watch.clear();
					if (row.code.empty() && !row.locked) continue;
					row.room = online_menu::clean_room(r["name"].str());
					for (int p = 0; p < 2 && r["table"].items.size() > size_t(p); p++) {
						row.name[p] = online_menu::clean_name(r["table"].items[size_t(p)]["name"].str());
						row.country[p] = country(r["table"].items[size_t(p)]["country"].str());
					}
					if (row.name[0].empty() && !row.name[1].empty()) { std::swap(row.name[0], row.name[1]); std::swap(row.country[0], row.country[1]); }
					row.queue = int(std::clamp(r["line"].n, 0.0, 99.0));
					row.streak = int(std::clamp(r["streak"].n, 0.0, 9999.0));
					row.ping = int(std::clamp(r["ping"].n, 0.0, 1000.0));   // (its Max ping rule; none said, none)
					for (int p = 0; p < 2 && r["score"].items.size() == 2; p++) row.wins[p] = int(std::clamp(r["score"].items[size_t(p)].n, 0.0, 99.0));
					row.round = int(std::clamp(r["round"].n, 0.0, 99.0));
					row.watchers = int(std::clamp(r["watchers"].n, 0.0, 1e7));
					row.since = int(std::clamp(r["since"].n, 0.0, 1e7));
					const std::string reg2 = r["region"].str();
					row.region = reg2.size() == 2 ? reg2 : "";
					row.older = r["older"].kind == vfnet::json::Value::boolean && r["older"].b;
					if (row.playing && (row.name[0].empty() || row.name[1].empty())) row.playing = false;
					if (rooms_rows.size() < 100) rooms_rows.push_back(row);
					continue;
				}
				row.playing = r["state"].str() == "playing";
				row.code = online_menu::clean_code(r["code"].str());
				row.watch = online_menu::clean_code(r["watch"].str());
				row.locked = r["locked"].kind == vfnet::json::Value::boolean && r["locked"].b;
				row.quick = r["random"].kind == vfnet::json::Value::boolean && r["random"].b;
				if (row.code.size() != 6 || row.quick) row.code.clear();
				if (row.watch.size() != 6) row.watch.clear();
				if (row.quick && (!row.playing || row.watch.empty())) continue;
				if (row.code.empty() && row.watch.empty() && !row.locked) continue;
				if (!row.quick) row.room = online_menu::clean_room(r["name"].str());   // (the room's name: a room name's letters, 16 at most)
				row.queue = int(std::clamp(r["queue"].n, 0.0, 99.0));
				for (int p = 0; p < 2; p++) {
					const vfnet::json::Value &who = r[p ? "p2" : "p1"];
					row.name[p] = online_menu::clean_name(who["name"].str());
					row.country[p] = country(who["country"].str());
				}
				if (row.name[0].empty() || (row.playing && row.name[1].empty())) continue;
				for (int p = 0; p < 2 && r["score"].items.size() == 2; p++) row.wins[p] = int(std::clamp(r["score"].items[size_t(p)].n, 0.0, 99.0));
				row.round = int(std::clamp(r["round"].n, 0.0, 99.0));
				row.watchers = int(std::clamp(r["watchers"].n, 0.0, 1e7));
				row.since = int(std::clamp(r["since"].n, 0.0, 1e7));
				const std::string reg = r["region"].str();
				row.region = reg.size() == 2 ? reg : "";
				row.older = r["older"].kind == vfnet::json::Value::boolean && r["older"].b;
				if (rooms_rows.size() < 100) rooms_rows.push_back(row);
			}
			rooms_said = v["rooms"].kind == vfnet::json::Value::list ? 1 : 3;   // (no list: rooms off, or an older lobby)
			rooms_region = v["you"].str().size() == 2 ? v["you"].str() : rooms_region;
		} else {
			// (the lobby not reached: said at once with no rooms shown; a list from before kept through one miss, gone at
			// the second, never shown as if it were there still)
			rooms_said = 2;
			if (++rooms_fails < 2 && !had.empty()) rooms_rows = had;
		}
		// (the browser made again only when what it shows has changed: the rooms, or the lobby's state; their ages
		// alone, which change each time, aren't news)
		const auto same = [](const RoomRow &a, const RoomRow &b) {
			return a.playing == b.playing && a.older == b.older && a.locked == b.locked && a.quick == b.quick && a.room == b.room && a.code == b.code && a.watch == b.watch &&
			       a.name[0] == b.name[0] && a.name[1] == b.name[1] && a.country[0] == b.country[0] && a.country[1] == b.country[1] && a.region == b.region &&
			       a.wins[0] == b.wins[0] && a.wins[1] == b.wins[1] && a.round == b.round && a.watchers == b.watchers && a.queue == b.queue &&
			       a.v2 == b.v2 && a.streak == b.streak && a.ping == b.ping;
		};
		if (rooms_said != said_was || lobby_watch_on != watch_was || rooms_region != region_was || !std::equal(had.begin(), had.end(), rooms_rows.begin(), rooms_rows.end(), same))
			rooms_seen++;
		rooms_job.reset();
	}
	const std::string where = s.lobby.empty() ? lobby_default() : s.lobby;
	if (where.empty() || where == "none") {   // (no lobby in this build, or one turned off: said at once, not "looking" forever; soulafein83's, VF2 #40)
		rooms_job.reset();
		if (rooms_rows.empty() && rooms_said != 4) { rooms_said = 4; rooms_seen++; }   // (but rows already there -- the tests' made-up rooms -- are left alone)
		return rooms_rows;
	}
	if (!rooms_job && (again || t - rooms_at > 15000) && !identity.game.empty()) {
		rooms_at = t;
		if (rooms_said < 0 || rooms_said == 4) rooms_said = 0;   // (a lobby set after all: asking again)
		rooms_job = fetch("GET", where + "/v1/online", "", 8000, 1 << 20);
	}
	return rooms_rows;
}

namespace {

// The lobby's no, in words: what happened and what to do
// Two versions apart only by what's added on the online version: Dural on the select (Cheats: "+dural"), Team
// Battle 1 vs 1 (Game > Team Battle mode: "+1v1") or the stage select (Online > Settings: "+stage"): said so
tr::line options_apart(const std::string &theirs, const std::string &mine)
{
	const auto plain = [](std::string v) { const size_t at = v.find('+'); return at == std::string::npos ? v : v.substr(0, at); };
	const auto has = [](const std::string &v, const char *what) { return v.find(what) != std::string::npos; };
	if (plain(theirs) != plain(mine)) return {};
	if (has(theirs, "+dural") != has(mine, "+dural"))
		return has(theirs, "+dural") ? tr::APART_DURAL_THEIRS : tr::APART_DURAL_MINE;
	if (has(theirs, "+dural") && has(mine, "+dural") && has(theirs, vf3net::DURAL_FLAG) != has(mine, vf3net::DURAL_FLAG))
		return has(theirs, vf3net::DURAL_FLAG) ? tr::APART_DURAL_NEWER : tr::APART_DURAL_OLDER;
	if (has(theirs, "+1v1") != has(mine, "+1v1"))
		return has(theirs, "+1v1") ? tr::APART_TB_1V1 : tr::APART_TB_3V3;
	if (has(theirs, "+stage") != has(mine, "+stage"))
		return has(theirs, "+stage") ? tr::APART_STAGE_THEIRS : tr::APART_STAGE_MINE;
	return {};
}

// A refusal's "Your opponent has X, you have Y" or "The host has X, you have Y": the options' one if that's all it is
tr::line options_said(const std::string &text, const std::string &mine)
{
	for (const char *lead : { "Your opponent has ", "The host has " }) {
		const size_t at = text.find(lead), comma = text.find(", you have ");
		if (at == std::string::npos || comma == std::string::npos || comma < at) continue;
		const size_t from = at + strlen(lead);
		if (const tr::line d = options_apart(text.substr(from, comma - from), mine); !d.empty()) return d;
	}
	return text;   // (src/net's English: shown in the language on, tr::from_net)
}

tr::line lobby_says(const vfnet::http::Reply &r, const std::string &code, const std::string &mine)
{
	if (r.status == 0) return tr::ONLINE_DOWN;   // (what went wrong, in the log: this, plainly)
	vfnet::json::Value v;
	vfnet::json::parse(r.body, v);
	const std::string e = v["error"].str();
	if (e == "no_room") return tr::line(tr::LOBBY_NO_ROOM, { { "code", code } });
	if (e == "full") return tr::line(tr::LOBBY_ROOM_FULL, { { "code", code } });
	if (e == "version") {
		std::string theirs;
		for (char ch : v["host_version"].str())
			if (isalnum(uint8_t(ch)) || ch == '.' || ch == '-' || ch == '+' || ch == '_') theirs += ch;
		if (const tr::line d = options_apart(v["host_version"].str(), mine); !d.empty()) return d;
		if (theirs.empty()) return tr::line(tr::LOBBY_HOST_OTHER_VERSION, { { "mine", mine } });
		return tr::line(tr::LOBBY_HOST_VERSION, { { "theirs", theirs.substr(0, 40) }, { "mine", mine } });
	}
	if (e == "rom") return tr::LOBBY_HOST_OTHER_ROM;
	if (e == "game") return tr::LOBBY_OTHER_GAME;
	if (e == "busy") return tr::LOBBY_BUSY;
	return tr::line(tr::LOBBY_PROBLEM, { { "status", std::to_string(r.status) } });
}

} // namespace

// A room's host after a player who couldn't join: a random match's, another opponent (its code known to no one
// else); one with a code, the same code open again with a new token (the last player's no good for it)
void Online::host_again(const tr::line &why)
{
	notices.push_back({ Notice::refused, tr::line(tr::PLAYER_COULDNT_JOIN, { { "why", why } }) });
	note = tr::line(tr::PLAYER_COULDNT_JOIN, { { "why", why } });
	drop_session();
	room->clear_peer();
	if (random) {
		close_room();
		is_host = false;
		ph = Phase::joining;
		peer_name.clear();
		country_peer.clear();
		search();
		return;
	}
	st = Step::opening;
	reopening = true;
	const std::string url = lobby_url("/v1/reopen"), body = "{\"code\":" + vfnet::json::quote(code) + ",\"key\":" + vfnet::json::quote(key) + "}";
	start_job([url, body](Job &j) { j.reply = vfnet::http::request("POST", url, body, 10000); });
}

// ---- a room code's host's WebSocket to its room (the lobby's, hibernating): its player told at once, the room held
// while it's open; refused, or no WebSocket through this network: the HTTPS wait every 20 s, the hold every 15 s ----

bool Online::room_ws_open() const
{
	return room_ws && room_ws->state() == vfnet::http::Socket::State::open;
}

void Online::room_ws_drop()
{
	if (room_ws) std::thread([w = std::move(room_ws)] {}).detach();   // (let go on a thread: never a wait here)
	room_ws.reset();
	room_ws_for.clear();
}

bool Online::room_ws_poll(vfnet::http::Reply &r)
{
	using vfnet::http::Socket;
	const std::string want = code + "|" + key;
	if (room_ws && room_ws_for != want) room_ws_drop();   // (another room, or a new key: a Play again's)
	if (!room_ws && now >= room_ws_at && !key.empty()) {
		if (!lobby_code(code) || !lobby_hex(key)) { room_ws_failed = true; return false; }   // (not the lobby's own form: the HTTPS wait, its body JSON)
		room_ws = std::make_shared<Socket>(lobby_url("/v1/room/ws?code=" + code + "&key=" + key));
		room_ws_for = want;
		room_ws_made = now;
	}
	if (!room_ws) return false;
	Socket::Message msg;
	while (room_ws->take(msg)) {   // (its player, as a wait's answer; or the room gone)
		vfnet::json::Value v;
		if (msg.binary || !vfnet::json::parse(msg.data, v)) continue;
		r = {};
		r.status = v["error"].str() == "no_room" ? 404 : 200;
		r.body = msg.data;
		return true;
	}
	if (room_ws->state() != Socket::State::closed) return false;
	const int status = room_ws->status();
	const std::string why = room_ws->error();
	room_ws_drop();
	room_ws_at = now + 2000;
	// (refused: the room gone, or a lobby without this, either way the HTTPS wait says which; only its own message on
	// the socket, {error: no_room}, is taken for the room gone)
	if (status == 101 && now - room_ws_made > 60000) room_ws_tries = 0;   // (open a good while, then lost: as new)
	if (status == 101 && ++room_ws_tries <= 5) {
		log_line("the room's WebSocket closed (" + why + "): again in a moment");
		return false;
	}
	room_ws_failed = true;
	log_line("no WebSocket to the room (" + (status ? "the lobby said " + std::to_string(status) : why) + "): waiting over HTTPS");
	return false;
}

void Online::room_poll()
{
	if (!room) return;
	if (!session) {   // (no session reading the link yet: its housekeeping, getting its addresses, kept going here)
		std::vector<uint8_t> p;
		while (room->recv(p)) {}
	}
	switch (st) {
	case Step::getting_ready:
		if (job && job->done) {
			if (!job->stun.empty()) room->use_stun(job->stun);
			relay_server = job->turn; relay_user = job->user; relay_pass = job->password; relay_stun = job->stun; relay_asks = 0;
			if (!job->turn.empty()) room->use_turn(job->turn, job->user, job->password);
			else log_line(job->reply.status == 0 ? "no relay: the online service wasn't reached (" + job->reply.error + ")"
			                                    : "no relay: the online service gave none (" + std::to_string(job->reply.status) + ")");
			if (job->reply.status == 0) { room_failed(random ? tr::line(tr::ONLINE_UNAVAILABLE) : lobby_says(job->reply, room_code(), identity.build)); return; }
			country_me = country(job->country);
			job.reset();
		}
		if (!job && room->gathered() && started_with.hide_ip && room->relay_address().empty()) {
			// (the relay asked again, twice, before Hide my IP gives up; a player's, 25 Oct: it didn't answer, and the next
			// try went through. Each time from a new port: a router's or firewall's state for the old one may be what
			// lost the answers, and a relay that made the first allocation but whose answer was lost refuses a second
			// from the same port (437). The last time on the relay's other port, 53: some networks drop UDP to 3478.)
			if (!relay_server.empty() && relay_asks < 2) {
				relay_asks++;
				log_line("the relay didn't answer (" + room->report(mask) + "): asking it again from a new port" + (relay_asks == 2 ? ", on its port 53" : "") +
				         " (" + std::to_string(relay_asks) + " of 2)");
				auto fresh = std::make_unique<vfnet::RoomLink>();
				fresh->allow_loopback(lobby_on_this_machine(lobby));
				std::string err;
				if (fresh->open(0, err)) {
					fresh->set_relay_only(true);
					if (!relay_stun.empty()) fresh->use_stun(relay_stun);
					room = std::move(fresh);
				}
				std::string server = relay_server;
				if (relay_asks == 2) server = server.substr(0, server.rfind(':') + 1) + "53";
				room->use_turn(server, relay_user, relay_pass);
				return;
			}
			log_line("the relay didn't answer (" + room->report(mask) + ")");
			room_failed(tr::HIDE_IP_NO_RELAY);
			return;
		}
		if (!job && room->gathered()) {
			log_line("this side: on its network and public " + masked(room->candidates()) + ", relay " + mask(room->relay_address()));
			const std::string base = lobby;
			if (random) {
				search();
			} else if (is_host) {
				st = Step::opening;
				// (a public room, or one whose matches may be watched: said to the lobby; a private room, as ever, nothing)
				// (every match may be watched, by its code; a room stays for the next in line; listed, in Rooms, if the host chose it)
				const OnlineSettings &w = started_with;
				const std::string watching = std::string(w.room_who >= 1 ? ",\"listed\":true" : "") + ",\"persist\":true" +
				                             (w.room_name.empty() ? "" : ",\"room\":" + vfnet::json::quote(w.room_name));
				const std::string body = me_json((want_code.empty() ? "" : ",\"want\":" + vfnet::json::quote(want_code) +
				                                 (want_code == kept_code ? ",\"key\":" + vfnet::json::quote(kept_key) : std::string())) + watching);
				start_job([base, body](Job &j) { j.reply = vfnet::http::request("POST", base + "/v1/host", body, 10000); });
			} else {
				st = Step::finding;
				const std::string body = me_json(",\"code\":" + vfnet::json::quote(code) + ",\"queue\":true");   // (a room whose match is on: in its line)
				start_job([base, body](Job &j) { j.reply = vfnet::http::request("POST", base + "/v1/join", body, 10000); });
			}
		}
		break;
	case Step::opening:   // (a room opened, or opened again after a player who didn't get going)
		if (job && job->done) {
			vfnet::json::Value v;
			const bool ok = job->reply.status == 200 && vfnet::json::parse(job->reply.body, v) && v["code"].str().size() == 6 && !v["key"].str().empty();
			if (!ok && reopening && job->reply.status == 404) {
				// (the room let go meanwhile, its host not asking while it connected: the same code opened anew, as its
				// host's, by its key; the lobby keeps it for that)
				reopening = false;
				const std::string base = lobby, body = me_json(",\"want\":" + vfnet::json::quote(code) + ",\"key\":" + vfnet::json::quote(key));
				start_job([base, body](Job &j) { j.reply = vfnet::http::request("POST", base + "/v1/host", body, 10000); });
				return;
			}
			reopening = false;
			if (!ok) { room_failed(tr::line(tr::COULDNT_OPEN_ROOM_WHY, { { "why", lobby_says(job->reply, room_code(), identity.build) } })); return; }
			code = v["code"].str();
			key = v["key"].str();
			room_token = strtoull(v["token"].str().c_str(), nullptr, 16);
			// (a room stays, kept through its match and open again after it for the next in line, only when the lobby says
			// so: an older lobby, or one with rooms switched off, makes a code-only room, as ever)
			persist = !random && v["persist"].kind == vfnet::json::Value::boolean && v["persist"].b;
			listed_as.clear();   // (how the lobby lists it: its name, or its host's if the lobby wouldn't show the one typed)
			if (v["listed_as"].kind == vfnet::json::Value::object) {
				const std::string rn = online_menu::clean_room(v["listed_as"]["room"].str()), hn = online_menu::clean_name(v["listed_as"]["name"].str());
				listed_as = !rn.empty() ? rn : !hn.empty() ? online_menu::clean_room(hn + "'S ROOM") : "";
				if (!listed_as.empty()) log_line("listed in Rooms as " + listed_as + (rn.empty() && !started_with.room_name.empty() ? " (the name typed isn't shown: the lobby's word filter)" : ""));
			}
			if (lobby_code(v["wid"].str()) && lobby_hex(v["wkey"].str(), 32)) {   // (its matches may be watched: the lobby's watch code, the key to send them with)
				wid = online_menu::clean_code(v["wid"].str());
				wkey = v["wkey"].str();
				log_line(std::string(started_with.room_who >= 1 ? "a listed room" : "a room") + ": its matches may be watched with its code");
			}
			job.reset();
			use_terms("");   // (its own till a player comes: then the lobby's terms for the two)
			room_session(true);
			st = Step::waiting;
			wait_errors = 0;
			retry_at = 0;
			log_line("room " + room_code() + " open: waiting for a player");
		}
		break;
	case Step::waiting: {
		vfnet::http::Reply r;
		bool got = false;
		if (!random && !room_ws_failed) {   // (a room code's host: told on the room's WebSocket, not by a wait every 20 s)
			got = room_ws_poll(r);
			if (!got && !room_ws_failed) break;
			if (!got) retry_at = now;   // (no WebSocket: the HTTPS wait from now)
		}
		if (!got && !job && now >= retry_at) {
			const std::string url = lobby_url("/v1/wait"), body = "{\"code\":" + vfnet::json::quote(code) + ",\"key\":" + vfnet::json::quote(key) + "}";
			start_job([url, body](Job &j) { j.reply = vfnet::http::request("POST", url, body, 30000); });
		}
		if (!got && job && job->done) {
			r = job->reply;
			job.reset();
			got = true;
		}
		if (got) {
			vfnet::json::Value v;
			if (r.status == 200 && vfnet::json::parse(r.body, v)) {
				if (wait_errors >= 3) note.clear();   // (reached again)
				wait_errors = 0;
				const vfnet::json::Value &g = v["guest"];
				if (g.kind == vfnet::json::Value::object) {
					peer_name = g["name"].str();
					country_peer = country(g["country"].str());   // (the guest's flag: the lobby sends it, as it does the host's to the guest)
					const std::string was = terms;
					const int looks_was = peer_looks;
					if (!use_terms(g["as"].str(), g["them"].str())) { host_again(tr::THEIR_SETTINGS_UNPLAYABLE); return; }
					if (terms != was || peer_looks != looks_was) room_session(true);   // (the session for the two's terms: the pool's, or the player's version; and Customize's look, sent or not)
					room->set_peer(g["cands"].strings(), g["relay"].str(), true);
					st = Step::connecting;
					step_at = now;
					log_line("a player joined the room (" + online_menu::clean_name(peer_name) + "): their addresses " + masked(g["cands"].strings()) +
					         ", relay " + mask(g["relay"].str()) + "; connecting");
				}
			} else if (r.status == 404 && random) {   // (a random match's room lost: another opponent)
				drop_session();
				room->clear_peer();
				key.clear();
				is_host = false;
				ph = Phase::joining;
				peer_name.clear();
				country_peer.clear();
				search();
				return;
			} else if (r.status == 404) {
				room_failed(tr::ROOM_LOST);
				return;
			} else if (r.status >= 400 && r.status < 500 && r.status != 429) {   // (an answer that won't change)
				room_failed(lobby_says(r, code, identity.build));
				return;
			} else {   // (the service unreached for a moment: tried again in a while, the room kept)
				retry_at = now + 2000;
				if (++wait_errors == 3) note = tr::LOBBY_TROUBLE;
				log_line("waiting: " + (r.status ? "the service said " + std::to_string(r.status) : r.error));
			}
		}
		break;
	}
	case Step::connecting:   // (a host told a player's coming who never makes a sound: gone meanwhile; the session waits
		// for its first hello before it counts the time, so it's counted here)
		if (is_host && session && session->opponent_name().empty() && !session->game_started() && now - step_at > 30000) {
			log_line("no word from the player the room was given: " + room->report(mask));
			host_again(tr::NEVER_REACHED);
			return;
		}
		break;
	case Step::searching:   // (a random opponent: asked for, then waited for, 20 s at a time)
		if (!job && retry_at > 0 && now >= retry_at) {
			retry_at = 0;
			const std::string url = lobby_url(ticket.empty() ? "/v1/random" : "/v1/random/wait");
			std::string extra = ticket.empty() ? "" : ",\"ticket\":" + vfnet::json::quote(ticket);
			if (ticket.empty()) {   // (the rooms of those too far lately, for the lobby to keep apart: ten minutes)
				avoid.erase(std::remove_if(avoid.begin(), avoid.end(), [this](const auto &a) { return now - a.second > 600000; }), avoid.end());
				if (avoid.size() > 8) avoid.erase(avoid.begin(), avoid.end() - 8);
				std::vector<std::string> codes;
				for (const auto &a : avoid) codes.push_back(a.first);
				if (!codes.empty()) extra += ",\"avoid\":" + vfnet::json::list(codes);
			}
			const std::string body = me_json(extra);
			start_job([url, body](Job &j) { j.reply = vfnet::http::request("POST", url, body, 30000); });
		}
		if (job && job->done) {
			vfnet::json::Value v;
			const vfnet::http::Reply r = job->reply;
			job.reset();
			if (r.status == 404 && !ticket.empty()) { ticket.clear(); retry_at = now; break; }   // (the lobby forgot it: in again)
			if (r.status != 200 || !vfnet::json::parse(r.body, v)) {
				// (no answer three times, or one that won't change: an old lobby, another without random matches)
				const bool never = r.status >= 400 && r.status < 500 && r.status != 429;
				if (never || (r.status == 0 && ++wait_errors >= 3)) { room_failed(r.status == 0 ? tr::line(tr::ONLINE_UNAVAILABLE) : lobby_says(r, "", identity.build)); return; }
				retry_at = now + (r.status == 429 ? 10000 : 3000);   // (busy, or a moment's trouble: again soon; busy, less often)
				break;
			}
			wait_errors = 0;
			const std::string role = v["role"].str();
			if (role == "host" && v["code"].str().size() == 6 && !v["key"].str().empty()) {
				// the longer waiting: hosting the room the lobby opened, the other player in it already
				is_host = true;
				ph = Phase::hosting;
				code = v["code"].str();
				key = v["key"].str();
				room_token = strtoull(v["token"].str().c_str(), nullptr, 16);
				peer_name = v["name"].str();
				country_peer = country(v["country"].str());
				if (lobby_code(v["wid"].str()) && lobby_hex(v["wkey"].str(), 32)) { wid = v["wid"].str(); wkey = v["wkey"].str(); }   // (watchable by its code)
				ticket.clear();
				if (!use_terms(v["as"].str(), v["them"].str())) { room_failed(tr::MATCHED_UNPLAYABLE); return; }
				room_session(true);
				st = Step::waiting;
				retry_at = 0;
				log_line("a random opponent (" + online_menu::clean_name(peer_name) + ", " + (country_peer.empty() ? "?" : country_peer) + "): hosting room " + room_code());
			} else if (role == "guest" && v["code"].str().size() == 6 && !v["token"].str().empty()) {
				code = v["code"].str();
				ticket.clear();
				joined(v);
				log_line("a random opponent (" + online_menu::clean_name(peer_name) + ", " + (country_peer.empty() ? "?" : country_peer) + "): joining room " + room_code());
			} else {
				ticket = v["ticket"].str();
				players = int(std::clamp(v["players"].n, 0.0, 1e6));
				retry_at = now;   // (the next wait at once: it's the lobby that waits)
			}
		}
		break;
	case Step::finding:
		if (!job && retry_at > 0 && now >= retry_at) {   // (the room not open yet, and waited for: asked again)
			retry_at = 0;
			const std::string base = lobby, body = me_json(",\"code\":" + vfnet::json::quote(code) + ",\"queue\":true");
			start_job([base, body](Job &j) { j.reply = vfnet::http::request("POST", base + "/v1/join", body, 10000); });
		}
		if (job && job->done) {
			vfnet::json::Value v;
			const vfnet::http::Reply r = job->reply;
			job.reset();
			// (Play again: the host's room not open again yet. Every 4 s: the lobby's limit is 20 joins a minute)
			if ((r.status == 404 || r.status == 429) && patient()) { retry_at = now + 4000; break; }
			// (a room whose match is on, that keeps a line: this player's place in it, asked again every 4 s till it's theirs)
			if (r.status == 409 && vfnet::json::parse(r.body, v) && v["queued"].kind == vfnet::json::Value::number) {
				const int was = queue_at;
				queue_at = int(std::clamp(v["queued"].n, 1.0, 99.0));
				queue_len = int(std::clamp(v["of"].n, double(queue_at), 99.0));
				if (queue_at != was) log_line("in line for room " + room_code() + ": " + std::to_string(queue_at) + " of " + std::to_string(queue_len));
				patient_until = now + 20000;
				retry_at = now + 4000;
				break;
			}
			if (r.status != 200 || !vfnet::json::parse(r.body, v) || v["token"].str().empty()) { room_failed(lobby_says(r, room_code(), identity.build)); return; }
			patient_until = 0;
			queue_at = queue_len = 0;
			joined(v);
		}
		break;
	default:
		break;
	}
}

// The room found (a code's, or a random opponent's): the host's addresses and the session's token, and connecting
void Online::joined(const vfnet::json::Value &v)
{
	room_token = strtoull(v["token"].str().c_str(), nullptr, 16);
	peer_name = v["name"].str();
	country_peer = country(v["country"].str());
	if (v["wid"].str().size() == 6) wid = online_menu::clean_code(v["wid"].str());   // (the host's room may be watched: the count's asked by it)
	if (!use_terms(v["as"].str(), v["them"].str())) { room_failed(tr::MATCHED_UNPLAYABLE); return; }
	room->set_peer(v["cands"].strings(), v["relay"].str(), false);
	room_session(false);
	st = Step::connecting;
	log_line("found room " + room_code() + " (" + online_menu::clean_name(peer_name) + "): their addresses " + masked(v["cands"].strings()) + ", relay " +
	         mask(v["relay"].str()) + "; connecting");
}

// Into the lobby's queue for a random opponent (again: one who didn't get going)
void Online::search()
{
	st = Step::searching;
	ticket.clear();
	players = 0;
	wait_errors = 0;
	retry_at = now;
	log_line("searching for a random opponent");
}

// A random opponent connected but too far (the ping over one side's limit): the room let go, into the queue again
// (the lobby told to keep these two apart a while: they'd only be matched again)
void Online::search_again(const tr::line &why)
{
	close_room();
	drop_session();
	room->clear_peer();
	checking = false;
	is_host = false;
	ph = Phase::joining;
	peer_name.clear();
	country_peer.clear();
	code.clear();
	note = why;
	search();
}

// Two letters, or nothing
std::string Online::country(const std::string &c)
{
	return c.size() == 2 && isupper(uint8_t(c[0])) && isupper(uint8_t(c[1])) ? c : "";
}

void Online::stop()
{
	room_turns++;   // (every try starts here: a room made or entered; and a room left)
	stop_activity();
	if (r2) room2_leave(false);
}

// What's on stopped (a match, waiting, watching), a Rooms 2 room's membership kept: its link back to it (said: the
// match's end said already, ended(); quit_reason: the session's quit's, QUIT_NEXT_IN_LINE when a room's seat changes)
void Online::stop_activity(bool said, uint8_t quit_reason)
{
	if (adapter.dsp_skip) adapter.dsp_skip(false);   // (a watch's catch-up over, whatever comes next)
	listed_as.clear();
	if (room && ph != Phase::playing && st == Step::connecting) log_line("stopped while connecting: " + room->report(mask));
	if (rooms && st == Step::searching && !ticket.empty()) {   // (out of the queue: no one's matched with a game gone)
		farewell(lobby_url("/v1/random/leave"), me_json(",\"ticket\":" + vfnet::json::quote(ticket)));
		ticket.clear();
	}
	// a request to the lobby still on its way: what it brings back (a room opened, a place in the queue, a match
	// made) closed or left as soon as it's here, not left for the lobby's timeouts with someone matched to it
	if (rooms && job && !job->done && (st == Step::opening || st == Step::searching)) {
		const std::string base = lobby, me = me_json("");
		farewells++;
		std::thread([j = job, base, me] {
			for (int i = 0; i < 400 && !j->done && !quitting; i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
			vfnet::json::Value v;
			if (j->done && j->reply.status == 200 && vfnet::json::parse(j->reply.body, v)) {
				const std::string code = v["code"].str(), key = v["key"].str(), ticket = v["ticket"].str();
				if (!code.empty() && !key.empty())
					vfnet::http::request("POST", base + "/v1/close", "{\"code\":" + vfnet::json::quote(code) + ",\"key\":" + vfnet::json::quote(key) + "}", 5000);
				else if (!ticket.empty() && !me.empty())
					vfnet::http::request("POST", base + "/v1/random/leave", me.substr(0, me.size() - 1) + ",\"ticket\":" + vfnet::json::quote(ticket) + "}", 5000);
			}
			farewells--;
		}).detach();
	}
	if (session && ph == Phase::playing && !said) ended(tr::NET_YOU_LEFT);
	if (session && session->state() != vfnet::Session::State::ended) session->quit(quit_reason);
	close_room();
	if (ph == Phase::watching) log_line("stopped watching " + watch_code());
	spec.reset();
	seen_job.reset();
	watch_job.reset();
	if (stream) stream_stop();
	feed = {};
	for (FeedSlot &f : feed_slots) {   // (an upload still on its way keeps its connection on its thread: the next match a new one, never two threads on one)
		f.job.reset();
		if (f.client) std::thread([c = std::move(f.client)] {}).detach();
		f.client.reset();
	}
	if (feed_ws) std::thread([w = std::move(feed_ws)] {}).detach();
	if (watch_ws) std::thread([w = std::move(watch_ws)] {}).detach();
	feed_ws_failed = feed_ws_waiting = watch_ws_failed = false;
	room_ws_drop();
	room_ws_failed = false;
	room_ws_tries = 0;
	room_ws_at = 0;
	peek_job.reset();
	count_job.reset();
	line_job.reset();
	decided_at = make_way_at = line_for = 0;
	wid.clear();
	wkey.clear();
	guest_watchers = -1;
	persist = false;
	queue_at = queue_len = 0;
	adapter.mute = false;
	drop_session();
	link.reset();
	if (r2 && room) { room->clear_peer(); r2->link = std::move(room); }   // (a Rooms 2 seat's: the membership's link, kept for the next)
	if (r2) r2->in_seat = false;
	room.reset();
	job.reset();
	ph = Phase::off;
	st = Step::none;
	rooms = false;
	checking = false;
}

// Connected (and the ping within the limit, if it's measured first): the match begins
void Online::begin_match(const std::string &who)
{
	ph = Phase::playing;
	began_at = now;
	// (the log's figures from this session's own: the last match's would wrap the first line's differences)
	logged_at = now;
	logged_rb = logged_resim = logged_stalls = logged_waits = logged_steps = 0;
	logged_sound = {};
	logged_save = logged_run = logged_resim_ms = logged_hash = 0;
	if (rooms) {
		log_line(std::string("connected ") + (room->via_relay() ? "through a relay" : "directly") + ", " + mask(room->way()) + ": " + room->report(mask));
		if (is_host && persist) hold_at = now;   // (a room that stays: held while its match is on, its line waiting)
		else close_room();   // (the code's done its job)
	}
	if (adapter.looks_match) log_line("Customize's looks in this match: player 1 " + adapter.extras[0] + ", player 2 " + adapter.extras[1]);
	else if (room_rule_off() && started_with.look.size() > 1)   // (the room's rule, not the other's game: no notice)
		log_line("Customize's look not in this match (the room's Random and custom fighters rule is Off): the select's fighters as made");
	else if (started_with.look.size() > 1) {   // (this player's look not in the match: the other's game doesn't know looks)
		log_line("Customize's look not in this match (the other's game doesn't know looks): this player's fighters as made");
		notices.push_back({ Notice::tip, tr::line(tr::CU_LOOK_LOCAL_ONLY) });
	}
	notices.push_back({ Notice::joined, tr::line(tr::PLAYING_PRESS_START, { { "name", who } }) });
	notices.push_back({ Notice::tip, match_said() });   // (both players: the settings it plays, the host's in a pool match)
	log_line("this match: " + match_said().en());
	// (on one network through the relay, only because this Mac may not reach it: slower than need be, said on the
	// versus screen)
	local_slow = rooms && room && room->via_relay() && room->local_blocked();
	began_relayed = rooms && room && room->via_relay();
	moved_direct = false;
	score = {};
	adelay = {};
	round_ends_seen = 0;
	round_end_frame = 0;
	both_in = false;
	r2_in_seen = 0;   // (a seat that ended before both were in (a drop at the select) left its players seen in: the next seat's
	r2_auto_tap = 0;  // holder then never pressed in, the challenger's Start held back for good: an attract for 90 s)
	score_conf = {};
	conf_fed = 0;
	both_in_conf = false;
	conf_winner = -1;
	conf_armed = false;
	conf_tie = false;
	for (ConfBytes &e : conf_ring) e.f = UINT32_MAX;
	random_misses = 0;
	out_scan[0] = out_scan[1] = SIZE_MAX;
	out_pressed[0] = out_pressed[1] = false;
	out_from[0] = out_from[1] = SIZE_MAX;
	in_before = 0;
	decided_in = 3;
	r2_peer_repick = false;
	r2_repick_scan = 0;
	r2_repick_want = r2_repick_seen = false;
	r2_repick_gone = 0;
	r2_repick_frame = 0;
	r2_repick_at = 0;
	held_before = 0;
	select_off_from = UINT32_MAX;
	select_was = -1;
	start_scan[0] = start_scan[1] = 0;
	start_seen[0] = start_seen[1] = false;
	note.clear();
	ticket.clear();   // (out of the queue: the lobby's done with it)
	guest_watchers = -1;
	count_at = now + 3000;
	line_job.reset();
	decided_at = make_way_at = line_at = line_for = 0;
	if (is_host && !wkey.empty()) feed_begin();   // (its matches may be watched: sent to the lobby as it's played)
}

void Online::poll(double t)
{
	now = t;
	if (r2) room2_poll();   // (a Rooms 2 room's membership: above whatever's on, which it starts and stops)
	if (ph == Phase::watching) { watch_poll(); return; }
	if (peek_job) { peek_poll(); return; }
	if (rooms && !room2_in_seat()) room_poll();   // (a Rooms 2 seat: the lobby's line, not the room's own steps)
	if (!session) return;
	feed_poll();
	session->poll(t);
	line_poll();
	vfnet::Session::Event e;
	while (session && session->next_event(e)) {
		switch (e.kind) {
		case vfnet::Session::Event::connected:
			// a random opponent with a limit to the ping (Online settings): measured first, the game held meanwhile
			// (the session's inputs go back and forth all the same, the ping from them), a second or so
			if (rooms && random && started_with.max_ping > 0) {
				checking = true;
				check_from = now;
				check_who = e.text;
				check_limit = started_with.max_ping;
				log_line(std::string("connected ") + (room->via_relay() ? "through a relay" : "directly") + ": the ping measured first (at most " +
				         std::to_string(started_with.max_ping) + " ms)");
				break;
			}
			// (a room's Max ping, its creator's rule: a new pair's ping measured the same way before its match, room2_seat)
			if (room2_in_seat() && r2->check_ping && r2->rule_ping > 0) {
				checking = true;
				check_from = now;
				check_who = e.text;
				check_limit = r2->rule_ping;
				log_line(std::string("connected ") + (room->via_relay() ? "through a relay" : "directly") + ": the ping measured first (the room's max ping " +
				         std::to_string(check_limit) + " ms)");
				break;
			}
			begin_match(e.text);
			break;
		case vfnet::Session::Event::ended: {
			if (room2_in_seat()) { room2_session_ended(e); return; }   // (a Rooms 2 seat's: still in the room)
			const auto why = session->end_reason();
			const bool was_playing = ph == Phase::playing;
			checking = false;
			// a random opponent who found this one too far for their limit (Online settings): someone else, at once
			if (rooms && random && room && why == vfnet::Session::End::opponent_quit && session->opponent_quit_reason() == vfnet::QUIT_TOO_FAR) {
				const std::string who = opponent();
				log_line(who + " left: the ping over their limit; searching again");
				if (!code.empty()) avoid.push_back({ code, now });
				search_again(tr::line(tr::TOO_FAR_FOR_THEM, { { "name", who } }));
				return;
			}
			// a host goes on waiting after a player who couldn't join (another version, another ROM, gone quiet
			// before the game started); anything else ends it
			if (!was_playing && is_host && (why == vfnet::Session::End::rejected || why == vfnet::Session::End::timeout || why == vfnet::Session::End::opponent_quit)) {
				if (rooms) { host_again(e.text); return; }
				const tr::line said = why == vfnet::Session::End::rejected ? options_said(e.text, identity.build) : tr::line(e.text);
				notices.push_back({ Notice::refused, tr::line(tr::PLAYER_COULDNT_JOIN, { { "why", said } }) });
				note = tr::line(tr::PLAYER_COULDNT_JOIN, { { "why", said } });
				tr::line err;
				if (!open_host(err)) { notices.push_back({ Notice::ended, err }); drop_session(); link.reset(); ph = Phase::off; }
				return;
			}
			if (was_playing && why != vfnet::Session::End::quit) {
				const std::string who = opponent();
				// (a room's host whose line has someone in it: this guest made way for them, said as that, not as the host gone)
				const bool made_way = why == vfnet::Session::End::opponent_quit && rooms && !is_host && session->opponent_quit_reason() == QUIT_NEXT_IN_LINE;
				if (made_way) log_line(who + "'s room has someone in its line: this player made way for them");
				ended(made_way ? tr::line(tr::MADE_WAY_GUEST, { { "name", who } })
				      : why == vfnet::Session::End::opponent_quit ? tr::line(tr::OPPONENT_LEFT, { { "name", who } })
				      : why == vfnet::Session::End::disconnected ? tr::line(tr::OPPONENT_STOPPED, { { "name", who } })
				      : why == vfnet::Session::End::desync ? tr::line(tr::MATCH_OUT_OF_STEP) : tr::line(e.text),
				      why == vfnet::Session::End::disconnected);
			}
			if (room && !was_playing) log_line("didn't connect: " + room->report(mask));
			// a random opponent never reached (gone meanwhile, or no way between the two): another, twice more at most
			if (!was_playing && !is_host && rooms && random && room && why != vfnet::Session::End::quit && ++random_misses < 3) {
				drop_session();
				room->clear_peer();
				ph = Phase::joining;
				peer_name.clear();
				country_peer.clear();
				search();
				return;
			}
			if (!was_playing && !is_host && why != vfnet::Session::End::quit) {
				failure = e.text;
				if (why == vfnet::Session::End::rejected) failure = options_said(e.text, identity.build);
				fail_step = rooms ? st : Step::connecting;
				if (rooms && room && room->local_blocked())   // (only a Mac's refuses like this)
					failure = tr::MAC_LOCAL_NETWORK;
				else if (rooms && why == vfnet::Session::End::timeout)
					failure = tr::line(tr::COULDNT_CONNECT_TO, { { "name", opponent() } });
				// (a local address over the internet: the commonest mistake, worth saying what to do)
				else if (why == vfnet::Session::End::timeout && local_address(joining_to))
					failure = tr::line(tr::LOCAL_ADDRESS_FAIL, { { "why", failure }, { "address", joining_to } });
			}
			if (why != vfnet::Session::End::quit)
				notices.push_back({ was_playing ? Notice::ended : Notice::refused, was_playing ? last.why : (failure.empty() ? tr::line(e.text) : failure) });
			// a room that stays: open again at once, the same code, for the next in its line (the host stays)
			const bool again_room = was_playing && rooms && is_host && persist && !random && !key.empty() && why != vfnet::Session::End::desync;
			const std::string again_code = code;
			if (again_room) { kept_code = code; kept_key = key; key.clear(); }
			close_room();
			drop_session();
			link.reset();
			room.reset();
			job.reset();
			ph = Phase::off;
			st = Step::none;
			rooms = false;
			if (again_room) {
				const LastMatch m = last;
				tr::line err;
				log_line("the room stays: open again for the next in line");
				if (!host_room(started_with, err, again_code)) log_line("the room couldn't open again: " + err.en());
				last = m;   // (shown when the hosting's over)
			}
			return;
		}
		default:
			break;
		}
	}
	// a random match's ping, measured before it begins: 30 round trips (its average settled: a second or so once both
	// games are going, the other's first frames can take seconds), at most 10 s if it's not known by then (let
	// through: not held up for it)
	if (checking && session && session->state() == vfnet::Session::State::running) {
		// (a room's seat: let through 17 s from its start too, the lobby's time for a pair to start (25 s) never run out by it.
		// Its ping the lowest round trip of the samples, not their average: a game still loading, or a PC busy for a moment
		// as the two connect, answers late (two games on one PC measured 234 ms), and a pair turned away stays apart for
		// as long as both are in the room; the path's own time is never under its lowest)
		const bool seat = room2_in_seat();
		const double ms = seat && session->stats().rtt_min_n ? session->stats().rtt_min_ms : session->stats().rtt_ms;
		if (session->stats().rtt_samples >= 30 || now - check_from >= 10000 || (seat && now - step_at >= 17000)) {
			checking = false;
			const std::string who = opponent();
			// (a room's: the rule as it is now (raised or taken off while this was measured: not turned away for the old one, the
			// lobby would refuse it and the seat wait out its time), and the whole ms the lobby is told (100.3 of 100 is within))
			if (seat) check_limit = r2->lobby_rules.known ? r2->lobby_rules.ping : r2->rule_ping;
			if (seat && check_limit > 0 && int(ms + 0.5) > check_limit) { room2_far(ms); return; }
			if (!seat && ms > check_limit) {
				const std::string n = std::to_string(int(ms + 0.5)), limit = std::to_string(check_limit);
				log_line("the ping to " + who + " " + n + " ms, over the " + limit + " ms allowed (Online settings): searching again");
				session->quit(vfnet::QUIT_TOO_FAR);
				if (!code.empty()) avoid.push_back({ code, now });
				search_again(tr::line(tr::TOO_FAR_FOR_YOU, { { "name", who }, { "ms", n }, { "limit", limit } }));
				return;
			}
			log_line("the ping to " + who + " " + std::to_string(int(ms + 0.5)) + " ms: " + (check_limit > 0 ? "within the " + std::to_string(check_limit) + " ms allowed" : std::string("the room's max ping taken off meanwhile")));
			begin_match(check_who);
		}
	}
	if (began_relayed && ph == Phase::playing && room && !room->via_relay()) {
		began_relayed = local_slow = false;
		moved_direct = true;
		log_line("now directly, " + mask(room->way()) + ": " + room->report(mask));
	}
	if (moved_direct && ph == Phase::playing && room && room->via_relay()) {   // (the direct way gone quiet: the relay's again)
		moved_direct = false;
		local_slow = rooms && room->local_blocked();   // (the relay again: its "slow because of this Mac's local network" note too, as at the start)
		log_line("back on the relay, " + mask(room->way()) + ": " + room->report(mask));
	}
	// the connection in the log every 10 s of a match (what a report needs: the ping, the rollbacks, the waits)
	if (session && ph == Phase::playing && now - logged_at >= 10000) {
		const auto &stt = session->stats();
		if (logged_at > 0)
			fprintf(stderr, "online: frame %u, ping %.0f ms, delay %d, %llu rollbacks (%.1f frames on average, %d the most in the last second), "
			        "%llu stalls for the other side, %llu waits to keep in time, %.1f frames ahead%s%s\n", session->frame(), stt.rtt_ms, session->delay_now(),
			        (unsigned long long)(stt.rollbacks - logged_rb), stt.rollbacks > logged_rb ? double(stt.resim_frames - logged_resim) / double(stt.rollbacks - logged_rb) : 0.0,
			        stt.rollback_max, (unsigned long long)(stt.stalls - logged_stalls), (unsigned long long)(stt.waits - logged_waits), double(stt.ahead),
			        via_relay() ? ", through a relay" : "",
			        stt.lockstep_holds ? (", " + std::to_string(stt.lockstep_holds) + " waits for the other side's input in the select, all match").c_str() : "");
		if (logged_at > 0 && stt.steps > logged_steps) {   // (where a frame's time went: what's slow on a slow machine)
			const double n = double(stt.steps - logged_steps);
			fprintf(stderr, "online: a frame's step %.2f ms on average, %.1f the worst: its save %.2f, its frame %.2f, frames run again %.2f, "
			        "the desync check %.2f; of late a step %.2f, a frame run again %.2f: %d frames can be run again here, %d there\n",
			        (stt.save_ms - logged_save + stt.run_ms - logged_run + stt.resim_ms - logged_resim_ms + stt.hash_ms - logged_hash) / n,
			        stt.step_max_ms, (stt.save_ms - logged_save) / n, (stt.run_ms - logged_run) / n, (stt.resim_ms - logged_resim_ms) / n, (stt.hash_ms - logged_hash) / n,
			        stt.step_recent_ms, stt.resim_recent_ms, adelay.rollback_room(stt), stt.peer_room);
		}
		// (the sound under rollback, when it did anything but send each frame's at once: vf3net::Adapter::take_midi)
		if (const vf3net::Adapter::SoundStats &x = adapter.sound_stats, &w = logged_sound;
		    logged_at > 0 && (x.late != w.late || x.stray != w.stray || x.held != w.held || x.waited != w.waited))
			fprintf(stderr, "online: the sound: %llu effects sent late (their frame's guess hadn't them), %llu a guess's never made (heard), "
			        "music held for its frame's inputs in %llu frames (%u frames ahead at most this match), %llu frames' effects behind it\n",
			        (unsigned long long)(x.late - w.late), (unsigned long long)(x.stray - w.stray), (unsigned long long)(x.held - w.held), x.held_most,
			        (unsigned long long)(x.waited - w.waited));
		logged_sound = adapter.sound_stats;
		session->clear_step_max();
		logged_steps = stt.steps;
		logged_save = stt.save_ms;
		logged_run = stt.run_ms;
		logged_resim_ms = stt.resim_ms;
		logged_hash = stt.hash_ms;
		logged_at = now;
		logged_rb = stt.rollbacks;
		logged_resim = stt.resim_frames;
		logged_stalls = stt.stalls;
		logged_waits = stt.waits;
	}
	// Auto's input delay (vfnet::AutoDelay): from the ping, enough that the game runs at full speed at any ping, up
	// at once when it must, down between rounds; where a frame costs this machine much of its time (a Steam Deck's
	// 11 ms of 17), shorter rollbacks and a frame's delay more, each frame run again costing it as much again
	if (session && ph == Phase::playing) session->set_room(adelay.rollback_room(session->stats()));   // (told the other side, Auto or not)
	if (session && ph == Phase::playing && auto_delay) {
		const auto &stt = session->stats();
		const double step_ms = stt.steps ? (stt.save_ms + stt.run_ms) / double(stt.steps) : 0.0;
		if (!auto_done) adelay.slow = step_ms > 7.0;   // (judged once, as the match starts: not changed under it)
		// (a round's just ended: its end's seen ~half a second after it, and the game shows who won for seconds more,
		// no one in control; a delay lowered then drops nothing anyone pressed)
		if (score.round_ends != round_ends_seen) { round_ends_seen = score.round_ends; round_end_frame = session->frame(); }
		const bool between_rounds = round_ends_seen > 0 && session->frame() - round_end_frame < 90;
		const int was = session->delay(), d = adelay.update(*session, now, between_rounds);
		if (d >= 0 && d != was) {
			session->set_delay(d);
			log_line((auto_done ? "input delay " + std::to_string(was) + " to " : "Auto input delay ") + std::to_string(d) + " (" + adelay.why + ")");
		} else if (d >= 0 && !auto_done)
			log_line("Auto input delay " + std::to_string(d) + " (" + adelay.why + ")");
		if (d >= 0) auto_done = true;
	}
}

bool Online::step(uint16_t input)
{
	static uint16_t was_input = 0;
	const bool start_edge = (input & vf3net::START_BUTTON) && !(was_input & vf3net::START_BUTTON);
	was_input = input;
	if (ph == Phase::watching) {   // (a watched match: the frames due from what the lobby's given, no input)
		if (start_edge && room2_ready_left() >= 0) room2_ready();   // (a Rooms 2 room's line, this player called: ready)
		if (!spec) return false;
		spec->time(now);
		bool shown = false;
		// (catching up, unseen: as fast as it can, 40 ms a step (the passes' pictures just the line saying how far it is);
		// watching, a frame's time at most)
		const bool catching = !watch_shown || spec->state() == vfnet::watch::Spectator::State::catching_up;
		// (catching up: not past the sound board's running through those frames by more than UNHEARD_AHEAD (near the
		// live point, any), waited for a little here, else on the next pass: its sound at the live point a
		// from-the-start watcher's, the stage's music playing where the players' is)
		if (catching && adapter.midi_unheard_waiting) {
			const size_t ahead = spec->total() > spec->frame() + 600 ? vf3net::Adapter::UNHEARD_AHEAD : 0;
			const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(30);
			while (adapter.midi_unheard_waiting() > ahead && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::microseconds(500));
			if (adapter.midi_unheard_waiting() > ahead) { catch_sound_held++; return false; }
		}
		// (release 6b, the owner: the catch-up faster: the sound board's DSP skipped while the frames run unseen are more than 600
		// (and the sound's lag) from the live point; from there on it runs, so the sound at the live point is the same, sample
		// for sample, as a from-the-start watcher's (tools/vf3watchsound's check). Once near, kept on for this match)
		{
			const double ahead = double(vf3net::Adapter::UNHEARD_AHEAD);
			bool skip = false;
			if (catching && !watch_shown) {
				if (spec->total() > 0 && double(spec->total()) <= double(spec->frame()) + 600 + ahead) dsp_near = true;
				skip = !dsp_near && double(spec->total()) > double(spec->frame()) + 600 + ahead;
			}
			if (adapter.dsp_skip) adapter.dsp_skip(skip);
		}
		// (hotfix 5: how long a catch-up takes, logged once it's live)
		if (!watch_shown && !catch_t0) { catch_t0 = now; catch_from = spec->frame(); catch_sound_held = 0; }
		const int ran = spec->tick(&shown, catching ? 40.0 : 10.0);
		if (ran) score.frame(board);
		if (shown && !watch_shown) {   // (caught up: its first picture, the sound from now on)
			watch_shown = true;
			if (catch_t0) {
				char b[160];
				snprintf(b, sizeof b, "watching: caught up %u frames in %.1f s (%.0f a second), %d passes held for the sound", spec->frame() - catch_from, (now - catch_t0) / 1000.0,
				         (spec->frame() - catch_from) * 1000.0 / std::max(1.0, now - catch_t0), catch_sound_held);
				log_line(b);
				catch_t0 = 0;
			}
			adapter.mute = false;
			notices.push_back({ Notice::watching, tr::line(tr::WATCHING_P1_VS_P2, { { "p1", player_name(0) }, { "p2", player_name(1) } }) });
		}
		return shown;
	}
	if (ph == Phase::playing && session) {   // (the character select in lockstep: a guess put right shows there, a face flashing)
		// (over only once the select's byte has been off SELECT_LINGER frames: it drops for ~50 mid-select at times,
		// as the faces load, and each way out and back moved the input delay under the player's cursor)
		const bool sel = vf3net::in_select(board);
		const uint32_t f = session->frame();
		if (vf3net::scene_byte(board) != select_was) {
			select_was = vf3net::scene_byte(board);
			if (session->in_lockstep() || sel) log_line("the select's byte " + std::to_string(select_was) + " at frame " + std::to_string(f));
		}
		if (static const bool dbg = getenv("VF3_TEST_SEL_LOG") != nullptr; dbg && board.profile->mode) {   // (tests: the mode's screen, each change)
			static int screen_was = -1;
			const int m = board.ram[board.profile->mode ^ 3], screen = m == 5 ? board.ram[(board.profile->mode + 8) ^ 3] : -m;
			if (screen != screen_was) { screen_was = screen; log_line("(test) the mode " + std::to_string(m) + ", its screen " + std::to_string(screen) + " at frame " + std::to_string(f)); }
		}
		if (sel) select_off_from = UINT32_MAX;
		else if (select_off_from == UINT32_MAX) select_off_from = f;
		const bool want = vf3net::SELECT_LOCKSTEP && (sel || (session->in_lockstep() && f - select_off_from < SELECT_LINGER));
		if (want != session->in_lockstep()) {
			session->set_lockstep(want);
			log_line((want ? "the character select: in lockstep, input delay " + std::to_string(session->delay_now()) : "the character select over: rollback again, input delay " + std::to_string(session->delay())) +
			         " (frame " + std::to_string(f) + ", " + std::to_string(session->confirmed()) + " confirmed)");
		}
	}
	// A Rooms 2 seat's Starts. Only a Start that would start a match the lobby hasn't seated is ever taken out: every
	// other one goes in as pressed (the winner skipping the win poses, the challenger's, the select's and the stage's).
	const int me = local_player();
	const bool r2_play = room2_in_seat() && ph == Phase::playing && session && both_in;   // (the seat's match on, both have been in)
	// (the match's rounds to win, the host's setting both play, read at the seat's start; and this player beaten: the other
	// has won the match's rounds, as the RAM has it this frame, from the deciding KO on. Only this player's Start can
	// then be a rematch of their own; before it, or as the winner, a Start is never one)
	if (!both_in) r2_to_win = [this] { const m3::Profile::Settings &set = board.profile->settings; return set.at && set.at + size_t(set.rounds_vs) < board.backup.size() ? int(board.backup[set.at + size_t(set.rounds_vs)]) : 0; }();
	// (kept from the deciding KO till a new match is on, both in at 0-0: the game clears the rounds a moment after the loser's out)
	if (!r2_play) r2_lost = false;
	else if (r2_to_win >= 1 && r2_to_win <= 5 ? score.rounds_now(me ^ 1) >= r2_to_win && score.rounds_now(me ^ 1) > score.rounds_now(me) : score.rounds_now(me ^ 1) > score.rounds_now(me)) r2_lost = true;   // (R-49: a tie at the rounds to win isn't lost)
	else if (score.players_now() == 3 && score.rounds_now(0) == 0 && score.rounds_now(1) == 0) r2_lost = false;
	const bool r2_beaten = r2_lost;
	if (room2_in_seat() && (input & 0x7fff & ~REPICK_BIT)) r2->touched = true;   // (this player's own input in this match: not away)
	if (room2_in_seat() && r2_lost && (input & vf3net::START_BUTTON)) r2->playon_pressed = true;   // (their rematch's Start: the play-on's 20 s stopped)
	// The loser's Start for a rematch, with the lobby moving on to the next in the room's line: taken out. Once the match is
	// decided (room2_moving_on: the lobby calling the next, or about to), the player out of the game's; and before the held
	// reading has them out, from the deciding KO, with someone READY in the line (the lobby will move on): a Start then takes
	// the loser straight to the rematch's select (2 frames after the KO), seconds before the held reading, so it's taken out
	// for the beaten player only. The winner's goes in (skipping the win poses and the replay as offline), and every Start
	// before the deciding KO and at the select; the two playing on (nobody READY), a rematch as ever
	// (from the KO till the session ends: the lobby's PLAYING, then DECIDED once the other game's report is in (its own may
	// be later: on a slow link the gap was seconds, and a mashed Start in it gave the rematch's select), then READY)
	// (6b, the gate's VF2 loser_mashes: the lobby already seating the next pair (CONNECTING, this player back in the line)
	// while this session still plays the winner's ending: the loser's Start held then too, never a rematch the arcade
	// starts with both in after the lobby moved on)
	const bool r2_moved_on = r2 && (r2->pos != 0 || r2->phase == "CONNECTING");   // (no room member in a Quick match or a code's room: r2 null)
	const bool r2_ko_hold = r2_play && r2_beaten && (r2->next_ready() || room2_moving_on() || r2->phase == "READY" || r2_moved_on) &&
	                        (r2->phase == "PLAYING" || r2->phase == "DECIDED" || r2->phase == "READY" || r2->phase == "CONNECTING") &&
	                        !vf3net::in_select(board);
	// (a game without the room's socket (refused, a proxy) hears the lobby only when it asks, every 4 s at the table: someone
	// READY just before the KO isn't known yet. So the beaten player's Start, from the deciding KO but at the select,
	// waits for a word from the lobby at most 2 s old (a poll asked at once): not lost, given late (3 frames pressed) once the
	// word's here and nobody's READY; up to 5 s, then dropped)
	if (!r2_play) r2_late_wait = r2_late_give = 0;
	const bool r2_could = r2_play && r2_beaten && !vf3net::in_select(board);   // (a Start that could be the loser's rematch)
	if (r2_late_give > 0) {   // (one held while unsure, given now: its last frames)
		input = uint16_t(input | vf3net::START_BUTTON);
		r2_late_give--;
	} else if (r2_could && ((input & vf3net::START_BUTTON) || r2_late_wait > 0) && room2_unsure(2000)) {
		if (input & vf3net::START_BUTTON) r2_late_wait = std::max(r2_late_wait, 1);
		input = uint16_t(input & ~vf3net::START_BUTTON);
		if (++r2_late_wait > 300) r2_late_wait = 0;
	} else if (r2_late_wait > 0) {
		if (r2_could) { input = uint16_t(input | vf3net::START_BUTTON); r2_late_give = 2; }
		r2_late_wait = 0;
	}
	if (r2_play && (input & vf3net::START_BUTTON) &&
	    ((score.players() != 3 && !(score.players() >> me & 1) && room2_moving_on()) || r2_ko_hold ||
	     (r2->idle_away && r2_beaten && !(score.players_now() >> me & 1)))) {   // (AWAY, out: no rematch, never back in as a challenger while AWAY)
		static int held_said = -1;   // (said once a match: a player mashing Start pressed it hundreds of times)
		if (start_edge && held_said != r2->n) { held_said = r2->n; log_line("Rooms 2: Start for a rematch held back: " + online_menu::clean_name(r2->next_name()) + " is next in the room's line"); }
		input = uint16_t(input & ~vf3net::START_BUTTON);
		r2_late_wait = r2_late_give = 0;
	}
	// A Rooms 2 seat's first match (a new pair, a fresh session): both are put in the game by their own games, so the board
	// never runs one player against the computer. The one who stays (the table's holder; side a with none) first: their
	// game presses Start for them whether or not they're at the keys (away, they just lose); then the challenger's, once
	// the one who stays is in (in VF3 the later one in picks the stage: the challenger's). The challenger's own Start
	// before then isn't lost: it's what their game presses as soon as the one who stays is in (never before them: a
	// challenger alone in the game is the board against the computer). Each a tap (3 frames) every 40 frames while that
	// player isn't in; once both are in, every Start as pressed (the select's, the stage's)
	if (room2_in_seat() && ph == Phase::playing && session && !both_in) {
		const int stay = r2->stayer == "b" ? 1 : 0;
		// (in by Start: the select's; the score's byte only from a fight. Kept once seen: the byte's player bit turns over
		// with each Start of theirs after, at the select, the stage screen and the VS screen (vf3net on the ROM), and a
		// player in never goes out before the fight)
		const uint8_t in = r2_in_seen |= vf3net::joined(board);
		// (only before the holder's Start: from it on, the mode's byte 4 (a Start's screen, ~40 frames) then 5 through the
		// select, the stage screen and the VS screen, every Start of the challenger's goes in, the joined byte later than
		// the screens; the select's Start held for the other outfit as ever (R-30, R-31). The mode 3 before: the attract)
		const int mode_now = board.profile->mode ? board.ram[board.profile->mode ^ 3] : 0;
		const bool at_select = mode_now == 4 || mode_now == 5;
		if (me != stay && !(in >> stay & 1) && !at_select) input = uint16_t(input & ~vf3net::START_BUTTON);
		if (!(in >> me & 1) && (me == stay || (in >> stay & 1))) {
			if (r2_auto_tap++ % 40 < 3) input = uint16_t(input | vf3net::START_BUTTON);
		} else r2_auto_tap = 0;
	} else r2_in_seen = 0;
	// The winner's fighter kept (the room's Winner may change character off, the default; D-18): at a seat's first select,
	// the one who stays has their cursor steered by their own game to where it was at the select they last won from (read
	// from the game's RAM, sel_cursor), a press a step and a look at where it is, then confirmed, Start held round it for
	// the outfit they had; their own input left out till the select's over. The challenger picks freely; at a rematch's
	// select (a play-on) the arcade keeps its winner in already. Where each player's cursor was is kept as the select goes
	// (not at a rematch's select they won the match before: the arcade's choice, not theirs)
	if (room2_in_seat() && ph == Phase::playing && session) {
		// (tests: VF3_ROOM2_PICK=row,col,word;...: this player's own pick at each select in turn, steered the same way)
		static const std::vector<SelPick> test_picks = [] {
			std::vector<SelPick> v;
			if (const char *e = getenv("VF3_ROOM2_PICK"))
				for (std::string all = std::string(e) + ";"; !all.empty(); all.erase(0, all.find(';') + 1)) {
					int r = -1, c = -1, w = 0;
					if (sscanf(all.c_str(), "%d,%d,%d", &r, &c, &w) >= 2) { SelPick s; s.row = r; s.col = c; s.press = uint16_t(w); v.push_back(s); }
				}
			return v;
		}();
		// (the select by the mode's byte, 5 from Start through it and the stage screen: the scene byte is 4 on a challenger's)
		const bool sel = board.profile->mode && board.ram[board.profile->mode ^ 3] == 5;
		const size_t at = session->inputs(me).size();   // (the frame this input is for: a step that doesn't run one is asked again)
		// (the one who stays, their fighter to be kept: their own presses left out from the seat's start, not only from the
		// select's (one just before it would land at its first frames, the input delay later, and pick the fighter the
		// cursor starts on); the seat's Start pressed for them goes in)
		const bool keep_rule = !r2->has_rules || !r2->rule_change;
		const bool keep_soon = sel_phase == 0 && !both_in && ((keep_rule && r2->stayer == (me == 0 ? "a" : "b") && sel_keep.col >= 0) || !test_picks.empty());
		if (keep_soon) input = uint16_t(input & vf3net::START_BUTTON);
		if (sel && sel_phase != 1) {   // (a select begins)
			sel_phase = 1;
			sel_base = at;
			sel_now = {};
			sel_recording = !(both_in && sel_won_last);
			// (hotfix 2, foops: a holder whose win wasn't kept as one (a challenger who won, a forfeit, a void, a side changed):
			// their last pick is the one they hold the table with; none known (won before any select of theirs): free once)
			if (sel_won_last && keep_rule && r2->holder == (me == 0 ? "a" : "b") && sel_keep.col < 0 && sel_last.col >= 0) {
				sel_keep = sel_last;
				log_line("Rooms 2: the holder's pick not kept as a win's: their last pick kept instead");
			}
			// (hotfix 3: only the one who won the match just decided, never its loser: hotfix 2 locked a play-on's loser)
			sel_playing = sel_won_last && keep_rule && r2->holder == (me == 0 ? "a" : "b") && sel_keep.col >= 0;
			if (sel_playing)
				log_line("Rooms 2: the winner keeps their fighter: the cursor to row " + std::to_string(sel_keep.row) + ", column " + std::to_string(sel_keep.col) +
				         ", picked with " + std::to_string(sel_keep.press) + ", fighter " + std::to_string(sel_keep.fighter));
		} else if (!sel && sel_phase == 1) {   // (and it's over)
			sel_phase = 2;
			sel_ends++;
			const int got = sel_fighter(me);
			// (6e: the fighter byte is the outfit itself, whichever side (13 on: the second outfit; player 1 by Start held,
			// player 2 without), so a holder moved from player 2 to player 1 keeps it by Start held, and does (the harness's
			// lock_side). But two on one fighter never wear one outfit: the ROM won't confirm a pick of the outfit the other
			// player's on (their cursor resting there counts: player 2's starts on column 5), and once they've picked it, gives
			// the other. The fighter kept then, the outfit the game's, as VF2 says it: the gate's "NOT kept: 3, not 16", a
			// challenger on 16 already)
			const bool mirror = got >= 0 && got < 26 && sel_keep.fighter >= 0 && got != sel_keep.fighter && got % 13 == sel_keep.fighter % 13 && sel_fighter(me ^ 1) == sel_keep.fighter;
			if (sel_playing) log_line(got == sel_keep.fighter || mirror ? "Rooms 2: the winner's fighter kept: " + std::to_string(got) + (mirror ? " (the outfit the game's: the opponent has " + std::to_string(sel_keep.fighter) + ", the same fighter)" : "")
			                                                    : "Rooms 2: the winner's fighter NOT kept: " + std::to_string(got) + ", not " + std::to_string(sel_keep.fighter));
			if (sel_recording && sel_now.col >= 0) {
				sel_now.fighter = got;
				sel_last = sel_now;
				log_line("Rooms 2: this player's pick at the select: row " + std::to_string(sel_now.row) + ", column " + std::to_string(sel_now.col) + ", with " + std::to_string(sel_now.press) + ", fighter " + std::to_string(sel_now.fighter));
			}
			sel_recording = sel_playing = false;
		}
		if (sel_phase == 1) {
			int row = -1, col = -1;
			const bool on = sel_cursor(me, row, col);
			const SelPick *test_pick = test_picks.empty() ? nullptr : &test_picks[size_t(sel_ends) % test_picks.size()];
			// (hotfix 3: the fighter's screen only (the mode's sub-screen 18): from the stage screen on, the player's own input)
			const bool on_fighters = !board.profile->mode || board.ram[(board.profile->mode + 8) ^ 3] == 18;
			const SelPick *to = !on_fighters ? nullptr : sel_playing ? &sel_keep : test_pick;
			if (to) {
				uint16_t steer = 0;
				const int cyc = std::max(16, 2 * delay_now() + 8), c = int((at - std::min(at, sel_base)) % size_t(cyc));
				if (on) {
					if (row != to->row) { if (c < 2) steer = row < to->row ? 2 : 1; }
					else if (col != to->col) { if (c < 2) steer = col < to->col ? 8 : 4; }
					else if (to->fighter >= 0 && to->fighter < 26) {
						// (on it, the fighter known: the outfit by Start, held the whole time on the cell, not only round the
						// button. The game reads Start for the outfit after the button, not at its press (the harness: a pick
						// "with 16" (no Start at the press) gave 13, and the lock's Start, let go 4 frames after the button, lost
						// a winner's 13 one time in 3: "NOT kept: 0, not 13"). Start held gives a side's other outfit: player 1
						// +13, player 2 the first (its plain pick is 13 on: on the ROM). One long hold: each new Start would turn
						// the joined byte's bit over again)
						const bool other = me == 0 ? to->fighter >= 13 : to->fighter < 13;
						const uint16_t rest = uint16_t((to->press & ~0xF0 & ~vf3net::START_BUTTON) | (other ? vf3net::START_BUTTON : 0));
						const uint16_t button = (to->press & 0xF0) ? uint16_t(to->press & 0xF0) : uint16_t(0x10);
						steer = rest;
						if (c >= 3 && c < 5) steer = uint16_t(rest | button);
					} else {   // (on it: picked with the word it was, its outfit's part (Start, Up) held round the button)
						if (c < 8) steer = uint16_t(to->press & ~0xF0);
						if (c >= 3 && c < 5) steer = to->press ? to->press : uint16_t(0x10);
					}
				}
				input = steer;
			}
			if (sel_recording && on) {
				sel_now.row = row;
				sel_now.col = col;
				if ((input & 0xF0) && !(sel_was & 0xF0)) sel_now.press = uint16_t(input & ~(12 | 3));
			}
			if (static const bool dbg = getenv("VF3_TEST_SEL_LOG") != nullptr; dbg) {   // (tests: the select as it goes, a line each change)
				static std::string last;
				const std::string now_s = std::to_string(int(on)) + " " + std::to_string(row) + " " + std::to_string(col) + " " + std::to_string(input);
				if (now_s != last) { last = now_s; log_line("(test) select: on row col input " + now_s + " k" + std::to_string(at - std::min(at, sel_base)) + " fighter " + std::to_string(sel_fighter(me)) + " (frame " + std::to_string(at) + ")" + (sel_playing ? " (keeping)" : "")); }
			}
			sel_was = input;
		}
	}
	if (session) snapper.before_step(*session);   // (a snapshot's copy the step could save over: stopped first, tried again)
	// (this game knows the winner's re-pick: room2_repick; the bit left out once this side has begun one, its telling)
	if (room2_in_seat() && ph == Phase::playing && session && !r2_repick_want) input = uint16_t(input | REPICK_BIT);
	if (!(ph == Phase::playing && session && session->step(input))) return false;
	if (room2_in_seat()) {
		const std::vector<uint16_t> &theirs = session->inputs(local_player() ^ 1);
		for (; r2_repick_scan < theirs.size(); r2_repick_scan++) {
			const bool bit = (theirs[r2_repick_scan] & REPICK_BIT) != 0;
			if (!r2_peer_repick) {
				if (bit) { r2_peer_repick = true; log_line("Rooms 2: the other's game knows the winner's re-pick"); }
				continue;
			}
			r2_repick_gone = bit ? 0 : r2_repick_gone + 1;
			if (r2_repick_gone == 3) log_line("Rooms 2: the other's game has begun the winner's re-pick (told by its inputs, frame " + std::to_string(r2_repick_scan) + ")");
			r2_repick_seen = r2_repick_gone >= 3;
		}
	}
	score.frame(board);   // (the score between the two, from the game's RAM: vf3net::Score)
	if (feed.on()) {   // (the frames confirmed since, to go to the lobby with the score: nothing waits for it)
		feed.take(*session);
		snapper.step(*session, adapter, feed.match(), now);   // (a snapshot, if the lobby asked: copied and packed off this thread)
		vfnet::watch::Info i;
		for (int p = 0; p < 2; p++) {
			i.wins[p] = uint8_t(std::clamp(score.matches[p], 0, 255));
			i.rounds[p] = uint8_t(std::clamp(score.rounds[p], 0, 255));
		}
		feed.set_info(i);
	}
	if (!adapter.after_frame)
		adapter.after_frame = [this](uint32_t f) {
			ConfBytes &e = conf_ring[f % conf_ring.size()];
			if (vf3net::Score::bytes(board, e.r)) e.f = f;
		};
	for (const uint32_t upto = session->confirmed(); conf_fed < upto; conf_fed++) {   // (the frames run for good since)
		const ConfBytes &e = conf_ring[conf_fed % conf_ring.size()];
		if (e.f != conf_fed) continue;
		score_conf.feed(e.r);
		// (the match decided at its deciding KO, the winner's rounds at the rounds to win, as the frames run for good have
		// it: the same frame in both games, whatever a Start after it (the loser's straight back in, no frames out))
		const int tw = r2_to_win;
		if (tw >= 1 && tw <= 5) {
			const bool won0 = e.r[0] >= tw, won1 = e.r[1] >= tw;
			// (R-49: both at the rounds to win on the same frame (a double KO, a draw at match point) isn't the match over: the
			// ROM plays a deciding round (VF1 3-3 back to 2-2, VF2 2-2 back to 1-1, on the two-board testers' straight board),
			// so decided only when one side is ahead at the rounds to win; a draw only if the game started a match again with
			// neither ahead, which none of the three was seen to do)
			if (conf_armed && (won0 || won1) && e.r[0] != e.r[1]) { conf_winner = e.r[0] > e.r[1] ? 1 : 2; conf_armed = false; conf_tie = false; }
			else if (conf_armed && won0 && won1) conf_tie = true;
			else if (conf_armed && conf_tie && e.r[0] == 0 && e.r[1] == 0) { conf_winner = 0; conf_armed = false; conf_tie = false; }
			else if (!won0 && !won1 && e.r[0] == 0 && e.r[1] == 0 && (e.r[2] & 3) == 3 && !conf_armed) { conf_armed = true; conf_tie = false; conf_winner = -1; }
		}
	}
	if (score_conf.players() == 3) both_in_conf = true;
	if (score.players() == 3) both_in = true;
	if (room2_in_seat()) {   // (the log: who's in the game and each one's rounds, as the RAM has them, each time it changes)
		const uint32_t g = uint32_t(score.players_now()) | uint32_t(score.rounds_now(0)) << 8 | uint32_t(score.rounds_now(1)) << 16;
		if (g != r2_game_seen) {
			r2_game_seen = g;
			const uint8_t in = score.players_now();
			log_line(std::string("the game: in it ") + (in == 3 ? "both" : in == 1 ? "player 1 only" : in == 2 ? "player 2 only" : "no one") + ", rounds " +
			         std::to_string(score.rounds_now(0)) + "-" + std::to_string(score.rounds_now(1)) + " (frame " + std::to_string(session->inputs(local_player()).size()) + ", this player " + std::to_string(local_player() + 1) + ", rounds to win " + std::to_string(r2_to_win) + ")");
		}
		// (a check, for the log: one player alone in the game for 5 s before both have been in, the board running them against
		// the computer at a seat's start, which a seat's Starts never let happen)
		const uint8_t in = score.players_now();
		r2_alone = !both_in && (in == 1 || in == 2) && !vf3net::in_select(board) ? r2_alone + 1 : 0;   // (at the select, a pick made isn't a fight: VF1 and VF2 count one in from their pick)
		if (r2_alone == 300) log_line("Rooms 2: (check) one player alone in the game for 5 s at the seat's start: the board running them against the computer");
	}
	if (held_before == 3 && score.players() != 3) decided_in = uint8_t(score.players());   // (the match decided: who's in, the winner)
	held_before = uint8_t(score.players());
	const uint8_t in_now = score.players_now();
	for (int p = 0; p < 2; p++)
		if ((in_before >> p & 1) && !(in_now >> p & 1)) out_from[p] = session->inputs(local_player()).size() - 1;   // (this frame's)
	in_before = in_now;
	return true;
}

bool Online::next_notice(Notice &n)
{
	if (notices.empty()) return false;
	n = notices.front();
	notices.pop_front();
	return true;
}

void Online::set_delay(int setting)
{
	auto_delay = setting < 0;
	auto_done = false;
	adelay = {};   // (Auto again: from the ping as it is now)
	if (session && !auto_delay) session->set_delay(setting);
}

std::string Online::status() const
{
	if (ph == Phase::watching) return watch_status();   // (finding it, its start, catching up: under STARTING THE MATCH with the menu closed)
	const std::string who = session && !session->opponent_name().empty() ? opponent() : online_menu::clean_name(peer_name);
	if (rooms) {
		const bool relay = via_relay();
		if (checking) return who.empty() ? std::string(relay ? tr::ST_CHECKING_PING_ANON_RELAY : tr::ST_CHECKING_PING_ANON)
		                                 : tr::fill(relay ? tr::ST_CHECKING_PING_RELAY : tr::ST_CHECKING_PING, { { "name", who } });
		switch (st) {
		case Step::getting_ready: return tr::ST_GETTING_READY;
		case Step::opening: return tr::ST_OPENING_ROOM;
		case Step::waiting:   // (a random match's host waits too: for the opponent the lobby found, no code to send)
			if (random) return who.empty() ? std::string(tr::ST_CONNECTING_OPPONENT) : tr::fill(tr::ST_CONNECTING_TO, { { "name", who } });
			return tr::SEND_THE_CODE;
		case Step::searching:
			if (!note.empty()) return note.str();   // (an opponent passed over, the service hard to reach)
			return players > 1 ? tr::fill(tr::ST_LOOKING_N, { { "n", std::to_string(players - 1) } }) : std::string(tr::ST_LOOKING);
		case Step::finding:
			if (queue_at > 0) {
				return tr::fill(tr::IN_LINE, { { "code", room_code() }, { "n", std::to_string(queue_at) }, { "of", std::to_string(queue_len) } });
			}
			if (patient()) return patient_for.empty() ? tr::fill(tr::ST_WAITING_HOST_REOPEN, { { "code", room_code() } })
			                                          : tr::fill(tr::ST_WAITING_REOPEN, { { "name", patient_for }, { "code", room_code() } });
			return tr::fill(tr::ST_FINDING_ROOM, { { "code", room_code() } });
		case Step::connecting:
			if (session && session->game_started()) return relay ? tr::ST_STARTING_RELAY : tr::ST_STARTING;
			if (session && room->locked()) return who.empty() ? std::string(relay ? tr::ST_CONNECTED_READY_ANON_RELAY : tr::ST_CONNECTED_READY_ANON)
			                                                  : tr::fill(relay ? tr::ST_CONNECTED_READY_RELAY : tr::ST_CONNECTED_READY, { { "name", who } });
			return who.empty() ? std::string(tr::ST_CONNECTING_OTHER) : tr::fill(tr::ST_CONNECTING_TO, { { "name", who } });
		default: break;
		}
	}
	if (!session) return "";
	switch (ph) {
	case Phase::hosting:
		if (who.empty()) return tr::ST_WAITING_PLAYER;
		return tr::fill(tr::ST_JOINING_YOU, { { "name", who } });
	case Phase::joining:
		if (session->game_started()) return tr::ST_STARTING;
		if (!who.empty()) return tr::fill(tr::ST_GETTING_SETTINGS, { { "name", who } });
		return tr::fill(tr::ST_CONNECTING_TO, { { "name", joining_to } });
	case Phase::playing:
		return tr::fill(tr::ST_PLAYING, { { "name", who } });
	default:
		return "";
	}
}

// (a Rooms 2 room's footer: who plays next (the one called, else the first READY in the line), this player's own name in gold)
void Online::room2_next_cell(game_menu::net_cells &c) const
{
	if (!r2 || !r2->have_state) return;
	const RoomMember &m = *r2;
	// (the match on screen ended and the lobby's seated the next one already (the table's match number ahead of the one
	// this seat's session plays, or the one a watcher's shown): the next is the challenger now at the table, the one who
	// isn't the new match's holder, not the line's first (the one after them). VF4's, from a tester)
	const bool ahead = m.match_n >= 0 && (m.in_seat ? m.played_n >= 0 && m.match_n > m.played_n : m.shown_n >= 0 && m.match_n > m.shown_n);
	if (ahead && m.has_a && m.has_b) {
		std::string other;   // (the challenger's side)
		if (m.match_side == "a" || m.match_side == "b") other = m.match_side == "a" ? "b" : "a";
		else if (!m.match_holder.empty() && (m.a.name == m.match_holder) != (m.b.name == m.match_holder)) other = m.a.name == m.match_holder ? "b" : "a";
		if (!other.empty()) {
			c.next = other == "a" ? m.a.name : m.b.name;
			c.next_me = !c.next.empty() && m.pos == 0 && m.side == other;
			return;
		}
	}
	c.next = m.next_name();
	c.next_me = !c.next.empty() && m.pos >= 1 && (m.ready_you || m.ready_place() == 1);
}

bool Online::connection(game_menu::net_cells &c, bool detailed) const
{
	cells_at = now;
	if (ph == Phase::watching) {   // (a watched match: who plays, the score, how far behind, how many watch)
		if (!spec || !watch_shown) return false;
		c = {};
		c.watching = true;
		c.name = tr::WATCHING;   // (the cell's word, set again as it's drawn: menu.cpp)
		const vfnet::watch::Info &i = spec->info();
		// (a Rooms 2 room's: no score but between the same two again (a play-on), who plays next instead)
		if (!r2 || i.wins[0] + i.wins[1] > 0) c.score = player_name(0) + "  " + std::to_string(i.wins[0]) + "\xE2\x80\x93" + std::to_string(i.wins[1]) + "  " + player_name(1);
		room2_next_cell(c);
		c.watchers = watch_watchers;
		c.level = spec->state() == vfnet::watch::Spectator::State::buffering ? 1 : 0;
		return true;
	}
	if (!session || ph != Phase::playing) return false;
	const auto &stt = session->stats();
	c = {};
	c.watchers = watchers();
	c.name = opponent();
	room2_next_cell(c);
	c.relay = via_relay();
	c.interrupted = session->interrupted();
	c.ping = int(stt.rtt_ms + 0.5);
	c.delay = session->delay();
	c.rollback = stt.rollback_max;
	// How good, by what the player feels rather than by the ping: Auto's input delay and rollback hide a long way
	// (a 310 ms match at delay 7 with rollbacks of up to 7 frames played well), so it's the delay, the rollbacks' size
	// and frames held back for the other side (the game slowing: a few a second unseen) that count. Good up to 7 frames'
	// delay and rollback and 3 frames held a second; fair up to 10 and 10; poor past that, or the connection dropped.
	const double now = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
	// (the time frames were held back, a second at a time: counting the tries was one a pass, so 4 at 240 Hz for one
	// frame, and counting frames made a 400 ms hold one)
	// (and the hold going on now, so the colour turns during a long one, not after it)
	const double stalled = session->stalled_now_ms();
	// (a new count when it wasn't looked at for a while, the versus screen or between matches: a hold in a match's first
	// second otherwise spread over all that time)
	if (stalls_mark_at < 0 || stalled < stalls_mark || now - stalls_mark_at > 3000) { stalls_mark = stalled; stalls_mark_at = now; stalls_per_s = 0; }
	else if (now - stalls_mark_at >= 1000) {
		stalls_per_s = (stalled - stalls_mark) / (now - stalls_mark_at) * 1000 / (1000.0 / 57.5);   // (in frames' time a second)
		stalls_mark = stalled;
		stalls_mark_at = now;
	}
	const int worst = std::max(c.delay, c.rollback);
	c.level = c.interrupted || worst > 10 || stalls_per_s > 10 ? 2 : worst > 7 || stalls_per_s > 3 ? 1 : 0;
	if ((c.detailed = detailed)) {
		c.jitter = stt.jitter_ms;
		c.rb_avg = stt.rollbacks ? double(stt.resim_frames) / double(stt.rollbacks) : 0.0;
		c.ahead = stt.lead;
		c.frame_ms = stt.steps ? (stt.save_ms + stt.run_ms + stt.resim_ms + stt.hash_ms) / double(stt.steps) : 0.0;
	}
	return true;
}

// ---- the menu ----

namespace online_menu {

// (Create room's rules list: this many rows at most shown, each this high (screen.rcss .crow); more scroll in its box)
constexpr int CREATE_RULES_SHOWN = 6, CREATE_ROW_DP = 44;
bool room2_start_on_leave = false;
int test_create_extra = 0;   // (menutest: this many made-up rule rows more on Create room's form, its list past its column)

namespace {

// COPY CODE's "Copied": shown for a few seconds whatever makes the page again meanwhile (a room's page is made again as
// the room changes, every half second in a match: a flag of the page's own went with it at once), and only in the room
// it was copied in (one left, made or entered since: gone); the page made again when its time's up, nothing else changed
constexpr uint64_t COPIED_MS = 4000;
uint64_t copied_until = 0;
uint32_t copied_room = 0;   // (Online::room_serial then)
bool copied_now(const Online &o) { return SDL_GetTicks() < copied_until && o.room_serial() == copied_room; }
void copied(const Online &o, game_menu &menu)
{
	copied_until = SDL_GetTicks() + COPIED_MS;
	copied_room = o.room_serial();
	menu.redraw_at(copied_until);
}

const std::string NAME_LETTERS = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 .-!?";
const std::string ADDRESS_LETTERS = "0123456789.:abcdefghijklmnopqrstuvwxyz-[]";

menu_item delay_row(Online &o, OnlineSettings &s, std::function<void()> changed)
{
	return { tr::OS_DELAY, tr::OS_DELAY_HELP,
		[&o, &s] {
			if (s.delay >= 0) return s.delay == 1 ? std::string(tr::ONE_FRAME) : tr::fill(tr::N_FRAMES, { { "n", std::to_string(s.delay) } });
			return o.playing() ? tr::fill(tr::AUTO_N, { { "n", std::to_string(o.delay_now()) } }) : std::string(tr::AUTO);
		},
		[&o, &s, changed](int d) {
			s.delay = std::clamp(s.delay + d, -1, 10);
			if (o.playing()) o.set_delay(s.delay);
			changed();
		} };
}

menu_item connection_row(OnlineSettings &s, std::function<void()> changed)
{
	return { tr::OS_CONNECTION, tr::OS_CONNECTION_HELP,
		[&s] { return std::string(s.show_connection == 2 ? tr::DETAILED : s.show_connection ? tr::ON : tr::OFF); },
		[&s, changed](int d) { s.show_connection = (s.show_connection + (d < 0 ? 2 : 1)) % 3; changed(); } };
}

menu_item info(const std::string &text, bool big = false, bool heading = false)
{
	menu_item i{ text, "", {}, {}, {}, true };
	i.big = big;
	i.heading = heading;
	return i;
}

// The page made again as things are now, the row it opens on chosen by it
void again(Online &o, OnlineSettings &s, game_menu &menu, std::function<void()> changed)
{
	menu.replace(page(o, s, menu, changed), -1);
}

// ---- the screens (assets/ui/screen.rcss) ----

std::string E(const std::string &s) { return menu_escape(s); }

// A country's flag (assets/ui/flags.rcss), "" if there's none for it; and one before a name
std::string flag(const std::string &country, const std::string &cls = "flag")
{
	if (flags::index_of(country) < 0) return "";
	return "<img class=\"" + cls + "\" sprite=\"flag-" + std::string{ char(country[0] | 0x20), char(country[1] | 0x20) } + "\"/>";
}
std::string flag_and(const std::string &country, const std::string &name) { return flag(country) + E(name); }

// The button hints at the bottom: each a pad's button and a keyboard's key (none: not shown that way)
struct Hint { const char *pad, *key; tr::line what; };   // (the keys' names as they're printed: not translated)
std::string foot(bool pad, std::initializer_list<Hint> hints)
{
	std::string r = "<div class=\"foot\">";
	for (const Hint &h : hints) {
		const char *k = pad ? h.pad : h.key;
		if (k && *k) r += std::string("<div class=\"hint\"><div class=\"key") + (std::strncmp(k, "\xE2\x86", 2) == 0 ? " arrow" : "") + "\">" + E(k) + "</div><div>" + E(h.what.str()) + "</div></div>";   // (text alone in a flex row isn't drawn: in its own div)
	}
	return r + "</div>";
}

#ifdef __APPLE__
const char *const PASTE_KEY = "Cmd";
#else
const char *const PASTE_KEY = "Ctrl";
#endif

// Letters in boxes: what's typed, the next box waiting (cursor), the rest empty; a dash after the third (a code)
std::string boxes(const std::string &t, size_t n, const std::string &kind, bool cursor, bool dash, const std::string &filled = "set")
{
	std::string r = "<div class=\"codes" + std::string(kind == "nm" ? " name" : "") + "\">";
	for (size_t i = 0; i < n; i++) {
		if (dash && i == 3) r += "<div class=\"dash" + std::string(kind == "big" ? " y" : "") + "\"></div>";
		std::string cls = "box" + (kind.empty() ? "" : " " + kind), in;
		if (i < t.size()) { if (!filled.empty()) cls += " " + filled; in = E(std::string(1, t[i])); }
		else if (cursor && i == t.size()) { cls += " on"; in = "<div class=\"caret\"></div>"; }
		r += "<div class=\"" + cls + "\">" + in + "</div>";
	}
	return r + "</div>";
}

// The steps, left to right: each to do, under way, done or where it failed
enum Mark { todo, now, done, bad };
std::string steps(const std::vector<std::pair<std::string, Mark>> &v)
{
	std::string r = "<div class=\"steps\">";
	for (size_t i = 0; i < v.size(); i++) {
		if (i) r += "<div class=\"ln" + std::string(v[i - 1].second == done ? " done" : "") + "\"></div>";
		static const char *const cls[] = { "", " now", " done", " bad" };
		const std::string in = v[i].second == done ? "<img src=\"check.bmp\"/>" : v[i].second == bad ? "\xC3\x97" : v[i].second == now ? "<div class=\"pip\"></div>" : "";   // (×)
		r += "<div class=\"st" + std::string(cls[v[i].second]) + "\"><div class=\"dot\">" + in + "</div><div class=\"lbl\">" + E(v[i].first) + "</div></div>";
	}
	return r + "</div>";
}

// A pad's letters: one item each (first: the first's index), in rows; then Delete (and OK) on the last row
std::string keypad(const std::string &letters, size_t per_row, int first, int sel, bool ok, const std::string &cls)
{
	std::string r = "<div class=\"kb " + cls + "\">";
	const size_t n = letters.size();
	const size_t rows = (n + 2 + (ok ? 1 : 0) + per_row - 1) / per_row;
	size_t at = 0;
	for (size_t row = 0; row < rows; row++) {
		r += "<div class=\"kbrow\">";
		for (size_t c = 0; c < per_row && at < n; c++, at++)
			r += "<div " + menu_row(first + int(at), sel, "k") + ">" + E(std::string(1, letters[at])) + "</div>";
		if (row + 1 == rows) {
			r += "<div " + menu_row(first + int(n), sel, "k wide") + ">" + E(tr::KEY_DELETE) + "</div>";
			if (ok) r += "<div " + menu_row(first + int(n) + 1, sel, "k ok") + ">" + E(tr::KEY_OK) + "</div>";
		}
		r += "</div>";
	}
	return r + "</div>";
}

// Typing into a screen (a name, a code): a keyboard types, Backspace takes one off, Enter's done, Esc goes back, and
// Ctrl/Cmd+V pastes; a pad picks letters on the screen with A, X takes one off, Y pastes, Start's done, B goes back
struct Entry
{
	std::string text, problem;
};

bool add_to(Entry &t, const std::string &letters, size_t max, const std::string &what)
{
	bool any = false;
	for (char ch : what) {
		ch = char(toupper(uint8_t(ch)));
		if (letters.find(ch) != std::string::npos && t.text.size() < max) { t.text += ch; any = true; }
	}
	if (any) t.problem.clear();
	return any;
}

void paste_to(Entry &t, const std::string &letters, size_t max)
{
	if (char *clip = SDL_GetClipboardText()) {
		add_to(t, letters, max, clip);
		SDL_free(clip);
	}
}

bool entry_event(game_menu &menu, Entry &t, const std::string &letters, size_t max, const SDL_Event &e, const std::function<void()> &done,
                 const std::function<void()> &cancel, const std::function<void()> &typed)
{
	if (e.type == SDL_EVENT_TEXT_INPUT) {
		if (add_to(t, letters, max, e.text.text ? e.text.text : "")) typed();
		return true;
	}
	if (e.type == SDL_EVENT_KEY_DOWN) {
		const SDL_Keycode k = e.key.key;
		if (e.key.scancode == SDL_SCANCODE_BACKSPACE) { if (!t.text.empty()) t.text.pop_back(); t.problem.clear(); return true; }
		if (e.key.repeat) return true;
		if (e.key.scancode == SDL_SCANCODE_RETURN || e.key.scancode == SDL_SCANCODE_KP_ENTER) { done(); return true; }
		if (e.key.scancode == SDL_SCANCODE_ESCAPE) { cancel(); return true; }
		if (e.key.scancode == SDL_SCANCODE_V && (e.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI))) { paste_to(t, letters, max); typed(); return true; }
		// (this key turned typing on: its letter comes only as this key)
		if (menu.text_fresh() && ((k >= 'a' && k <= 'z') || (k >= '0' && k <= '9')) && !(e.key.mod & (SDL_KMOD_SHIFT | SDL_KMOD_CTRL | SDL_KMOD_GUI))) {
			if (add_to(t, letters, max, std::string(1, char(k)))) typed();
			return true;
		}
		return k >= 32 && k < 127 && !(e.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI));   // (a letter's key: its text comes as text; Space types, it doesn't press)
	}
	if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
		switch (e.gbutton.button) {
		case SDL_GAMEPAD_BUTTON_WEST: if (!t.text.empty()) t.text.pop_back(); t.problem.clear(); return true;
		case SDL_GAMEPAD_BUTTON_NORTH: paste_to(t, letters, max); typed(); return true;
		case SDL_GAMEPAD_BUTTON_START: done(); return true;
		case SDL_GAMEPAD_BUTTON_EAST: cancel(); return true;
		default: return false;   // (A presses the letter selected; the d-pad moves)
		}
	}
	return false;
}

// The pad's letters for a name and a code
const std::string NAME_PAD = "ABCDEFGHIJKLMNOPQRSTUVWXYZ!.0123456789-";

// Your name: typed (a keyboard) or picked (a pad). then: what was going on before it was asked for (none: just set)
menu_page name_page(OnlineSettings &s, game_menu &menu, std::function<void()> changed, std::function<void()> then)
{
	menu_page p{ tr::P_YOUR_NAME, "", {} };
	auto t = std::make_shared<Entry>();
	t->text = s.name;
	const size_t max = size_t(vfnet::MAX_NAME);
	auto save = [&s, &menu, t, changed, then] {
		const std::string n = clean_name(t->text);
		if (n.empty()) { t->problem = tr::NAME_NEEDS; return; }
		s.name = n;
		changed();
		menu.pop();
		if (then) then();
	};
	for (char ch : NAME_PAD)
		p.items.push_back({ std::string(1, ch), "", {}, {}, [t, ch, max] { add_to(*t, NAME_LETTERS, max, std::string(1, ch)); } });
	p.items.push_back({ tr::KEY_DELETE, "", {}, {}, [t] { if (!t->text.empty()) t->text.pop_back(); } });
	p.items.push_back({ tr::KEY_OK, "", {}, {}, save });
	p.start = 0;
	p.text = true;
	p.on_event = [&menu, t, save, max](const SDL_Event &e) {
		return entry_event(menu, *t, NAME_LETTERS, max, e, save, [&menu] { menu.pop(); }, [] {});
	};
	p.screen = [t, max](int sel, bool pad) {
		std::string r = "<div class=\"scr\"><div class=\"col\"><div class=\"title\">" + E(tr::NAME_TITLE) + "</div>"
		                "<div class=\"sub\">" + E(tr::NAME_SUB) + "</div>"
		                "<div style=\"margin-top: " + std::string(pad ? "36dp" : "64dp") + "\">" + boxes(t->text, max, "nm", true, false) + "</div>";
		if (pad) r += keypad(NAME_PAD, 14, 0, sel, true, "name");
		else r += "<div class=\"typed\"><div>" + E(tr::JUST_TYPE_IT) + "</div><div class=\"small\">" + E(tr::NAME_LETTERS) + "</div></div>";
		if (!t->problem.empty()) r += "<div class=\"problem\">" + E(t->problem) + "</div>";
		r += "</div>";
		return r + (pad ? foot(true, { { "A", "", tr::HINT_TYPE }, { "X", "", tr::HINT_DELETE }, { "Start", "", tr::HINT_SAVE }, { "B", "", tr::HINT_CANCEL } })
		                : foot(false, { { "", "Enter", tr::HINT_SAVE }, { "", "Backspace", tr::HINT_DELETE }, { "", "Esc", tr::HINT_CANCEL } })) + "</div>";
	};
	return p;
}

// Joining with a code: typed or picked, and joined at its 6th letter
menu_page code_page(Online &o, OnlineSettings &s, game_menu &menu, std::function<void()> changed)
{
	menu_page p{ tr::P_ENTER_CODE, "", {} };
	auto t = std::make_shared<Entry>();
	auto join = [&o, &s, &menu, t, changed] {
		if (t->text.size() != 6) { t->problem = tr::CODE_NEEDS_6; return; }
		tr::line err;
		if (!o.room2_enter(s, t->text, err)) { t->problem = err.str(); return; }   // (a Rooms 2 room: its line; a room as before: joined, its match on watched)
		while (menu.depth() > 1 && menu.top_name() != tr::P_ONLINE.c_str()) menu.pop();   // (back past a room's own page too: one Online page)
		again(o, s, menu, changed);   // (the Online screen: joining, step by step)
	};
	auto typed = [t, join] { if (t->text.size() == 6) join(); };
	for (char ch : CODE_LETTERS)
		p.items.push_back({ std::string(1, ch), "", {}, {}, [t, ch, typed] { if (add_to(*t, CODE_LETTERS, 6, std::string(1, ch))) typed(); } });
	p.items.push_back({ tr::KEY_DELETE, "", {}, {}, [t] { if (!t->text.empty()) t->text.pop_back(); t->problem.clear(); } });
	p.start = 0;
	p.text = true;
	p.on_event = [&menu, t, join, typed](const SDL_Event &e) {
		return entry_event(menu, *t, CODE_LETTERS, 6, e, join, [&menu] { menu.pop(); }, typed);
	};
	p.screen = [t](int sel, bool pad) {
		std::string r = "<div class=\"scr\"><div class=\"col\"><div class=\"title\">" + E(tr::CODE_TITLE) + "</div>"
		                "<div class=\"sub\">" + E(tr::CODE_SUB) + "</div>"
		                "<div style=\"margin-top: " + std::string(pad ? "36dp" : "64dp") + "\">" + boxes(t->text, 6, "", true, true) + "</div>";
		if (pad) r += keypad(CODE_LETTERS, 11, 0, sel, false, "code");
		else {   // (the keys in boxes, where the sentence has its {keys})
			const std::string keys = "</div><div class=\"key\">" + std::string(PASTE_KEY) + "</div><div>+</div><div class=\"key\">V</div><div>";
			std::string line = "<div>" + tr::fill(E(tr::CODE_PASTE), { { "keys", keys } }) + "</div>";
			for (size_t at; (at = line.find("<div></div>")) != std::string::npos;) line.erase(at, 11);   // (the words before or after the keys: none, no box)
			r += "<div class=\"typed\"><div class=\"line\">" + line + "</div>"
			     "<div class=\"small\">" + E(tr::CODE_JOINS_ITSELF) + "</div></div>";
		}
		if (!t->problem.empty()) r += "<div class=\"problem\">" + E(t->problem) + "</div>";
		r += "</div>";
		return r + (pad ? foot(true, { { "A", "", tr::HINT_TYPE }, { "X", "", tr::HINT_DELETE }, { "Y", "", tr::HINT_PASTE }, { "B", "", tr::HINT_BACK } })
		                : foot(false, { { "", "Backspace", tr::HINT_DELETE }, { "", "Esc", tr::HINT_BACK } })) + "</div>";
	};
	return p;
}

// Before playing: a name. None yet: it's asked for, then what was chosen goes on.
void named(OnlineSettings &s, game_menu &menu, std::function<void()> changed, std::function<void()> go)
{
	if (!s.name.empty()) { go(); return; }
	menu.push(name_page(s, menu, changed, go));
}

menu_page settings_page(Online &o, OnlineSettings &s, game_menu &menu, std::function<void()> changed)
{
	menu_page p{ tr::P_SETTINGS, "", {} };
	p.items.push_back(delay_row(o, s, changed));
	p.items.push_back(connection_row(s, changed));
	p.items.push_back({ tr::OS_HIDE_IP, tr::OS_HIDE_IP_HELP,
		[&s] { return std::string(s.hide_ip ? tr::ON : tr::OFF); }, [&s, changed](int) { s.hide_ip = !s.hide_ip; changed(); } });
	p.items.push_back({ tr::OS_MAX_PING, tr::OS_MAX_PING_HELP,
		[&s] { return s.max_ping > 0 ? tr::fill(tr::N_MS, { { "n", std::to_string(s.max_ping) } }) : std::string(tr::ANY); },
		[&s, changed](int d) {
			static const int steps[] = { 0, 80, 100, 150, 200, 250 };
			int i = 0;
			while (i < 5 && steps[i] != s.max_ping) i++;
			if (steps[i] != s.max_ping) i = 0;
			s.max_ping = steps[(i + (d < 0 ? 5 : 1)) % 6];
			changed();
		} });
	p.items.push_back({ tr::OS_STAGE_SELECT, tr::OS_STAGE_SELECT_HELP,
		[&s] { return std::string(s.stage_select ? tr::ON : tr::OFF); },
		[&o, &s, changed](int) {
			if (o.phase() != Online::Phase::off) return;   // (a room open or a match on: its version stays as it began)
			s.stage_select = !s.stage_select;
			changed();
		} });
	p.items.push_back({ tr::OS_CHIME, tr::OS_CHIME_HELP,
		[&s] { return std::string(s.chime ? tr::ON : tr::OFF); }, [&s, changed](int) { s.chime = !s.chime; changed(); } });
	p.items.push_back({ tr::QUICK_LISTED, tr::QUICK_LISTED_HELP,
		[&s] { return std::string(s.quick_listed ? tr::ON : tr::OFF); }, [&s, changed](int) { s.quick_listed = !s.quick_listed; changed(); } });
	p.items.push_back({ tr::BACK, "", {}, {}, [&menu] { menu.pop(); } });
	return p;
}

// Playing by address: on the same network (Wi-Fi, a cable) or both on a VPN like Tailscale, no online service. The
// host's address typed (a keyboard) or picked (a pad): as the host's screen shows it, four numbers with dots, a name,
// either with :port, or an IPv6 address in [ ]. (Typed in capitals, as the other screens: clean_address lowers them.)
const std::string ADDRESS_PAD = "0123456789.:ABCDEFGHIJKLMNOPQRSTUVWXYZ-[]";
menu_page join_address_page(Online &o, OnlineSettings &s, game_menu &menu, std::function<void()> changed)
{
	menu_page p{ tr::P_JOIN_ADDRESS, "", {} };
	auto t = std::make_shared<Entry>();
	t->text = s.address;
	for (char &ch : t->text) ch = char(toupper(uint8_t(ch)));
	const size_t max = 64;
	auto join = [&o, &s, &menu, t, changed] {
		const std::string a = clean_address(t->text);
		if (a.empty()) { t->problem = tr::ADDR_TYPE; return; }
		s.address = a;
		changed();
		tr::line err;
		if (!o.join(s, err)) { t->problem = err.str(); return; }
		while (menu.depth() > 1 && menu.top_name() != tr::P_ONLINE.c_str()) menu.pop();   // (this page, Play by address and More: the Online screen, joining)
		again(o, s, menu, changed);
	};
	for (char ch : ADDRESS_PAD)
		p.items.push_back({ std::string(1, ch), "", {}, {}, [t, ch, max] { add_to(*t, ADDRESS_PAD, max, std::string(1, ch)); } });
	p.items.push_back({ tr::KEY_DELETE, "", {}, {}, [t] { if (!t->text.empty()) t->text.pop_back(); t->problem.clear(); } });
	p.items.push_back({ tr::KEY_OK, "", {}, {}, join });
	p.start = 0;
	p.text = true;
	p.on_event = [&menu, t, join, max](const SDL_Event &e) {
		return entry_event(menu, *t, ADDRESS_PAD, max, e, join, [&menu] { menu.pop(); }, [] {});
	};
	p.screen = [t](int sel, bool pad) {
		std::string r = "<div class=\"scr\"><div class=\"col\"><div class=\"title\">" + E(tr::ADDR_TITLE) + "</div>"
		                "<div class=\"sub\">" + E(tr::ADDR_SUB) + "</div>"
		                "<div class=\"address\">" + (t->text.empty() ? std::string("&nbsp;") : E(t->text)) + "</div>";
		if (pad) r += keypad(ADDRESS_PAD, 14, 0, sel, true, "name");
		else r += "<div class=\"typed\"><div>" + E(tr::JUST_TYPE_IT) + "</div><div class=\"small\">" + E(tr::ADDR_LETTERS) + "</div></div>";
		if (!t->problem.empty()) r += "<div class=\"problem\">" + E(t->problem) + "</div>";
		r += "</div>";
		return r + (pad ? foot(true, { { "A", "", tr::HINT_TYPE }, { "X", "", tr::HINT_DELETE }, { "Start", "", tr::HINT_JOIN }, { "B", "", tr::HINT_CANCEL } })
		                : foot(false, { { "", "Enter", tr::HINT_JOIN }, { "", "Backspace", tr::HINT_DELETE }, { "", "Esc", tr::HINT_CANCEL } })) + "</div>";
	};
	return p;
}

menu_page address_page(Online &o, OnlineSettings &s, game_menu &menu, std::function<void()> changed)
{
	menu_page p{ tr::P_PLAY_ADDRESS, tr::ADDR_PAGE_NOTE, {} };
	auto problem = std::make_shared<std::string>();
	menu_item h{ tr::ADDR_HOST, tr::ADDR_HOST_HELP, {}, {},
		[&o, &s, &menu, problem, changed] {
			named(s, menu, changed, [&o, &s, &menu, problem, changed] {
				tr::line err;
				if (!o.host(s, err)) { *problem = err.str(); return; }
				while (menu.depth() > 1 && menu.top_name() != tr::P_ONLINE.c_str()) menu.pop();   // (this page and More: the Online screen, waiting)
				again(o, s, menu, changed);
			});
		} };
	h.below = [problem] { return *problem; };
	p.items.push_back(h);
	p.items.push_back({ tr::ADDR_JOIN, tr::ADDR_JOIN_HELP, {}, {},
		[&o, &s, &menu, changed] { named(s, menu, changed, [&o, &s, &menu, changed] { menu.push(join_address_page(o, s, menu, changed)); }); } });
	p.items.push_back({ tr::ADDR_PORT, tr::ADDR_PORT_HELP,
		[&s] { return std::to_string(s.port); },
		[&s, changed](int d) { s.port = std::clamp(s.port + d, 1024, 65535); changed(); } });
	p.items.push_back({ tr::BACK, "", {}, {}, [&menu] { menu.pop(); } });
	return p;
}

// A screen page: B / Esc closes the menu (back to the game, what's going on going on), not back a page
bool closes(game_menu &menu, const SDL_Event &e)
{
	if ((e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_EAST) ||
	    (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.scancode == SDL_SCANCODE_ESCAPE)) {
		menu.close();
		return true;
	}
	return false;
}

std::string clock(int seconds) { char b[16]; snprintf(b, sizeof b, "%d:%02d", seconds / 60, seconds % 60); return b; }

// B or Esc: back a page
bool backs(game_menu &menu, const SDL_Event &e)
{
	if ((e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_EAST) ||
	    (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && (e.key.scancode == SDL_SCANCODE_ESCAPE || e.key.scancode == SDL_SCANCODE_BACKSPACE))) {
		menu.pop();
		return true;
	}
	return false;
}

// A room's name, typed as a player's is (and '): up to 16
const std::string ROOM_LETTERS = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 .-!?'";
const std::string ROOM_PAD = "ABCDEFGHIJKLMNOPQRSTUVWXYZ!.0123456789-'";
std::string room_clean(const std::string &s)
{
	std::string out;
	for (char ch : s) {
		ch = char(toupper(uint8_t(ch)));
		if (ROOM_LETTERS.find(ch) != std::string::npos && out.size() < 16) out += ch;
	}
	while (!out.empty() && out.back() == ' ') out.pop_back();
	while (!out.empty() && out.front() == ' ') out.erase(out.begin());
	return out;
}
// (the name filled in: the room's data, sent to the lobby and shown to everyone as it is: not translated)
std::string room_name_of(const OnlineSettings &s) { return s.room_name.empty() ? room_clean(s.name + "'S ROOM") : s.room_name; }

menu_page room_name_page(OnlineSettings &s, game_menu &menu, std::function<void()> changed)
{
	menu_page p{ tr::P_ROOM_NAME, "", {} };
	auto t = std::make_shared<Entry>();
	t->text = room_name_of(s);
	auto save = [&s, &menu, t, changed] {
		const std::string n = room_clean(t->text);
		if (n.empty()) { t->problem = tr::ROOM_NAME_NEEDS; return; }
		s.room_name = n;
		changed();
		menu.pop();
	};
	for (char ch : ROOM_PAD)
		p.items.push_back({ std::string(1, ch), "", {}, {}, [t, ch] { add_to(*t, ROOM_LETTERS, 16, std::string(1, ch)); } });
	p.items.push_back({ tr::KEY_DELETE, "", {}, {}, [t] { if (!t->text.empty()) t->text.pop_back(); } });
	p.items.push_back({ tr::KEY_OK, "", {}, {}, save });
	p.start = 0;
	p.text = true;
	p.on_event = [&menu, t, save](const SDL_Event &e) { return entry_event(menu, *t, ROOM_LETTERS, 16, e, save, [&menu] { menu.pop(); }, [] {}); };
	p.screen = [t](int sel, bool pad) {
		std::string r = "<div class=\"scr\"><div class=\"col\"><div class=\"title\">" + E(tr::ROOM_NAME_TITLE) + "</div>"
		                "<div class=\"sub\">" + E(tr::ROOM_NAME_SUB) + "</div>"
		                "<div class=\"roomname\">" + E(t->text) + "<span class=\"caret\"></span></div>";
		if (pad) r += keypad(ROOM_PAD, 14, 0, sel, true, "name");
		else r += "<div class=\"typed\"><div>" + E(tr::JUST_TYPE_IT) + "</div><div class=\"small\">" + E(tr::ROOM_NAME_LETTERS) + "</div></div>";
		if (!t->problem.empty()) r += "<div class=\"problem\">" + E(t->problem) + "</div>";
		r += "</div>";
		return r + (pad ? foot(true, { { "A", "", tr::HINT_TYPE }, { "X", "", tr::HINT_DELETE }, { "Start", "", tr::HINT_SAVE }, { "B", "", tr::HINT_CANCEL } })
		                : foot(false, { { "", "Enter", tr::HINT_SAVE }, { "", "Backspace", tr::HINT_DELETE }, { "", "Esc", tr::HINT_CANCEL } })) + "</div>";
	};
	return p;
}

// Create room: its name (filled in) and whether it's listed in Rooms (not, by default: the code only, as every room
// before). Every match in it may be watched by anyone with the code; after each, the next in line plays the host.
// (Players in the room's values: no limit, 2 to 16, then no limit again; d -1 the other way)
// (a room's Max ping: Any, then Online settings' steps; one from elsewhere (another game's room) starts at Any)
static int room2_next_ping(int now, int d)
{
	static const int steps[] = { 0, 80, 100, 150, 200, 250 };
	int i = 0;
	while (i < 5 && steps[i] != now) i++;
	if (steps[i] != now) i = 0;
	return steps[(i + (d < 0 ? 5 : 1)) % 6];
}
static std::string room2_ping_text(int ms) { return ms > 0 ? tr::fill(tr::N_MS, { { "n", std::to_string(ms) } }) : std::string(tr::ANY); }
static int room2_next_max(int now, int d)
{
	static const int steps[] = { 0, 2, 3, 4, 5, 6, 8, 10, 12, 16 };
	int i = 0;
	for (int k = 0; k < 10; k++) if (steps[k] == now) i = k;
	return steps[(i + (d < 0 ? 9 : 1)) % 10];
}

// Create room (the owner's layout B1, no section labels): one column, the room (its name, listed or not), then its rules, at
// most 6 rows shown,
// a list that scrolls in its box past them, then a strip with the selected row's help; the keys' hints at the bottom left
// and CREATE at the right. The rules start as the player last made a room (kept with their settings: the owner, 28 Nov), are sent with the create, and Room settings changes them later. Their list
// scrolls (more rules to come), the help strip and CREATE where they are
menu_page create_room_page(Online &o, OnlineSettings &s, game_menu &menu, std::function<void()> changed)
{
	menu_page p{ tr::P_CREATE_ROOM, "", {} };
	auto problem = std::make_shared<std::string>();
	const int rooms = o.rooms_state();
	const bool listing = rooms != 3 && rooms != 4;   // (no Rooms at the lobby, or no lobby: nothing to be listed in)
	struct rules_now { bool change = false, side = false, dural = false, stage = true, custom = false; int max = 0, ping = 0; std::vector<bool> extra; };
	auto r = std::make_shared<rules_now>();
	// (the rules the player last made a room with, kept with their settings: the owner, 28 Nov (none kept before))
	r->change = s.rule_change; r->side = false; r->dural = s.rule_dural; r->stage = s.rule_stage; r->max = s.rule_max; r->custom = s.rule_custom;
	r->ping = s.room_ping();   // (Max ping: as last made, or, never chosen, Online settings' own)
	r->extra.assign(size_t(std::max(0, test_create_extra)), false);
	auto onoff = [](bool v) { return std::string(v ? tr::ON : tr::OFF); };
	const int name = 0, listed = listing ? 1 : -1;
	menu_item nm{ tr::ROOM_NAME_FIELD, tr::CREATE_ROOM_NOTE, [&s] { return room_name_of(s); }, [](int) {}, [&s, &menu, changed] { menu.push(room_name_page(s, menu, changed)); } };
	p.items.push_back(nm);   // (Left / Right: nothing; Enter: its name typed, on a page of its own)
	if (listing)
		p.items.push_back({ tr::LISTED_IN_ROOMS, tr::CREATE_ROOM_NOTE, [&s, onoff] { return onoff(s.room_who != 0); }, [&s, changed](int) { s.room_who = s.room_who ? 0 : 2; changed(); } });
	// the rules, in Room settings' order: Left / Right, Enter, the pad's A or a click its next value (the "<" back)
	const int first_rule = int(p.items.size());
	p.items.push_back({ tr::ROOM2_RULE_DURAL, tr::ROOM2_RULE_DURAL_HELP, [r, onoff] { return onoff(r->dural); }, [r](int) { r->dural = !r->dural; } });
	p.items.push_back({ tr::ROOM2_RULE_MAX, tr::ROOM2_RULE_MAX_HELP, [r] { return r->max ? std::to_string(r->max) : std::string(tr::ROOM2_NO_LIMIT); },
		[r](int d) { r->max = room2_next_max(r->max, d); } });
	p.items.push_back({ tr::ROOM2_RULE_PING, tr::ROOM2_RULE_PING_HELP, [r] { return room2_ping_text(r->ping); }, [r](int d) { r->ping = room2_next_ping(r->ping, d); } });
	p.items.push_back({ tr::ROOM2_RULE_STAGE, tr::ROOM2_RULE_STAGE_HELP, [r, onoff] { return onoff(r->stage); }, [r](int) { r->stage = !r->stage; } });
	p.items.push_back({ tr::ROOM2_RULE_CHANGE, tr::ROOM2_RULE_CHANGE_HELP, [r, onoff] { return onoff(r->change); }, [r](int) { r->change = !r->change; } });
	if (vf3net::CUSTOMIZE_ON)   // (Customize off: the rule not offered, as v0.1.23-alpha)
	p.items.push_back({ tr::ROOM2_RULE_CUSTOM, tr::ROOM2_RULE_CUSTOM_HELP, [r, onoff] { return onoff(r->custom); }, [r](int) { r->custom = !r->custom; } });
	for (size_t i = 0; i < r->extra.size(); i++)   // (tests: made-up rules, a list longer than its column)
		p.items.push_back({ "TEST RULE " + std::to_string(i + 1), "A made-up rule (menutest).", [r, i, onoff] { return onoff(r->extra[i]); }, [r, i](int) { r->extra[i] = !r->extra[i]; } });
	const int go = int(p.items.size());
	p.items.push_back({ tr::BUTTON_CREATE, tr::CREATE_ROOM_NOTE, {}, {}, [&o, &s, &menu, problem, changed, r] {
		if (s.room_name.empty()) s.room_name = room_name_of(s);
		// (the form's rules kept as this player's, the next room's to start with: its name and Listed are already)
		s.rule_change = r->change;
		s.rule_side = false; s.rule_dural = r->dural; s.rule_stage = r->stage; s.rule_max = r->max; s.rule_custom = r->custom;
		s.rule_ping = r->ping;
		changed();
		OnlineSettings with = s;
		tr::line err;
		if (!o.room2_create(with, err)) { *problem = err.str(); return; }   // (a Rooms 2 room, its rules these; a lobby without them: as before)
		menu.pop();
		again(o, s, menu, changed);   // (the Online screen: the room's code, step by step)
	} });
	p.start = go;
	p.on_event = [&menu](const SDL_Event &e) { return backs(menu, e); };
	p.by_select = true;   // (the help strip: the selected row's)
	auto top = std::make_shared<int>(0);   // (the rules' first shown row)
	p.screen = [&s, problem, name, listed, first_rule, go, top, items = p.items](int sel, bool pad) {
		auto row = [&](int i, const std::string &value, bool arrows, const char *cls) {
			const menu_item &it = items[size_t(i)];
			return "<div " + menu_row(i, sel, cls) + "><div class=\"cl\">" + E(it.label) + "</div><div class=\"cv\">" +
			       (arrows ? "<span class=\"arrow back\">\xE2\x80\xB9&nbsp;&nbsp;</span>" + E(value) + "<span class=\"arrow\">&nbsp;&nbsp;\xE2\x80\xBA</span>" : value) + "</div></div>";
		};
		const int rules = go - first_rule, shown = std::min(rules, CREATE_RULES_SHOWN);
		const bool on_rule = sel >= first_rule && sel < go;
		std::string h = "<div class=\"scr\"><div class=\"title crtitle\">" + E(tr::CREATE_ROOM_TITLE) + "</div><div class=\"crcol\">";
		h += row(name, "<span class=\"fbox\">" + E(room_name_of(s)) + "</span>", false, listed >= 0 ? "crow" : "crow last");
		if (listed >= 0) h += row(listed, items[size_t(listed)].value(), true, "crow last");   // (the room's last row: a stronger line under it)
		// the rules, straight on under the room's rows: at most CREATE_RULES_SHOWN shown, a list that scrolls in its box past
		// them (the selected one always in it)
		// (the rows shown: from *top, moved just enough for the selected one to be among them; the bars above and below say
		// how many are out of view, keeping their place when none are: the list never moves)
		if (on_rule) *top = std::clamp(*top, sel - first_rule - shown + 1, sel - first_rule);
		*top = std::clamp(*top, 0, rules - shown);
		const int above = *top, below = rules - shown - *top;
		auto bar = [](const char *cls, int n, tr::text t) {
			return "<div class=\"crmore " + std::string(cls) + (n > 0 ? " on" : "") + "\">" +
			       (n > 0 ? "<div class=\"chev\"></div><div class=\"crmt\">" + E(tr::fill(t, { { "n", std::to_string(n) } })) + "</div>" : std::string()) + "</div>";
		};
		// (all the rules in view, as today's 3 or 4: no bars, nor their place; the rule count never changes in a page's life,
		// so nothing moves)
		const bool scrolls = rules > shown;
		h += "<div class=\"crbox\">" + (scrolls ? bar("up", above, tr::CREATE_MORE_ABOVE) : std::string()) + "<div class=\"crlist scrolls\" data-row=\"" + std::to_string(*top) + "\" style=\"height: " +
		     std::to_string(shown * CREATE_ROW_DP) + "dp;\">";
		for (int i = first_rule; i < go; i++) h += row(i, items[size_t(i)].value(), true, "crow");
		h += "</div>" + (scrolls ? bar("down", below, tr::CREATE_MORE_BELOW) : std::string()) + "</div>";
		// the help strip: the selected row's, two lines at most, the same height whatever it holds (nothing moves); CREATE's
		// says the rules can be changed later
		const menu_item &it = items[size_t(std::clamp(sel, 0, go))];
		std::string help = sel == go ? tr::fill(tr::CREATE_RULES_LATER, { { "settings", std::string(tr::BUTTON_ROOM_SETTINGS) } })
		                 : sel == listed ? std::string(s.room_who ? tr::LISTED_ON : tr::LISTED_OFF) + ". " + std::string(tr::CREATE_ROOM_NOTE) : std::string(it.help);
		h += "<div class=\"crstrip\"><div>" + E(help) + "</div></div>";
		if (!problem->empty()) h += "<div class=\"problem crproblem\">" + E(*problem) + "</div>";
		// the keys at the bottom left, CREATE at the right, under the column
		const bool on_value = sel != name && sel != go;
		std::string f = on_value ? foot(pad, { { "\xE2\x80\xB9 \xE2\x80\xBA", "\xE2\x80\xB9 \xE2\x80\xBA", tr::HINT_CHANGE }, { "B", "Esc", tr::HINT_BACK } })
		                         : foot(pad, { { "A", "Enter", sel == name ? tr::HINT_CHANGE_NAME : tr::HINT_CREATE }, { "B", "Esc", tr::HINT_BACK } });
		h += "</div><div class=\"crbar\"><div class=\"foot crfoot\"" + f.substr(f.find('>')) + "<div " + menu_row(go, sel, "btn crgo") + ">" + E(tr::BUTTON_CREATE) + "</div></div>";
		return h + "</div>";
	};
	return p;
}


// ---- a Rooms 2 room's own page (online_room.h): the table, the line in order, this player's place; watch or not,
// leave the line (still watching), leave the room; the creator's settings ----

// The creator's: listed or not, the room's rules, closing the room
menu_page room2_settings_page(Online &o, OnlineSettings &s, game_menu &menu, std::function<void()> changed)
{
	menu_page p{ tr::ROOM2_SETTINGS, "", {} };
	auto put = [&o] {
		const RoomMember *m = o.room2();
		if (!m) return;
		tr::line err;
		o.room2_settings(m->room_name, m->listed, m->ready_ms, err);
	};
	p.items.push_back({ tr::LISTED_IN_ROOMS, tr::ROOM2_LISTED_HELP,
		[&o] { return std::string(o.room2() && o.room2()->listed ? tr::ON : tr::OFF); },
		[&o, put](int) { if (RoomMember *m = const_cast<RoomMember *>(o.room2())) { m->listed = !m->listed; put(); } } });
	// (the room's rules as the lobby has them (as made till its first word; a lobby without them: this player's saved
	// ones); each change the room's with that one changed, to the lobby at once (sent again if it fails; one it refuses, or given up: the lobby's own shown again, online_room.cpp))
	struct ruled { bool side, dural, stage; int max; bool change, custom; int ping; };
	auto now = [&o, &s] {
		const RoomMember *m = o.room2();
		return m && m->has_rules ? ruled{ m->rule_side, m->rule_dural, m->rule_stage, m->rule_max, m->rule_change, m->rule_custom, m->rule_ping }
		                         : ruled{ s.rule_side, s.rule_dural, s.rule_stage, s.rule_max, s.rule_change, s.rule_custom, s.room_ping() };
	};
	auto rules = [&o, &s, now](const std::function<void(ruled &)> &f) {
		ruled r = now();
		f(r);
		OnlineSettings with = s;   // (the room's, never kept as this player's: Create room starts at the defaults)
		with.rule_change = r.change;
		with.rule_side = false; with.rule_dural = r.dural; with.rule_stage = r.stage; with.rule_max = r.max; with.rule_custom = r.custom;
		with.rule_ping = r.ping;
		o.room2_rules(with);
	};
	auto onoff = [](bool v) { return std::string(v ? tr::ON : tr::OFF); };
	p.items.push_back({ tr::ROOM2_RULE_DURAL, tr::ROOM2_RULE_DURAL_HELP, [now, onoff] { return onoff(now().dural); }, [rules](int) { rules([](ruled &r) { r.dural = !r.dural; }); } });
	p.items.push_back({ tr::ROOM2_RULE_MAX, tr::ROOM2_RULE_MAX_HELP, [now] { const int n = now().max; return n ? std::to_string(n) : std::string(tr::ROOM2_NO_LIMIT); },
		[rules](int d) {   // (no limit, 2 to 16, then no limit again)
			rules([d](ruled &r) {
				static const int steps[] = { 0, 2, 3, 4, 5, 6, 8, 10, 12, 16 };
				int i = 0;
				for (int k = 0; k < 10; k++) if (steps[k] == r.max) i = k;
				r.max = steps[(i + (d < 0 ? 9 : 1)) % 10];
			});
		} });
	p.items.push_back({ tr::ROOM2_RULE_PING, tr::ROOM2_RULE_PING_HELP, [now] { return room2_ping_text(now().ping); },
		[rules](int d) { rules([d](ruled &r) { r.ping = room2_next_ping(r.ping, d); }); } });
	p.items.push_back({ tr::ROOM2_RULE_STAGE, tr::ROOM2_RULE_STAGE_HELP, [now, onoff] { return onoff(now().stage); }, [rules](int) { rules([](ruled &r) { r.stage = !r.stage; }); } });
	p.items.push_back({ tr::ROOM2_RULE_CHANGE, tr::ROOM2_RULE_CHANGE_HELP, [now, onoff] { return onoff(now().change); }, [rules](int) { rules([](ruled &r) { r.change = !r.change; }); } });
	if (vf3net::CUSTOMIZE_ON)
	p.items.push_back({ tr::ROOM2_RULE_CUSTOM, tr::ROOM2_RULE_CUSTOM_HELP, [now, onoff] { return onoff(now().custom); }, [rules](int) { rules([](ruled &r) { r.custom = !r.custom; }); } });
	p.items.push_back({ tr::ROOM2_CLOSE_ROOM, tr::ROOM2_CLOSE_HELP, {}, {}, [&o, &s, &menu, changed] {
		o.room2_close();
		while (menu.depth() > 1 && menu.top_name() != tr::P_ONLINE.c_str()) menu.pop();
		again(o, s, menu, changed);
	} });
	p.items.push_back({ tr::BACK, "", {}, {}, [&menu] { menu.pop(); } });
	return p;
}

menu_page room2_page(Online &o, OnlineSettings &s, game_menu &menu, std::function<void()> changed)
{
	menu_page p{ tr::P_ONLINE, "", {} };
	const RoomMember *m = o.room2();
	const bool member = o.room2_member(), in_line = member && m->pos > 0, watcher = member && m->watcher;
	const bool owner = member && !m->owner_key.empty();
	auto redo = [&o, &s, &menu, changed] { while (menu.depth() > 1 && menu.top_name() != tr::P_ONLINE.c_str()) menu.pop(); again(o, s, menu, changed); };
	// the buttons: READY (or JOIN THE LINE for a watcher) first and selected; called (YOUR TURN, GET READY), READY NOW
	// in its place (seated at once) and NOT NOW under it (AWAY); WATCH again if it was stopped (the pause menu's Stop
	// watching); LEAVE LINE in it; the creator's COPY CODE and ROOM SETTINGS; LEAVE ROOM. Each with its own id: the page
	// made again as the room changes keeps the one selected (game_menu::replace), READY NOW's selection READY's after it
	const bool called = member && o.room2_ready_left() >= 0;
	int ready = -1, not_now = -1, join = -1, watch = -1, leave_line = -1, copy = -1, settings = -1;
	auto add = [&p](menu_item it, const char *id) { it.id = id; p.items.push_back(std::move(it)); return int(p.items.size()) - 1; };
	if (called) {
		ready = add({ tr::BUTTON_READY_NOW, "", {}, {}, [&o, redo] { o.room2_ready(); redo(); } }, "r2.ready");
		not_now = add({ tr::BUTTON_NOT_NOW, "", {}, {}, [&o, &menu, redo] { o.room2_set_ready(false); menu.toast(tr::line(tr::ROOM2_AWAY_SAID).str(), 6); redo(); } }, "r2.notnow");
	} else if (member && !watcher)
		ready = add({ m->me_ready ? tr::BUTTON_READY_ON : tr::BUTTON_READY_OFF, "", {}, {}, [&o, redo] { o.room2_toggle_ready(); redo(); } }, "r2.ready");
	if (watcher) join = add({ tr::BUTTON_JOIN_LINE, "", {}, {}, [&o, redo] { o.room2_line(true); redo(); } }, "r2.join");
	if ((in_line || watcher) && !o.watching() && m->has_a && m->has_b) watch = add({ tr::BUTTON_WATCH, "", {}, {}, [&o, &menu] { o.room2_watch(true); menu.close(); } }, "r2.watch");   // (hotfix 5: the page closed at once, the VS screen and its catching up in its place)
	if (in_line) leave_line = add({ tr::BUTTON_LEAVE_LINE, "", {}, {}, [&o, redo] { o.room2_line(false); redo(); } }, "r2.leaveline");
	if (owner && !in_line)
		copy = add({ tr::BUTTON_COPY_CODE, "", {}, {}, [&o, &menu] {
			SDL_SetClipboardText(o.room_code().c_str());
			copied(o, menu);
		} }, "r2.copy");
	if (owner) settings = add({ tr::BUTTON_ROOM_SETTINGS, "", {}, {}, [&o, &s, &menu, changed] { menu.push(room2_settings_page(o, s, menu, changed)); } }, "r2.settings");
	const int leave = add({ tr::BUTTON_LEAVE_ROOM, "", {}, {}, [&o, redo] { o.room2_leave(false); redo(); } }, "r2.leave");
	p.start = room2_start_on_leave ? (watch >= 0 ? watch : leave) : ready >= 0 ? ready : join >= 0 ? join : leave;   // (opened by itself: never READY, 6c)
	p.on_event = [&menu](const SDL_Event &e) { return closes(menu, e); };
	p.own_note = true;   // (a note while it's open: in the line's column, where its help is, not over the page)
	p.by_height = true;  // (the line as long as the window's height holds: made again for a taller or shorter one)
	p.screen = [&o, &menu, called, ready, not_now, join, watch, leave_line, copy, settings, leave](int sel, bool pad) {
		const RoomMember *m = o.room2();
		if (!m) return std::string("<div class=\"scr\"></div>");
		const std::string c = o.room_code(), title = !m->room_name.empty() ? m->room_name : c.empty() ? std::string(tr::ROOM_OPEN) : c;
		// two columns: at the left the room, this player's status, the table and the buttons one under another; at the
		// right the line, as long as it is, from the top of the page to the bottom
		std::string r = "<div class=\"scr\"><div class=\"r2room\"><div class=\"r2cols\"><div class=\"r2left\"><div class=\"r2title" + std::string(title.size() > 12 ? " long" : "") + "\">" + E(title) + "</div><div class=\"r2code\">" +
		                (c.empty() ? std::string("&nbsp;") : E(tr::fill(tr::ROOM2_CODE, { { "code", c } }))) +
		                (m->has_rules && m->rule_ping > 0 ? "  \xC2\xB7  " + E(tr::fill(tr::ROOM_MAX_PING, { { "n", std::to_string(m->rule_ping) } })) : std::string()) + "</div>";
		const bool in = o.room2_member();
		if (!in) r += "<div class=\"r2status\">" + E(tr::ROOM2_ENTERING) + "</div>";
		else {
			// the status chip: what this player is, in a word or two
			const int left = o.room2_ready_left();
			if (left >= 0) r += "<div class=\"r2chip turn\">" + E(std::string(tr::ROOM2_CHIP_YOUR_TURN) + "  \xC2\xB7  " + tr::fill(tr::ROOM2_GET_READY_N, { { "n", std::to_string(left) } })) + "</div>";
			else if (m->pos == 0) r += "<div class=\"r2chip\">" + E(tr::ROOM2_CHIP_TABLE) + "</div>";
			else if (m->watcher) r += "<div class=\"r2chip watch\">" + E(tr::ROOM2_CHIP_WATCHING) + "</div>";
			else if (m->pos > 0) r += "<div class=\"r2chip " + std::string(m->me_ready ? "ready" : "away") + "\">" +
			                         E(tr::fill(m->me_ready ? tr::ROOM2_CHIP_LINE_READY : tr::ROOM2_CHIP_LINE_AWAY, { { "n", std::to_string(m->pos) } })) + "</div>";
			// the table: the two, one over the other (side a first, the session's host), the streak beside its holder's
			// name, short ("3 WINS"; a name too long for both in a language cut short with "...", never under it)
			r += "<div class=\"r2card\"><div class=\"ph\">" + E(tr::ROOM2_TABLE) + "</div>";
			auto seat = [&](const RoomMember::Who &w, bool holds) {
				return "<div class=\"r2seat\">" + flag(w.country, "flag r2f") + "<div class=\"r2sn\">" + E(w.name) + "</div>" +
				       (holds && m->streak > 0 ? "<div class=\"r2st\">" + E(room2_wins_text(m->streak)) + "</div>" : std::string()) + "</div>";
			};
			if (m->has_a) r += seat(m->a, m->holder == "a");
			if (m->has_a && m->has_b) r += "<div class=\"r2vs\">VS</div>";
			if (m->has_b) r += seat(m->b, m->holder == "b");
			if (!m->has_a && !m->has_b) r += "<div class=\"r2seat\"><div class=\"r2sn\">\xE2\x80\x94</div></div>";
			if (!(m->has_a && m->has_b)) {   // (nobody to play: why, where Max ping keeps the next in line from the one there)
				const std::string too_far = o.room2_far_line();
				r += "<div class=\"pq r2wait\">" + E(!too_far.empty() ? too_far : m->pos == 0 ? std::string(tr::ROOM2_FIRST_PLAYS) : std::string(tr::ROOM2_WAITING)) + "</div>";
			}
			r += "</div>";
		}
		r += "<div class=\"r2btns\">";
		if (ready >= 0) r += "<div " + menu_row(ready, sel, "btn") + ">" + E(called ? tr::BUTTON_READY_NOW : m->me_ready ? tr::BUTTON_READY_ON : tr::BUTTON_READY_OFF) + "</div>";
		if (not_now >= 0) r += "<div " + menu_row(not_now, sel, "btn") + ">" + E(tr::BUTTON_NOT_NOW) + "</div>";
		if (join >= 0) r += "<div " + menu_row(join, sel, "btn") + ">" + E(tr::BUTTON_JOIN_LINE) + "</div>";
		if (watch >= 0) r += "<div " + menu_row(watch, sel, "btn") + ">" + E(tr::BUTTON_WATCH) + "</div>";
		if (leave_line >= 0) r += "<div " + menu_row(leave_line, sel, "btn") + ">" + E(tr::BUTTON_LEAVE_LINE) + "</div>";
		if (copy >= 0) r += "<div " + menu_row(copy, sel, "btn") + ">" + E(tr::BUTTON_COPY_CODE_CAPS) + "</div>";
		if (settings >= 0) r += "<div " + menu_row(settings, sel, "btn") + ">" + E(tr::BUTTON_ROOM_SETTINGS) + "</div>";
		r += "<div " + menu_row(leave, sel, "btn") + ">" + E(tr::BUTTON_LEAVE_ROOM) + "</div></div></div>";
		// the line: its length and how many are READY; a row each in order (its place, flag, name, READY or AWAY, the next
		// to play NEXT, this player's YOU and lit), as many as the window's height holds (room2_line_fit); past that, the
		// first ones, "... n more", this player's own
		r += "<div class=\"r2right\">";
		if (in) {
			const int n = int(m->line.size());
			int ready_n = 0, next = -1;
			for (int i = 0; i < n; i++) if (m->line[size_t(i)].ready) { ready_n++; if (next < 0) next = i; }
			if (m->ready_on && m->ready_pos > 0 && m->ready_pos <= n) next = m->ready_pos - 1;   // (the one getting ready now)
			if (!o.room2_far_line().empty()) next = -1;   // (Max ping: the READY one in the line is too far from the one at the table: not NEXT)
			r += "<div class=\"r2lh\"><div>" + E(tr::ROOM2_LINE) + "</div>";
			if (n > 0) r += "<div class=\"r2lc\">" + E(std::to_string(n) + "  \xC2\xB7  " + tr::fill(tr::ROOM2_N_READY, { { "n", std::to_string(ready_n) } })) + "</div>";
			r += "</div><div class=\"r2list\">";
			if (n == 0) r += "<div class=\"r2row r2empty\"><div>" + E(tr::ROOM2_LINE_EMPTY) + "</div></div>";
			for (int i : room2_line_rows(n, m->pos, room2_line_fit(menu.height_dp()))) {
				if (i < 0) { r += "<div class=\"r2row r2more\"><div>" + E(tr::fill(tr::ROOM2_MORE_N, { { "n", std::to_string(-i) } })) + "</div></div>"; continue; }
				if (i >= n) continue;   // (never a row past the line's end, whatever place the state says)
				const RoomMember::Who &w = m->line[size_t(i)];
				const bool me = i + 1 == m->pos;
				r += "<div class=\"r2row" + std::string(me ? " me" : "") + (w.ready ? "" : " away") + "\"><div class=\"r2n\">" + std::to_string(i + 1) + "</div>" +
				     (flags::index_of(w.country) >= 0 ? flag(w.country, "flag r2f") : std::string("<div class=\"r2nf\"></div>")) +
				     "<div class=\"r2nm\">" + E(w.name) + "</div>";
				if (me) r += "<div class=\"r2t you\">" + E(tr::ROOM2_TAG_YOU) + "</div>";
				if (i == next) r += "<div class=\"r2t next\">" + E(tr::ROOM2_TAG_NEXT) + "</div>";
				// (passed over for Max ping, too far from the one who stays at the table: the rule in place of AWAY)
				r += "<div class=\"r2t" + std::string(w.ready ? " ready" : " away") + "\">" +
				     E(w.ready ? std::string(tr::ROOM2_TAG_READY) : w.too_far && m->rule_ping > 0 ? tr::fill(tr::ROOM_MAX_PING, { { "n", std::to_string(m->rule_ping) } }) : std::string(tr::ROOM2_TAG_AWAY)) + "</div></div>";
			}
			r += "</div>";
			if (m->watchers > 0) r += "<div class=\"r2watch\">" + E(tr::fill(tr::N_WATCHING, { { "n", std::to_string(m->watchers) } })) + "</div>";
			// under it: its help (READY and AWAY), or "Copied", or a note while one's up (game_menu::place_note)
			r += "<div class=\"r2foot\">";
			if (copied_now(o)) r += "<div id=\"pagehelp\" class=\"r2help good\">" + E(tr::COPIED) + "</div>";
			else if (!m->far_name.empty() && m->pos > 0)   // (Max ping: too far from the one at the table, passed over while they stay)
				r += "<div id=\"pagehelp\" class=\"r2help\">" + E(tr::fill(tr::ROOM2_FAR_WAIT, { { "name", m->far_name }, { "ms", std::to_string(m->far_ms) }, { "limit", std::to_string(m->far_limit) } })) + "</div>";
			else if (ready >= 0) r += "<div id=\"pagehelp\" class=\"r2help\">" + E(tr::ROOM2_READY_NOTE) + "</div>";
			r += "<div id=\"pagenote\" class=\"r2note\"></div></div>";
		}
		r += "</div></div></div>";
		return r + foot(pad, { { "A", "Enter", tr::HINT_SELECT }, { "B", "Esc", tr::HINT_CLOSE_MENU } }) + "</div>";
	};
	return p;
}

} // namespace

// ---- the room browser (the Online screen): the lobby's rooms, this game's, nearest first; a window of them on screen ----

namespace {

constexpr int B_ROWS = 10;   // (rows on screen: the rest scroll)
// the screen's items: the name, the actions, the filter, then a row a room
enum { B_CHIP, B_QUICK, B_CREATE, B_CODE, B_MORE, B_ALL, B_OPEN, B_PLAYING, B_ROW0 };
struct Browser
{
	int first = 0, offset = 0;     // (the window's first row; the selected row's place in it)
	std::string sel_key;           // (the room selected: kept as the list comes again)
	bool sel_watch = false;        // (its WATCH, beside its JOIN)
	int sel_item = B_QUICK;        // (or the item, not a room)
	std::set<std::string> known;   // (the rooms seen: new ones counted)
	int fresh = 0, version = -1;
	int drawn = -1, players = -2;  // (the list's version the page was made with; the count playing at random it showed: keep_up)
};
Browser &browser() { static Browser b; return b; }
// (a Rooms 2 room by its code and name: its name[0] is whoever's at the table's seat A, and a key changing with the table
// lost the selection (back to Quick match) and counted the room new again)
std::string room_key(const Online::RoomRow &r) { return r.v2 ? "2|" + r.code + "|" + r.room : r.code + "|" + r.watch + "|" + r.name[0]; }

// This game's rooms that this version can join or watch (an older version's not shown), by the filter: the open ones
// first, the nearest first, the newest; then the matches, the most watched first
std::vector<Online::RoomRow> shown_rooms(Online &o, const OnlineSettings &s)
{
	std::vector<Online::RoomRow> v;
	for (const Online::RoomRow &r : o.rooms_list(s))
		if (!r.older && (s.rooms_show == 0 || (s.rooms_show == 1) != r.playing)) v.push_back(r);
	const std::string you = o.rooms_you();
	std::stable_sort(v.begin(), v.end(), [&](const Online::RoomRow &a, const Online::RoomRow &b) {
		if (a.playing != b.playing) return !a.playing;
		if (!a.playing && (a.region == you) != (b.region == you)) return a.region == you;
		if (a.playing && a.watchers != b.watchers) return a.watchers > b.watchers;
		return a.since < b.since;
	});
	return v;
}

// (a room with a match on that can be joined and watched alike: both on its row, 17 Dec, the owner's pick of three drawn. A
// tester watched from the web page, finding only JOIN in the game: WATCH was on the room's own page, behind Tab)
bool joins_and_watches(const Online &o, const Online::RoomRow &r) { return r.playing && o.lobby_watches() && !r.quick && !r.code.empty() && (!r.v2 || !r.watch.empty()); }
std::string room_title(const Online::RoomRow &r) { return r.quick ? tr::QUICK_MATCH_TAG : r.room.empty() ? tr::fill(tr::HOSTS_ROOM, { { "name", r.name[0] } }) : r.room; }
std::string fit(const std::string &s, size_t n) { return s.size() <= n ? s : s.substr(0, n - 1) + "\xE2\x80\xA6"; }   // (a name cut to its column, with ...)

// A on a room: join it if it's open, watch it if a match is on (its line: from the room's own page, or Play next)
void room_act(Online &o, OnlineSettings &s, game_menu &menu, std::function<void()> changed, const Online::RoomRow &r, std::shared_ptr<std::string> problem, bool join)
{
	const std::string code = r.code.empty() ? r.watch : r.code;
	if (code.empty()) {   // (a locked room: listed with no code, its host gives it: typed in Enter code)
		named(s, menu, changed, [&o, &s, &menu, changed] { menu.push(code_page(o, s, menu, changed)); });
		return;
	}
	if (r.playing && !join && !o.lobby_watches()) {   // (watching off at the lobby: its line instead, or nothing to do for a Quick match's)
		if (r.quick || r.code.empty()) { *problem = std::string(tr::WATCH_OFF); return; }
		join = true;
	}
	if (r.v2 && !join && (!r.playing || r.watch.empty())) join = true;   // (a Rooms 2 room with no match to watch: into its line)
	if (r.playing && !join) {
		tr::line err;
		if (!o.watch(s, r.watch.empty() ? code : r.watch, err)) { *problem = err.str(); return; }
		while (menu.depth() > 1 && menu.top_name() != tr::P_ONLINE.c_str()) menu.pop();
		again(o, s, menu, changed);
		return;
	}
	const bool v2 = r.v2;
	named(s, menu, changed, [&o, &s, &menu, code, problem, changed, v2] {
		tr::line err;
		if (!(v2 ? o.room2_enter(s, code, err) : o.join_room(s, code, err))) { *problem = err.str(); return; }
		while (menu.depth() > 1 && menu.top_name() != tr::P_ONLINE.c_str()) menu.pop();
		again(o, s, menu, changed);
	});
}

// A room's own page (Y on it): who plays, how many watch, who's next; watch, play next, back
menu_page room_view(Online &o, OnlineSettings &s, game_menu &menu, std::function<void()> changed, const Online::RoomRow &r)
{
	menu_page p{ tr::P_ROOM, "", {} };
	auto problem = std::make_shared<std::string>();
	int watch = -1;
	if (r.playing && o.lobby_watches() && !r.v2) {   // (watching off at the lobby: no Watch; a Rooms 2 room's: JOIN, its line and its match watched)
		watch = int(p.items.size());
		p.items.push_back({ tr::BUTTON_WATCH, "", {}, {}, [&o, &s, &menu, r, problem, changed] { room_act(o, s, menu, changed, r, problem, false); } });
	}
	const int join = r.quick ? -1 : int(p.items.size());   // (a Quick match's: to watch only)
	if (!r.quick) p.items.push_back({ tr::BUTTON_JOIN, "", {}, {}, [&o, &s, &menu, r, problem, changed] { room_act(o, s, menu, changed, r, problem, true); } });
	const int back = int(p.items.size());
	p.items.push_back({ tr::BACK, "", {}, {}, [&menu] { menu.pop(); } });
	p.start = watch >= 0 ? watch : join >= 0 ? join : back;
	p.on_event = [&menu](const SDL_Event &e) { return backs(menu, e); };
	p.screen = [r, watch, join, back, problem](int sel, bool pad) {
		const std::string c = r.code.empty() ? r.watch : r.code, dashed = c.size() == 6 ? c.substr(0, 3) + "-" + c.substr(3) : std::string("\xE2\x80\x94");   // (a locked room: none)
		std::string out = "<div class=\"scr\"><div class=\"col\"><div class=\"title\">" + E(room_title(r)) + "</div><div class=\"sub small\">" +
		                  (r.quick ? E(tr::fill(tr::ROOM_QUICK_SUB, { { "code", dashed } })) : r.v2 ? E(tr::fill(tr::ROOM2_CODE, { { "code", dashed } })) + (r.ping > 0 ? "  \xC2\xB7  " + E(tr::fill(tr::ROOM_MAX_PING, { { "n", std::to_string(r.ping) } })) : std::string()) : tr::fill(E(tr::ROOM_HOSTED_BY).c_str(), { { "flag", flag(r.country[0], "flag s hb") }, { "name", E(r.name[0]) }, { "code", E(dashed) } })) +
		                  "</div><div class=\"panes\"><div class=\"pane\">";
		if (r.v2) {   // (a Rooms 2 room: who's at its table, the streak, how many in its line)
			out += "<div class=\"ph\">" + E(tr::ROOM2_TABLE) + "</div><div class=\"pvs\">" + flag(r.country[0]) + E(r.name[0].empty() ? std::string("\xE2\x80\x94") : r.name[0]) +
			       (r.name[1].empty() ? std::string() : "<span class=\"psc\">VS</span>" + E(r.name[1]) + flag(r.country[1], "flag r")) + "</div><div class=\"pq\">" +
			       E(r.streak > 0 ? room2_streak_text(r.streak) : r.name[1].empty() ? std::string(tr::ROOM2_WAITING) : tr::fill(tr::N_WATCHING, { { "n", std::to_string(r.watchers) } })) + "</div>";
			out += "</div><div class=\"pane\"><div class=\"ph\">" + E(tr::ROOM2_LINE) + "</div><div class=\"pq\">" +
			       E(r.queue > 0 ? tr::fill(tr::N_WAITING_TO_PLAY, { { "n", std::to_string(r.queue) } }) : std::string(tr::NOBODY_WAITING)) + "</div></div></div>";
			if (!problem->empty()) out += "<div class=\"problem\">" + E(*problem) + "</div>";
			out += "<div class=\"btns\">";
			if (watch >= 0) out += "<div " + menu_row(watch, sel, "btn") + ">" + E(tr::BUTTON_WATCH) + "</div>";
			if (join >= 0) out += "<div " + menu_row(join, sel, "btn") + ">" + E(tr::BUTTON_JOIN) + "</div>";
			out += "<div " + menu_row(back, sel, "btn") + ">" + E(tr::BUTTON_BACK) + "</div></div></div>";
			return out + foot(pad, { { "A", "Enter", tr::HINT_SELECT }, { "B", "Esc", tr::HINT_BACK } }) + "</div>";
		}
		if (r.playing)
			out += "<div class=\"ph\">" + E(tr::ROOM_PLAYING) + "</div><div class=\"pvs\">" + flag(r.country[0]) + E(r.name[0]) + "<span class=\"psc\">" + std::to_string(r.wins[0]) + " \xE2\x80\x93 " + std::to_string(r.wins[1]) +
			       "</span>" + E(r.name[1]) + flag(r.country[1], "flag r") + "</div><div class=\"pq\">" + E(tr::fill(tr::N_WATCHING, { { "n", std::to_string(r.watchers) } })) + "</div>";
		else out += "<div class=\"ph\">" + E(tr::ROOM_OPEN) + "</div><div class=\"pvs\">" + flag(r.country[0]) + E(r.name[0]) + "</div><div class=\"pq\">" + E(tr::WAITING_FOR_PLAYER) + "</div>";
		if (!r.quick)
			out += "</div><div class=\"pane\"><div class=\"ph\">" + E(tr::ROOM_NEXT) + "</div><div class=\"pq\">" +
			       E(!r.playing ? std::string(tr::JOIN_AND_PLAY) : r.queue > 0 ? tr::fill(tr::N_WAITING_TO_PLAY, { { "n", std::to_string(r.queue) } }) : std::string(tr::NOBODY_WAITING)) + "</div>";
		out += "</div></div>";
		if (!problem->empty()) out += "<div class=\"problem\">" + E(*problem) + "</div>";
		out += "<div class=\"btns\">";
		if (watch >= 0) out += "<div " + menu_row(watch, sel, "btn") + ">" + E(tr::BUTTON_WATCH) + "</div>";
		if (join >= 0) out += "<div " + menu_row(join, sel, "btn") + ">" + E(r.playing ? tr::BUTTON_PLAY_NEXT : tr::BUTTON_JOIN) + "</div>";
		out += "<div " + menu_row(back, sel, "btn") + ">" + E(tr::BUTTON_BACK) + "</div></div></div>";
		return out + foot(pad, { { "A", "Enter", tr::HINT_SELECT }, { "B", "Esc", tr::HINT_BACK } }) + "</div>";
	};
	return p;
}

// More: what's seldom wanted (on the same network, by address; the settings)
menu_page more_page(Online &o, OnlineSettings &s, game_menu &menu, std::function<void()> changed)
{
	menu_page p{ tr::P_MORE, "", {} };
	p.items.push_back({ tr::PLAY_BY_ADDRESS, tr::PLAY_BY_ADDRESS_HELP, {}, {}, [&o, &s, &menu, changed] { menu.push(address_page(o, s, menu, changed)); } });
	p.items.push_back({ tr::SETTINGS, tr::SETTINGS_HELP, {}, {}, [&o, &s, &menu, changed] { menu.push(settings_page(o, s, menu, changed)); } });
	p.items.push_back({ tr::BACK, "", {}, {}, [&menu] { menu.pop(); } });
	return p;
}

// Enter code: a room's code, to join it, or watch the match in it
menu_page enter_code_page(Online &o, OnlineSettings &s, game_menu &menu, std::function<void()> changed)
{
	menu_page p = code_page(o, s, menu, changed);
	p.name = tr::P_ENTER_CODE;
	return p;
}

// The browser itself: the Online screen when nothing's on
void browser_page(Online &o, OnlineSettings &s, game_menu &menu, std::function<void()> changed, menu_page &p, std::shared_ptr<std::string> problem)
{
	Browser &b = browser();
	const std::vector<Online::RoomRow> rows = shown_rooms(o, s);
	b.drawn = o.rooms_version();
	if (o.rooms_version() != b.version) {   // (rooms new since the list was last seen: counted, not moving the one selected)
		const bool first_time = b.version < 0 || b.known.empty();
		for (const Online::RoomRow &r : rows)
			if (b.known.insert(room_key(r)).second && !first_time) b.fresh++;
		b.version = o.rooms_version();
	}
	int sel_row = -1;
	for (size_t i = 0; i < rows.size() && !b.sel_key.empty(); i++) if (room_key(rows[i]) == b.sel_key) sel_row = int(i);
	if (sel_row >= 0) b.first = std::clamp(sel_row - b.offset, 0, std::max(0, int(rows.size()) - B_ROWS));
	else if (!b.sel_key.empty()) b.sel_key.clear();
	b.first = std::clamp(b.first, 0, std::max(0, int(rows.size()) - B_ROWS));

	auto change_name = [&s, &menu, changed] { menu.push(name_page(s, menu, changed, {})); };
	p.items.push_back({ tr::P_YOUR_NAME, "", {}, {}, change_name });
	p.items.push_back({ tr::QUICK_MATCH, "", {}, {}, [&o, &s, &menu, problem, changed] {
		named(s, menu, changed, [&o, &s, &menu, problem, changed] {
			tr::line err;
			if (!o.find_random(s, err)) { *problem = err.str(); return; }
			again(o, s, menu, changed);
		});
	} });
	p.items.push_back({ tr::P_CREATE_ROOM, "", {}, {}, [&o, &s, &menu, changed] { named(s, menu, changed, [&o, &s, &menu, changed] { menu.push(create_room_page(o, s, menu, changed)); }); } });
	p.items.push_back({ tr::P_ENTER_CODE, "", {}, {}, [&o, &s, &menu, changed] { named(s, menu, changed, [&o, &s, &menu, changed] { menu.push(enter_code_page(o, s, menu, changed)); }); } });
	p.items.push_back({ tr::P_MORE, "", {}, {}, [&o, &s, &menu, changed] { menu.push(more_page(o, s, menu, changed)); } });
	auto filter = [&o, &s, &menu, changed](int show) {
		return [&o, &s, &menu, changed, show] { s.rooms_show = show; changed(); browser().first = 0; browser().sel_key.clear(); menu.replace(page(o, s, menu, changed), -1); };
	};
	p.items.push_back({ tr::FILTER_ALL, "", {}, {}, filter(0) });
	p.items.push_back({ tr::FILTER_OPEN, "", {}, {}, filter(1) });
	p.items.push_back({ tr::FILTER_PLAYING, "", {}, {}, filter(2) });
	// (each room's items with an id, its key's: a click held while the list came again goes to the room it was on, not to
	// whichever is in its place now (every Quick match row's label the same, a row's JOIN and WATCH the room's title))
	for (const Online::RoomRow &r : rows) {
		p.items.push_back({ room_title(r), "", {}, {}, [&o, &s, &menu, r, problem, changed] { room_act(o, s, menu, changed, r, problem, r.v2 || joins_and_watches(o, r)); } });   // (a Rooms 2 room: entered, its line and its match watched, not watched from outside)
		p.items.back().id = "room " + room_key(r);
	}
	const int n = int(rows.size());
	// (each row's WATCH, an item of its own after all the rows': row i's is n further on; an id only while it's shown, a
	// WATCH gone not kept selected when the page is made again: its row's JOIN then, as browser_page's start)
	for (const Online::RoomRow &r : rows) {
		p.items.push_back({ room_title(r), "", {}, {}, [&o, &s, &menu, r, problem, changed] { room_act(o, s, menu, changed, r, problem, !joins_and_watches(o, r) && r.v2); } });
		if (joins_and_watches(o, r)) p.items.back().id = "watch " + room_key(r);
	}
	p.start = sel_row >= 0 ? B_ROW0 + sel_row + (b.sel_watch && joins_and_watches(o, rows[size_t(sel_row)]) ? n : 0) : std::min(b.sel_item, B_ROW0 - 1);
	auto to_row = [&menu, n](int row) {   // (a room selected, the window following it)
		if (n == 0) return;
		row = std::clamp(row, 0, n - 1);
		Browser &b = browser();
		if (row < b.first) b.first = row;
		if (row >= b.first + B_ROWS) b.first = row - B_ROWS + 1;
		menu.select_row(B_ROW0 + row);
	};
	p.on_event = [&o, &s, &menu, changed, rows, n, to_row, change_name](const SDL_Event &e) {
		const int sel = menu.selected();
		const bool on_watch = sel >= B_ROW0 + n;
		const int row = sel - B_ROW0 - (on_watch ? n : 0);
		const bool key = e.type == SDL_EVENT_KEY_DOWN, padb = e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
		const SDL_Scancode sc = key ? e.key.scancode : SDL_SCANCODE_UNKNOWN;
		const int button = padb ? e.gbutton.button : -1;
		if ((key && sc == SDL_SCANCODE_F5) || button == SDL_GAMEPAD_BUTTON_WEST) { o.rooms_list(s, true); return true; }
		if (button == SDL_GAMEPAD_BUTTON_NORTH || (key && sc == SDL_SCANCODE_TAB)) {   // (Y: the room's own page; elsewhere, the name)
			if (row >= 0 && row < n) menu.push(room_view(o, s, menu, changed, rows[size_t(row)]));
			else change_name();
			return true;
		}
		const bool up = (key && sc == SDL_SCANCODE_UP) || button == SDL_GAMEPAD_BUTTON_DPAD_UP, down = (key && sc == SDL_SCANCODE_DOWN) || button == SDL_GAMEPAD_BUTTON_DPAD_DOWN;
		const bool pgup = (key && sc == SDL_SCANCODE_PAGEUP) || button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, pgdn = (key && sc == SDL_SCANCODE_PAGEDOWN) || button == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER;
		if (e.type == SDL_EVENT_MOUSE_WHEEL && n > 0) {   // (the wheel: the list, three rooms a notch)
			to_row((row >= 0 ? row : browser().first) + (e.wheel.y > 0 ? -3 : 3));
			return true;
		}
		if ((pgup || pgdn) && n > 0) { to_row((row >= 0 ? row : 0) + (pgup ? -B_ROWS : B_ROWS)); return true; }
		// (Left / Right along the buttons and along the filter, one by one: never off to the other line)
		const bool left = (key && sc == SDL_SCANCODE_LEFT) || button == SDL_GAMEPAD_BUTTON_DPAD_LEFT, right = (key && sc == SDL_SCANCODE_RIGHT) || button == SDL_GAMEPAD_BUTTON_DPAD_RIGHT;
		if ((left || right) && sel >= B_QUICK && sel < B_ROW0) {
			const int lo = sel <= B_MORE ? B_QUICK : B_ALL, hi = sel <= B_MORE ? B_MORE : B_PLAYING;
			menu.select_row(std::clamp(sel + (right ? 1 : -1), lo, hi));
			return true;
		}
		if ((left || right) && row >= 0 && row < n) {   // (between a room's WATCH and its JOIN)
			if (joins_and_watches(o, rows[size_t(row)])) menu.select_row(B_ROW0 + row + (left ? n : 0));
			return true;
		}
		if (row >= 0 && row < n && (up || down)) {
			if (up && row == 0) { browser().first = 0; menu.select_row(B_ALL + s.rooms_show); return true; }   // (out of the list: to the filter)
			to_row(row + (up ? -1 : 1));
			return true;
		}
		if (down && sel >= B_ALL && sel < B_ROW0 && n > 0) { to_row(browser().first); return true; }   // (into the list where it's scrolled to)
		if (up && sel >= B_ALL && sel < B_ROW0) { menu.select_row(B_QUICK); return true; }
		return false;
	};
	// (what's selected, kept for the page made again as the list comes: as it's selected too, not only as the page is drawn. A
	// list come between the two put the selection back where it was, a press of Down gone)
	auto keep = [rows, n](int sel) {
		Browser &b = browser();
		const bool on_watch = sel >= B_ROW0 + n;
		const int row = sel - B_ROW0 - (on_watch ? n : 0);
		if (row >= 0 && row < n) {
			b.sel_watch = on_watch;
			if (row < b.first) b.first = row;
			if (row >= b.first + B_ROWS) b.first = row - B_ROWS + 1;
			b.sel_key = room_key(rows[size_t(row)]);
			b.offset = row - b.first;
		} else { b.sel_key.clear(); b.sel_item = sel; }
	};
	p.on_select = keep;
	p.by_select = true;   // (drawn again as the pointer moves between a row's WATCH and its JOIN: the row lit, and which of them)
	p.screen = [&o, &s, rows, n, problem, keep](int sel, bool pad) {
		Browser &b = browser();
		const bool on_watch = sel >= B_ROW0 + n;
		const int row = sel - B_ROW0 - (on_watch ? n : 0);
		keep(sel);
		if (b.first == 0) b.fresh = 0;
		const int players = o.players_online(s);
		std::string r = "<div class=\"scr\"><div class=\"bhead\"><div class=\"btitle\">" + E(tr::ONLINE) + "</div><div class=\"bgame\">" + E(o.identity.game == "vf3tb" ? tr::GAME_VF3TB : tr::GAME_VF3) + "</div>"
		                "<div " + menu_row(B_CHIP, sel, "chip bchip") + ">";
		if (s.name.empty()) r += "<div class=\"me\">" + E(tr::SET_YOUR_NAME) + "</div>";
		else r += "<div class=\"who\">" + E(tr::PLAYING_AS) + "</div>" + flag(o.my_country()) + "<div class=\"me\">" + E(s.name) + "</div>";
		r += "</div></div><div class=\"bacts\">"
		     "<div " + menu_row(B_QUICK, sel, "ab") + ">" + E(tr::QUICK_MATCH) + (players > 0 ? "<span class=\"abs\"><span class=\"live\"></span>" + E(tr::fill(tr::N_ONLINE, { { "n", std::to_string(players) } })) + "</span>" : std::string()) + "</div>"
		     "<div " + menu_row(B_CREATE, sel, "ab") + ">" + E(tr::CREATE_ROOM) + "</div><div " + menu_row(B_CODE, sel, "ab") + ">" + E(tr::ENTER_CODE) + "</div>"
		     "<div class=\"abgap\"></div><div " + menu_row(B_MORE, sel, "ab abmore") + ">" + E(tr::MORE) + "</div></div>";
		auto f = [&](int i, tr::text label, bool on) { return "<div " + menu_row(i, sel, std::string("bf") + (on ? " on" : "")) + ">" + E(label) + "</div>"; };
		r += "<div class=\"bfilt\">" + f(B_ALL, tr::FILTER_ALL, s.rooms_show == 0) + f(B_OPEN, tr::FILTER_OPEN, s.rooms_show == 1) + f(B_PLAYING, tr::FILTER_PLAYING, s.rooms_show == 2);
		r += "<div class=\"bcount\">" + E(n > B_ROWS ? tr::fill(tr::ROWS_RANGE, { { "from", std::to_string(b.first + 1) }, { "to", std::to_string(std::min(n, b.first + B_ROWS)) }, { "n", std::to_string(n) } })
		                                          : n == 1 ? std::string(tr::ONE_ROOM) : n ? tr::fill(tr::N_ROOMS, { { "n", std::to_string(n) } }) : std::string()) +
		     (b.fresh > 0 && b.first > 0 ? "<span class=\"bnewc\">" + E(tr::fill(tr::N_NEW_ABOVE, { { "n", std::to_string(b.fresh) } })) + "</span>" : std::string()) + "</div></div>";
		r += "<div class=\"blist\"><div class=\"bcols\"><div class=\"c1\">" + E(tr::COL_ROOM) + "</div><div class=\"c2\">" + E(tr::COL_HOST) + "</div><div class=\"c3\">" + E(tr::COL_STATUS) +
		     "</div><div class=\"c5\">" + E(tr::COL_WATCHING) + "</div><div class=\"c7\"></div></div>";
		if (!n) {
			const int st = o.rooms_state();
			const int all = int(o.rooms_list(s).size());
			std::string big, small;
			if (st <= 0) big = tr::LOOKING_FOR_ROOMS;
			else if (st == 2) { big = tr::ONLINE_UNREACHABLE; small = tr::ONLINE_UNREACHABLE_MORE; }
			else if (st == 3) { big = tr::ROOMS_OFF; small = tr::ROOMS_OFF_MORE; }
			else if (st == 4) big = tr::NO_LOBBY;
			else if (all > 0 && s.rooms_show != 0) { big = s.rooms_show == 1 ? tr::NO_OPEN_ROOMS : tr::NO_MATCHES_LISTED; small = tr::ALL_SHOWS_EVERY_ROOM; }
			else { big = tr::NO_ROOMS; small = tr::NO_ROOMS_MORE; }
			r += "<div class=\"bicon" + std::string(st == 2 ? " bad" : "") + "\"><div style=\"top: 9dp;\"></div><div style=\"top: 19dp; right: 22dp;\"></div></div>";
			r += "<div class=\"bempty" + std::string(st == 2 ? " bad" : "") + "\">" + E(big) + "</div>" + (small.empty() ? "" : "<div class=\"bempty2\">" + E(small) + "</div>");
		}
		for (int i = b.first; i < n && i < b.first + B_ROWS; i++) {
			const Online::RoomRow &w = rows[size_t(i)];
			const bool here = i == row, both = joins_and_watches(o, w);
			r += "<div class=\"row brow" + std::string(here ? " selected" : "") + "\" id=\"r" + std::to_string(B_ROW0 + i) + "\"><div class=\"c1\">" + (w.quick ? "<span class=\"qm\">" + E(tr::QUICK_MATCH_TAG) + "</span>" : E(fit(room_title(w), 16))) + "</div><div class=\"c2\">" +
			     (w.quick ? std::string("<span class=\"nohost\">\xE2\x80\x94</span>") : flag(w.country[0], "flag s") + E(w.name[0])) + "</div><div class=\"c3\">";
			if (w.playing)   // (both players, each with their flag, and the score between)
				r += "<span class=\"mark\">\xE2\x97\x8F</span><span class=\"pn\">" + flag(w.country[0], "flag s") + E(w.name[0]) + "</span><span class=\"sc\">" + std::to_string(w.wins[0]) + "\xE2\x80\x93" + std::to_string(w.wins[1]) +
				     "</span><span class=\"pn\">" + flag(w.country[1], "flag s") + E(w.name[1]) + "</span>";
			else r += "<span class=\"mark open\">\xE2\x97\x8B</span><span class=\"wt\">" + E(tr::ROW_OPEN) + "</span>" +   // (an open room's Max ping rule beside it: who joins plays the one there)
			          (w.ping > 0 ? "  \xC2\xB7  " + E(tr::fill(tr::ROOM_MAX_PING, { { "n", std::to_string(w.ping) } })) : std::string());
			r += "</div><div class=\"c5\">" + (w.watchers ? std::to_string(w.watchers) : std::string()) + "</div><div class=\"c7\">";
			if (both) r += "<div class=\"row two" + std::string(here && on_watch ? " act" : "") + "\" id=\"r" + std::to_string(B_ROW0 + n + i) + "\">" + E(tr::ROW_WATCH) + "</div>";
			r += "<div class=\"two" + std::string(here && !on_watch ? " act" : "") + "\">" + E(!both && w.playing && o.lobby_watches() && !w.v2 ? tr::ROW_WATCH : tr::ROW_JOIN) + "</div></div></div>";
		}
		r += "</div>";
		if (n > B_ROWS) {   // (where the window is: a bar and its thumb)
			const int top = 194 + 30, h = 720 - 92 - top, th = std::max(24, h * B_ROWS / n), y = top + (h - th) * b.first / std::max(1, n - B_ROWS);
			r += "<div class=\"bsb\" style=\"top: " + std::to_string(top) + "dp; height: " + std::to_string(h) + "dp;\"></div><div class=\"bsbt\" style=\"top: " + std::to_string(y) + "dp; height: " + std::to_string(th) + "dp;\"></div>";
		}
		if (o.lobby_watches()) r += "<div class=\"bnote\">" + E(tr::BROWSER_NOTE) + "</div>";   // (not said where watching's off)
		if (!problem->empty()) r += "<div class=\"bproblem\">" + E(*problem) + "</div>";
		const bool on_row = row >= 0 && row < n;
		const bool both = on_row && joins_and_watches(o, rows[size_t(row)]);
		const tr::text act = !on_row ? tr::HINT_SELECT : both ? (on_watch ? tr::HINT_WATCH : tr::HINT_JOIN) : rows[size_t(row)].playing && o.lobby_watches() && !rows[size_t(row)].v2 ? tr::HINT_WATCH : tr::HINT_JOIN;
		if (both) {   // (the other one, and the way to it)
			const tr::text other = on_watch ? tr::HINT_JOIN : tr::HINT_WATCH;
			const char *const way = on_watch ? "\xE2\x86\x92" : "\xE2\x86\x90";
			if (pad) return r + foot(true, { { "A", "", act }, { way, "", other }, { "Y", "", tr::HINT_ROOM }, { "LB/RB", "", tr::HINT_PAGE }, { "B", "", tr::HINT_BACK } }) + "</div>";
			return r + foot(false, { { "", "Enter", act }, { "", way, other }, { "", "Tab", tr::HINT_ROOM }, { "", "PgUp/PgDn", tr::HINT_PAGE }, { "", "Esc", tr::HINT_BACK } }) + "</div>";
		}
		if (pad) return r + foot(true, { { "A", "", act }, { "Y", "", on_row ? tr::HINT_ROOM : tr::HINT_NAME }, { "LB/RB", "", tr::HINT_PAGE }, { "B", "", tr::HINT_BACK } }) + "</div>";
		return r + foot(false, { { "", "Enter", act }, { "", "Tab", on_row ? tr::HINT_ROOM : tr::HINT_NAME }, { "", "PgUp/PgDn", tr::HINT_PAGE }, { "", "Esc", tr::HINT_BACK } }) + "</div>";
	};
}

} // namespace

// (online.h: the browser is the Online screen itself; this is it, for the host program's "made again" as the list comes)
menu_page rooms_page(Online &o, OnlineSettings &s, game_menu &menu, std::function<void()> changed) { return page(o, s, menu, changed); }

bool keep_up(Online &o, OnlineSettings &s, game_menu &menu, const std::function<menu_page()> &make)
{
	// (the Online page is the browser only with nothing on, no try that failed and no match just over: page's own order)
	if (o.phase() != Online::Phase::off || !o.join_failure().empty() || o.last_match().any) return false;
	// (in a Rooms 2 room the Online page is the room's, made again by its own version (main.cpp's room2_version): the
	// browser's drawn never caught up with it, and the page was made again every pass; nor the rooms list asked for)
	if (o.in_room2()) return false;
	o.rooms_list(s);
	Browser &b = browser();
	if (o.rooms_version() != b.drawn) { menu.replace(make(), -1); return true; }   // (the room selected kept: browser_page)
	if (const int n = o.players_online(s); n != b.players) { b.players = n; menu.refresh(); }
	return false;
}

tr::line link_refused(const Online &o)
{
	// (a match played; or a room hosted, or one being joined or searched for, its match maybe starting: waiting covers it)
	if ((o.playing() && !o.watching()) || o.waiting()) return tr::LINK_FINISH_FIRST;
	return {};
}

bool follow_link(Online &o, OnlineSettings &s, game_menu &menu, std::function<void()> changed, const std::string &action, const std::string &code,
                 const std::function<void()> &show, tr::line &error)
{
	if (action == "watch") {   // (no name needed: a watcher's never shown)
		const bool ok = o.watch(s, code, error);
		show();
		return ok;
	}
	if (s.name.empty()) {   // (a first-time player's: their name first, as every join asks it, then on into the room)
		show();
		named(s, menu, changed, [&o, &s, &menu, changed, code] {
			tr::line err;
			if (!o.room2_enter(s, code, err)) o.tell_failure(err);
			while (menu.depth() > 1 && menu.top_name() != tr::P_ONLINE.c_str()) menu.pop();
			again(o, s, menu, changed);
		});
		return true;
	}
	const bool ok = o.room2_enter(s, code, error);
	show();
	return ok;
}

namespace {

} // namespace

std::string clean_address(const std::string &s)
{
	std::string out;
	for (char ch : s) {
		ch = char(tolower(uint8_t(ch)));
		if (ADDRESS_LETTERS.find(ch) != std::string::npos && out.size() < 64) out += ch;
	}
	return out;
}

std::string clean_room(const std::string &s) { return room_clean(s); }

std::string clean_name(const std::string &s)
{
	std::string out;
	for (char ch : s) {
		ch = char(toupper(uint8_t(ch)));
		if (NAME_LETTERS.find(ch) != std::string::npos && out.size() < size_t(vfnet::MAX_NAME)) out += ch;
	}
	while (!out.empty() && out.back() == ' ') out.pop_back();
	while (!out.empty() && out.front() == ' ') out.erase(out.begin());
	return out;
}

std::string clean_code(const std::string &s)
{
	std::string out;
	for (char ch : s) {
		ch = char(toupper(uint8_t(ch)));
		if (CODE_LETTERS.find(ch) != std::string::npos && out.size() < 6) out += ch;
	}
	return out;
}

// The Online screen, as things are: hosting, joining, what came of a try that didn't get going, the match just
// over, or the two choices
menu_page page(Online &o, OnlineSettings &s, game_menu &menu, std::function<void()> changed)
{
	if (o.in_room2()) return room2_page(o, s, menu, changed);   // (a Rooms 2 room's member: its own page, whatever's on)
	menu_page p{ tr::P_ONLINE, "", {} };
	const bool hosting = o.phase() == Online::Phase::hosting, joining = o.phase() == Online::Phase::joining;

	if (o.watching()) {
		// ---- watching a match: found, its start, catching up with the players (then the menu closes on its picture) ----
		const int stop = int(p.items.size());
		p.items.push_back({ tr::BUTTON_STOP, "", {}, {}, [&o, &s, &menu, changed] { o.stop(); again(o, s, menu, changed); } });
		p.start = stop;
		p.on_event = [&menu](const SDL_Event &e) { return closes(menu, e); };
		p.screen = [&o, stop](int sel, bool pad) {
			const int at = o.watch_step();
			const std::string a = o.player_name(0), b = o.player_name(1);
			std::string r = "<div class=\"scr\"><div class=\"col\"><div class=\"title\">" + E(tr::fill(tr::WATCHING_CODE, { { "code", o.watch_code() } })) + "</div><div class=\"sub\">" +
			                (a.empty() ? std::string("&nbsp;") : tr::fill(E(tr::P1_VS_P2), { { "p1", flag(o.player_country(0)) + E(a) }, { "p2", E(b) + flag(o.player_country(1), "flag r") } })) + "</div>";
			const std::vector<std::pair<std::string, Mark>> v = { { tr::STEP_FIND, at > 0 ? done : now }, { tr::STEP_START, at > 1 ? done : at == 1 ? now : todo },
				{ tr::STEP_CATCH_UP, at > 2 ? done : at == 2 ? now : todo }, { tr::STEP_WATCH, at > 2 ? now : todo } };
			r += "<div class=\"stepsat\">" + steps(v) + "</div><div class=\"status\">" + E(o.watch_status()) + "</div>";
			r += "<div class=\"btns\"><div " + menu_row(stop, sel, "btn") + ">" + E(tr::BUTTON_STOP) + "</div></div></div>";
			return r + foot(pad, { { "A", "Enter", tr::HINT_SELECT }, { "B", "Esc", tr::HINT_CLOSE_MENU } }) + "</div>";
		};
		return p;
	}

	if ((hosting || joining) && o.random_match()) {
		// ---- a random opponent: searching, found, connecting ----
		const int stop = int(p.items.size());
		p.items.push_back({ tr::BUTTON_STOP, "", {}, {}, [&o, &s, &menu, changed] { o.stop(); again(o, s, menu, changed); } });
		p.start = stop;
		p.on_event = [&menu](const SDL_Event &e) { return closes(menu, e); };
		p.screen = [&o, stop](int sel, bool pad) {
			const Online::Step st = o.step_now();
			const bool started = o.starting(), found = st != Online::Step::getting_ready && st != Online::Step::searching;
			const std::string who = o.peer();
			std::string r = "<div class=\"scr\"><div class=\"col\">";
			if (!found)
				r += "<div class=\"title\">" + E(tr::FINDING_OPPONENT) + "</div><div class=\"sub\">&nbsp;</div>";
			else
				r += "<div class=\"title\">" + E(tr::OPPONENT_FOUND) + "</div><div class=\"sub\">" + flag_and(o.peer_country(), who.empty() ? std::string(tr::YOUR_OPPONENT) : who) + "</div>";
			const std::vector<std::pair<std::string, Mark>> v = { { tr::STEP_SEARCH, found ? done : now }, { tr::STEP_FOUND, found ? done : todo },
				{ tr::STEP_CONNECT, started ? done : found ? now : todo }, { tr::STEP_FIGHT, started ? now : todo } };
			r += "<div class=\"stepsat\">" + steps(v) + "</div><div class=\"status\">" + E(o.status()) + "</div>";
			r += "<div class=\"btns\"><div " + menu_row(stop, sel, "btn") + ">" + E(tr::BUTTON_STOP) + "</div></div>";
			r += (o.lobby_watches() ? "<div class=\"note quiet\">" + E(tr::QUICK_WATCHABLE) + "</div>" : std::string()) + "</div>";   // (the one line about watching: no prompt; none where watching's off)
			return r + foot(pad, { { "A", "Enter", tr::HINT_SELECT }, { "B", "Esc", tr::HINT_SOLO_WAIT } }) + "</div>";
		};
		return p;
	}

	if ((hosting || joining) && o.by_code()) {
		// ---- a room: its code, and how far it's got ----
		int copy = -1;
		if (hosting) {
			copy = int(p.items.size());
			p.items.push_back({ tr::BUTTON_COPY_CODE, "", {}, {}, [&o, &menu] {
				if (o.room_code().empty()) return;
				SDL_SetClipboardText(o.room_code().c_str());
				copied(o, menu);
			} });
		}
		const int stop = int(p.items.size());
		p.items.push_back({ tr::BUTTON_STOP, "", {}, {}, [&o, &s, &menu, changed] { o.stop(); again(o, s, menu, changed); } });
		p.start = copy >= 0 ? copy : stop;
		p.on_event = [&menu](const SDL_Event &e) { return closes(menu, e); };
		p.screen = [&o, hosting, copy, stop](int sel, bool pad) {
			const Online::Step st = o.step_now();
			const bool started = o.starting();
			std::string r = "<div class=\"scr\"><div class=\"col\">";
			std::vector<std::pair<std::string, Mark>> v;
			if (hosting) {
				r += "<div class=\"title\">" + E(tr::YOUR_ROOM_CODE) + "</div>";
				if (!o.listed_as_name().empty()) r += "<div class=\"sub\">" + E(tr::fill(tr::LISTED_AS, { { "room", o.listed_as_name() } })) + "</div>";
				const std::string c = o.room_code();
				r += "<div style=\"margin-top: 28dp\">" + boxes(c.empty() ? "" : c.substr(0, 3) + c.substr(4), 6, "big", false, true, "") + "</div>";
				const bool open = st == Online::Step::waiting || st == Online::Step::connecting;
				v = { { tr::STEP_ROOM_OPEN, open ? done : now }, { tr::STEP_OPPONENT, st == Online::Step::connecting ? done : open ? now : todo },
				      { tr::STEP_CONNECT, started ? done : st == Online::Step::connecting ? now : todo }, { tr::STEP_FIGHT, started ? now : todo } };
			} else {
				const std::string who = o.peer();
				r += "<div class=\"title\">" + E(tr::fill(tr::JOINING_X, { { "what", o.room_code() } })) + "</div><div class=\"sub\">" +
				     (who.empty() ? std::string("&nbsp;") : flag(o.peer_country()) + E(tr::fill(tr::NAMES_ROOM, { { "name", who } }))) + "</div>";
				const bool found = st == Online::Step::connecting;
				v = { { tr::STEP_CODE, done }, { tr::STEP_ROOM_FOUND, found ? done : now }, { tr::STEP_CONNECT, started ? done : found ? now : todo }, { tr::STEP_FIGHT, started ? now : todo } };
			}
			r += "<div class=\"stepsat\">" + steps(v) + "</div>";
			// the state under the steps, as on every screen with them (a host's: the code copied, or a player who couldn't join)
			if (hosting && copied_now(o)) r += "<div class=\"status good\">" + E(tr::COPIED) + "</div>";
			else if (hosting && !o.host_note().empty()) r += "<div class=\"status bad\">" + E(o.host_note()) + "</div>";
			else {
				std::string why = !hosting && st == Online::Step::connecting && !started ? std::string(tr::DIRECT_THEN_RELAY) : "";
				r += "<div class=\"status\">" + E(o.status()) + (why.empty() ? "" : "<span class=\"why\">" + E(why) + "</span>") + "</div>";
			}
			r += "<div class=\"btns\">";
			if (copy >= 0) r += "<div " + menu_row(copy, sel, "btn") + ">" + E(tr::BUTTON_COPY_CODE_CAPS) + "</div>";
			r += "<div " + menu_row(stop, sel, "btn") + ">" + E(tr::BUTTON_STOP) + "</div></div>";
			r += "</div>";
			return r + foot(pad, { { "A", "Enter", tr::HINT_SELECT }, { "B", "Esc", hosting ? tr::HINT_SOLO_WAIT : tr::HINT_BACK_TO_GAME } }) + "</div>";
		};
		return p;
	}

	if (hosting || joining) {
		// ---- by address: where to join, or where it's joining ----
		const int stop = int(p.items.size());
		p.items.push_back({ tr::BUTTON_STOP, "", {}, {}, [&o, &s, &menu, changed] { o.stop(); again(o, s, menu, changed); } });
		p.start = stop;
		p.on_event = [&menu](const SDL_Event &e) { return closes(menu, e); };
		p.screen = [&o, &s, hosting, stop](int sel, bool pad) {
			const bool started = o.starting(), talking = !o.peer().empty();
			std::string r = "<div class=\"scr\"><div class=\"col\">";
			std::vector<std::pair<std::string, Mark>> v;
			if (hosting) {
				const std::string port = o.local_port() != 7700 ? ":" + std::to_string(o.local_port()) : "";
				const auto &all = o.local_addresses();
				if (all.size() <= 1) {
					const std::string here = o.local_address().empty() ? std::string(tr::NO_NETWORK) : o.local_address() + port;
					r += "<div class=\"title\">" + E(tr::WAITING_FOR_A_PLAYER) + "</div><div class=\"sub\">" + E(tr::ADDR_HOST_SUB) + "</div>"
					     "<div class=\"address\">" + E(here) + "</div>";
				} else {
					// (on several networks, a Wi-Fi Direct hotspot's and the internet's: each one's address and its
					// adapter, the player types the one on the network they share; issue #46)
					r += "<div class=\"title\">" + E(tr::WAITING_FOR_A_PLAYER) + "</div><div class=\"sub\">" + E(tr::ADDR_HOST_SUB_MANY) + "</div>"
					     "<div class=\"addresses" + std::string(all.size() > 3 ? " many" : "") + "\">";
					// (6 at most, in two rows from 4: the real adapters' first, the virtual machines' last, lan_list.h)
					for (size_t i = 0; i < all.size() && i < 6; i++)
						r += "<div class=\"addr\"><span class=\"ip\">" + E(all[i].ip + port) + "</span><span class=\"nic\">" + E(all[i].adapter.empty() ? std::string(" ") : all[i].adapter) + "</span></div>";
					r += "</div>";
				}
				v = { { tr::STEP_OPPONENT, talking ? done : now }, { tr::STEP_CONNECT, started ? done : talking ? now : todo }, { tr::STEP_FIGHT, started ? now : todo } };
			} else {
				r += "<div class=\"title\">" + E(tr::fill(tr::JOINING_X, { { "what", s.address } })) + "</div><div class=\"sub\">" + E(tr::BY_ADDRESS) + "</div>";
				v = { { tr::STEP_CONNECT, started ? done : now }, { tr::STEP_FIGHT, started ? now : todo } };
			}
			r += "<div class=\"stepsat\">" + steps(v) + "</div><div class=\"status\">" + E(o.status()) + "</div>";
			r += "<div class=\"btns\"><div " + menu_row(stop, sel, "btn") + ">" + E(tr::BUTTON_STOP) + "</div></div></div>";
			return r + foot(pad, { { "A", "Enter", tr::HINT_SELECT }, { "B", "Esc", hosting ? tr::HINT_SOLO_WAIT : tr::HINT_BACK_TO_GAME } }) + "</div>";
		};
		return p;
	}

	auto problem = std::make_shared<std::string>();

	if (!o.join_failure().empty()) {
		// ---- a try that didn't get going: where it stopped, why, and again ----
		const int again_i = int(p.items.size());
		p.items.push_back({ tr::BUTTON_TRY_AGAIN, "", {}, {}, [&o, &s, &menu, problem, changed] {
			tr::line err;
			if (!o.try_again(s, err)) { *problem = err.str(); return; }
			again(o, s, menu, changed);
		} });
		const int back = int(p.items.size());
		p.items.push_back({ tr::BACK, "", {}, {}, [&o, &s, &menu, changed] { o.forget_failure(); again(o, s, menu, changed); } });
		p.start = again_i;
		p.on_event = [&o, &s, &menu, changed](const SDL_Event &e) {
			if ((e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_EAST) ||
			    (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && (e.key.scancode == SDL_SCANCODE_ESCAPE || e.key.scancode == SDL_SCANCODE_BACKSPACE))) {
				o.forget_failure();
				again(o, s, menu, changed);
				return true;
			}
			return false;
		};
		p.screen = [&o, &s, again_i, back, problem](int sel, bool pad) {
			const Online::Try t = o.last_try();
			const Online::Step f = o.failed_at();
			std::string sub, r = "<div class=\"scr\"><div class=\"col\"><div class=\"title red\">" + E(tr::COULDNT_CONNECT) + "</div>";
			std::vector<std::pair<std::string, Mark>> v;
			if (t == Online::Try::watch) {
				sub = tr::WATCHING_A_MATCH;
				v = { { tr::STEP_FIND, bad }, { tr::STEP_START, todo }, { tr::STEP_CATCH_UP, todo }, { tr::STEP_WATCH, todo } };
			} else if (t == Online::Try::random) {
				sub = tr::FINDING_RANDOM;
				const bool found = f == Online::Step::connecting || f == Online::Step::waiting;
				v = { { tr::STEP_SEARCH, found ? done : bad }, { tr::STEP_FOUND, found ? done : todo }, { tr::STEP_CONNECT, f == Online::Step::connecting ? bad : todo }, { tr::STEP_FIGHT, todo } };
			} else if (t == Online::Try::join_room || t == Online::Try::room2_enter) {
				const std::string who = o.peer(), tc = o.room2_tried_code();
				const std::string c = t == Online::Try::room2_enter && tc.size() == 6 ? tc.substr(0, 3) + "-" + tc.substr(3) : o.room_code();   // (a Rooms 2 room's: the code it was tried with)
				sub = who.empty() ? tr::fill(tr::TO_ROOM, { { "code", c } }) : tr::fill(tr::TO_NAMES_ROOM, { { "name", who }, { "code", c } });
				const bool found = f == Online::Step::connecting;
				v = { { tr::STEP_CODE, done }, { tr::STEP_ROOM_FOUND, found ? done : bad }, { tr::STEP_CONNECT, found ? bad : todo }, { tr::STEP_FIGHT, todo } };
			} else if (t == Online::Try::host_room || t == Online::Try::room2_create) {
				sub = tr::COULDNT_OPEN_ROOM;
				const bool open = f == Online::Step::waiting || f == Online::Step::connecting;
				v = { { tr::STEP_ROOM_OPEN, open ? done : bad }, { tr::STEP_OPPONENT, f == Online::Step::connecting ? done : open ? bad : todo },
				      { tr::STEP_CONNECT, f == Online::Step::connecting ? bad : todo }, { tr::STEP_FIGHT, todo } };
			} else {
				sub = t == Online::Try::join ? tr::fill(tr::TO_ADDRESS, { { "address", s.address } }) : std::string(tr::HOSTING_BY_ADDRESS);
				v = { { tr::STEP_CONNECT, bad }, { tr::STEP_FIGHT, todo } };
			}
			r += "<div class=\"sub\">" + E(sub) + "</div><div class=\"stepsat\">" + steps(v) + "</div>"
			     "<div class=\"status plain\">" + E(o.join_failure()) + "</div>";
			if (!problem->empty()) r += "<div class=\"problem\">" + E(*problem) + "</div>";
			r += "<div class=\"btns\"><div " + menu_row(again_i, sel, "btn") + ">" + E(tr::BUTTON_TRY_AGAIN_CAPS) + "</div><div " + menu_row(back, sel, "btn") + ">" + E(tr::BUTTON_BACK) + "</div></div></div>";
			return r + foot(pad, { { "A", "Enter", tr::HINT_SELECT }, { "B", "Esc", tr::HINT_BACK } }) + "</div>";
		};
		return p;
	}

	if (const Online::LastMatch &m = o.last_match(); m.any && m.watched) {
		// ---- a match watched, over: who, the score, and watching that code again ----
		int again_i = -1;
		if (!m.watch.empty()) {
			again_i = int(p.items.size());
			p.items.push_back({ tr::BUTTON_WATCH_AGAIN, "", {}, {}, [&o, &s, &menu, problem, changed] {
				tr::line err;
				if (!o.watch(s, o.last_match().watch, err)) { *problem = err.str(); return; }
				again(o, s, menu, changed);
			} });
		}
		const int back = int(p.items.size());
		p.items.push_back({ tr::BACK, "", {}, {}, [&o, &s, &menu, changed] { o.set_last_match({}); again(o, s, menu, changed); } });
		p.start = back;
		p.on_event = [&menu](const SDL_Event &e) { return closes(menu, e); };
		p.screen = [&o, again_i, back, problem](int sel, bool pad) {
			const Online::LastMatch &m = o.last_match();
			std::string r = "<div class=\"scr\"><div class=\"col\"><div class=\"title\">" + E(tr::MATCH_OVER) + "</div>";
			const std::string mid = m.wins[0] + m.wins[1] > 0 ? "<div class=\"score\">" + std::to_string(m.wins[0]) + " \xE2\x80\x93 " + std::to_string(m.wins[1]) + "</div>"
			                                                 : std::string("<div class=\"vs\">VS</div>");
			r += "<div class=\"mini\"><div class=\"n\">" + flag(m.country[0]) + E(m.name[0]) + "</div>" + mid + "<div class=\"n\">" + E(m.name[1]) + flag(m.country[1]) + "</div></div>";
			r += "<div class=\"sub\">" + E(tr::fill(tr::WATCH_OVER_WHY, { { "why", m.why.str() }, { "watched", tr::fill(tr::WATCHED_FOR, { { "time", clock(m.seconds) } }) } })) + "</div>";
			if (!problem->empty()) r += "<div class=\"problem\">" + E(*problem) + "</div>";
			r += "<div class=\"btns\">" + (again_i >= 0 ? "<div " + menu_row(again_i, sel, "btn") + ">" + E(tr::BUTTON_WATCH_AGAIN) + "</div>" : std::string()) + "<div " + menu_row(back, sel, "btn") + ">" + E(tr::BUTTON_BACK) + "</div></div>";
			r += "<div class=\"note\">" + E(tr::WATCH_AGAIN_NOTE) + "</div></div>";
			return r + foot(pad, { { "A", "Enter", tr::HINT_SELECT }, { "B", "Esc", tr::HINT_PLAY_SOLO } }) + "</div>";
		};
		return p;
	}

	if (const Online::LastMatch &m = o.last_match(); m.any) {
		// ---- the match just over: who, how long, how it was connected, and the same again ----
		const int again_i = int(p.items.size());
		p.items.push_back({ tr::BUTTON_PLAY_AGAIN, "", {}, {}, [&o, &s, &menu, problem, changed] {
			tr::line err;
			if (!o.play_again(s, err)) { *problem = err.str(); return; }
			again(o, s, menu, changed);
		} });
		int another = -1;
		if (o.last_match().random) {
			another = int(p.items.size());
			p.items.push_back({ tr::BUTTON_NEW_OPPONENT, "", {}, {}, [&o, &s, &menu, problem, changed] {
				tr::line err;
				if (!o.find_random(s, err)) { *problem = err.str(); return; }
				again(o, s, menu, changed);
			} });
		}
		const int back = int(p.items.size());
		p.items.push_back({ tr::BACK, "", {}, {}, [&o, &s, &menu, changed] { o.set_last_match({}); again(o, s, menu, changed); } });
		p.start = again_i;
		p.on_event = [&menu](const SDL_Event &e) { return closes(menu, e); };
		p.screen = [&o, &s, again_i, another, back, problem](int sel, bool pad) {
			const Online::LastMatch &m = o.last_match();
			const std::string who = m.opponent;   // (none: the notes' own words for "your opponent")
			std::string r = "<div class=\"scr\"><div class=\"col\"><div class=\"title" + std::string(m.lost ? " red\">" + E(tr::CONNECTION_LOST) : "\">" + E(tr::MATCH_OVER)) + "</div>";
			// (each name with its flag, out from the middle: player 1's on its left, player 2's on its right)
			const std::string p1 = m.was_host ? E(s.name) : E(m.opponent.empty() ? "?" : m.opponent), p2 = m.was_host ? E(m.opponent.empty() ? "?" : m.opponent) : E(s.name);
			const std::string me = m.was_host ? flag(m.country[0]) + p1 : p2 + flag(m.country[1]), them = m.was_host ? p2 + flag(m.country[1]) : flag(m.country[0]) + p1;
			// (between the names: the matches won, read from the game, player 1's first; VS if none was finished)
			const std::string mid = m.wins[0] + m.wins[1] > 0 ? "<div class=\"score\">" + std::to_string(m.wins[0]) + " \xE2\x80\x93 " + std::to_string(m.wins[1]) + "</div>"
			                                                 : std::string("<div class=\"vs\">VS</div>");
			r += "<div class=\"mini\"><div class=\"n" + std::string(m.was_host ? " me" : "") + "\">" + (m.was_host ? me : them) + "</div>" + mid +
			     "<div class=\"n" + std::string(m.was_host ? "" : " me") + "\">" + (m.was_host ? them : me) + "</div></div>";
			r += "<div class=\"sub\">" + E(m.why.str()) + "</div>";
			r += "<div class=\"stats\"><div class=\"stat\"><div class=\"v\">" + clock(m.seconds) + "</div><div class=\"l\">" + E(tr::STAT_PLAYED) + "</div></div>"
			     "<div class=\"stat\"><div class=\"v\">" + E(tr::fill(tr::N_MS, { { "n", std::to_string(m.ping) } })) + "</div><div class=\"l\">" + E(m.lost ? tr::STAT_LAST_PING : tr::STAT_PING) + "</div></div>"
			     "<div class=\"stat\"><div class=\"v " + (m.relay ? "relay\">" + E(tr::CELL_RELAY) : "good\">" + E(tr::CELL_DIRECT)) + "</div><div class=\"l\">" + E(tr::STAT_CONNECTION) + "</div></div></div>";
			if (!problem->empty()) r += "<div class=\"problem\">" + E(*problem) + "</div>";
			r += "<div class=\"btns\"><div " + menu_row(again_i, sel, "btn") + ">" + E(tr::BUTTON_PLAY_AGAIN_CAPS) + "</div>" +
			     (another >= 0 ? "<div " + menu_row(another, sel, "btn") + ">" + E(tr::BUTTON_NEW_OPPONENT_CAPS) + "</div>" : std::string()) + "<div " + menu_row(back, sel, "btn") + ">" + E(tr::BUTTON_BACK) + "</div></div>";
			// (whose: the opponent's name, or the strings' own words when it isn't known)
			const std::string code = m.code.size() == 6 ? m.code.substr(0, 3) + "-" + m.code.substr(3) : "";
			std::string note;
			if (m.by_code && m.was_host) note = who.empty() ? std::string(tr::AGAIN_KEEPS_CODE_ANON) : tr::fill(tr::AGAIN_KEEPS_CODE, { { "name", who } });
			else if (m.by_code) note = who.empty() ? tr::fill(tr::AGAIN_JOINS_ROOM_ANON, { { "code", code } }) : tr::fill(tr::AGAIN_JOINS_ROOM, { { "code", code }, { "name", who } });
			else if (m.was_host) note = who.empty() ? std::string(tr::AGAIN_WAITS_ANON) : tr::fill(tr::AGAIN_WAITS, { { "name", who } });
			else note = who.empty() ? tr::fill(tr::AGAIN_JOINS_ADDRESS_ANON, { { "address", s.address } }) : tr::fill(tr::AGAIN_JOINS_ADDRESS, { { "address", s.address }, { "name", who } });
			if (m.lost) note = tr::fill(tr::USUALLY_WIFI, { { "then", note } });
			r += "<div class=\"note\">" + E(note) + "</div></div>";
			return r + foot(pad, { { "A", "Enter", tr::HINT_SELECT }, { "B", "Esc", tr::HINT_PLAY_SOLO } }) + "</div>";
		};
		return p;
	}

	// ---- the room browser: the rooms, Quick match, Create room, by code or address ----
	browser_page(o, s, menu, changed, p, problem);
	return p;
}

void match_rows(Online &o, OnlineSettings &s, game_menu &menu, std::function<void()> changed, std::vector<menu_item> &rows)
{
	if (o.in_room2()) {   // (a Rooms 2 room's member: its page, a step away; watching in its line stopped there, or not)
		rows.push_back({ tr::P_ROOM, "", {}, {}, [&o, &s, &menu, changed] { menu.push(room2_page(o, s, menu, changed)); } });
		if (o.watching()) {
			// (the match stopped and the room's page on, where WATCH puts it back: the game behind it still, never running
			// on alone; before, the menu closed over the board left as it was, which looked like nothing had happened)
			rows.push_back({ tr::STOP_WATCHING, "", {}, {}, [&o, &s, &menu, changed] { o.room2_watch(false); menu.push(room2_page(o, s, menu, changed)); } });
			return;
		}
		if (o.phase() != Online::Phase::playing) return;   // (in its line, or at its table with no match on: its page only, no match's rows)
	}
	if (o.watching()) {   // (a match watched: stop, or play the winner next: a room's match, not a Quick match's, which has no room)
		rows.push_back({ tr::STOP_WATCHING, tr::STOP_WATCHING_HELP, {}, {}, [&o, &menu] { o.stop(); menu.close(); } });
		if (!o.watching_quick())
			rows.push_back({ tr::PLAY_NEXT, tr::PLAY_NEXT_HELP, {}, {}, [&o, &s, &menu, changed] {
				const std::string c = o.watch_code();
				named(s, menu, changed, [&o, &s, &menu, c] {   // (a name first if there's none, as every join: the host and the watchers see it)
					tr::line err;
					// (into the room's line: a Rooms 2 room's (its watch code is its code), a room as before's joined in its line, the
					// lobby saying which (a code not in the list, an unlisted room's, asked as a Rooms 2 room's first))
					if (!o.room2_enter(s, c, err, true)) o.tell_failure(err);   // (the watch stopped: why, on the Online page it goes back to)
					menu.close();
				});
			} });
		return;
	}
	menu_item who{ tr::MR_PLAYING, "", [&o] {
		return o.opponent() + "   " + tr::fill(tr::N_MS, { { "n", std::to_string(o.ping()) } }) + (o.via_relay() ? "   " + std::string(tr::MR_RELAY) : "") + (o.interrupted() ? "   " + std::string(tr::MR_INTERRUPTED) : "");
	}, {}, {}, true };
	rows.push_back(who);
	rows.push_back(delay_row(o, s, changed));
	rows.push_back(connection_row(s, changed));
	rows.push_back({ tr::MR_LEAVE, tr::MR_LEAVE_HELP, {}, {},
		[&o, &menu] {
			menu_page q{ tr::MR_LEAVE_Q, tr::MR_LEAVE_Q_NOTE, {} };
			q.items.push_back({ tr::MR_STAY, "", {}, {}, [&menu] { menu.pop(); } });   // (first: a slip of the thumb stays)
			q.items.push_back({ tr::MR_LEAVE_GO, "", {}, {}, [&o, &menu] { o.stop(); menu.close(); } });
			menu.push(q);
		} });
}

// (Game > Customize's: a look's or a profile's name, a colour of one's own; VF4 Recomp's, the same)
menu_page text_page(game_menu &menu, const std::string &title, const std::string &sub, const std::string &initial, size_t max,
                    std::function<bool(const std::string &text, std::string &problem)> save)
{
	menu_page p{ title, "", {} };
	auto t = std::make_shared<Entry>();
	add_to(*t, NAME_LETTERS, max, initial);
	auto done = [&menu, t, save] {
		std::string text = t->text;
		while (!text.empty() && text.back() == ' ') text.pop_back();
		if (save(text, t->problem)) menu.pop();
	};
	for (char ch : NAME_PAD)
		p.items.push_back({ std::string(1, ch), "", {}, {}, [t, ch, max] { add_to(*t, NAME_LETTERS, max, std::string(1, ch)); } });
	p.items.push_back({ tr::KEY_DELETE, "", {}, {}, [t] { if (!t->text.empty()) t->text.pop_back(); } });
	p.items.push_back({ tr::KEY_OK, "", {}, {}, done });
	p.start = 0;
	p.text = true;
	p.on_event = [&menu, t, done, max](const SDL_Event &e) {
		return entry_event(menu, *t, NAME_LETTERS, max, e, done, [&menu] { menu.pop(); }, [] {});
	};
	p.screen = [t, max, title, sub](int sel, bool pad) {
		std::string r = "<div class=\"scr\"><div class=\"col\"><div class=\"title\">" + E(title) + "</div>"
		                "<div class=\"sub\">" + E(sub) + "</div>"
		                "<div style=\"margin-top: " + std::string(pad ? "36dp" : "64dp") + "\">" + boxes(t->text, max, "nm", true, false) + "</div>";
		if (pad) r += keypad(NAME_PAD, 14, 0, sel, true, "name");
		else r += "<div class=\"typed\"><div>" + E(tr::JUST_TYPE_IT) + "</div><div class=\"small\">" + E(tr::NAME_LETTERS) + "</div></div>";
		if (!t->problem.empty()) r += "<div class=\"problem\">" + E(t->problem) + "</div>";
		r += "</div>";
		return r + (pad ? foot(true, { { "A", "", tr::HINT_TYPE }, { "X", "", tr::HINT_DELETE }, { "Start", "", tr::HINT_SAVE }, { "B", "", tr::HINT_CANCEL } })
		                : foot(false, { { "", "Enter", tr::HINT_SAVE }, { "", "Backspace", tr::HINT_DELETE }, { "", "Esc", tr::HINT_CANCEL } })) + "</div>";
	};
	return p;
}

menu_page hex_page(game_menu &menu, const std::string &title, const std::string &sub, const std::string &initial,
                   std::function<bool(const std::string &text, std::string &problem)> save)
{
	static const std::string HEX = "0123456789ABCDEF";
	menu_page p{ title, "", {} };
	auto t = std::make_shared<Entry>();
	add_to(*t, HEX, 6, initial);
	// (the colour it begins with as if selected: the first digit typed starts a new one, Delete edits it)
	auto fresh = std::make_shared<bool>(!t->text.empty());
	auto done = [&menu, t, save] { if (save(t->text, t->problem)) menu.pop(); };
	for (char ch : HEX)
		p.items.push_back({ std::string(1, ch), "", {}, {}, [t, fresh, ch] {
			if (*fresh) t->text.clear(), *fresh = false;
			add_to(*t, HEX, 6, std::string(1, ch));
		} });
	p.items.push_back({ tr::KEY_DELETE, "", {}, {}, [t, fresh] { *fresh = false; if (!t->text.empty()) t->text.pop_back(); t->problem.clear(); } });
	p.items.push_back({ tr::KEY_OK, "", {}, {}, done });
	p.start = 0;
	p.text = true;
	p.on_event = [&menu, t, fresh, done](const SDL_Event &e) {
		if (*fresh) {
			const bool digit = e.type == SDL_EVENT_KEY_DOWN && !(e.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) &&
			                   ((e.key.key >= '0' && e.key.key <= '9') || (e.key.key >= 'a' && e.key.key <= 'f'));
			const bool typed = e.type == SDL_EVENT_TEXT_INPUT && e.text.text && HEX.find(char(toupper(uint8_t(e.text.text[0])))) != std::string::npos;
			const bool edit = (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_BACKSPACE) ||
			                  (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_WEST);
			if (digit || typed) t->text.clear(), *fresh = false;
			else if (edit) *fresh = false;
		}
		return entry_event(menu, *t, HEX, 6, e, done, [&menu] { menu.pop(); }, [] {});
	};
	p.screen = [t, title, sub](int sel, bool pad) {
		// (the colour itself beside the digits once there are 6 of them)
		const std::string swatch = t->text.size() == 6 ? "#" + t->text : "transparent";
		std::string r = "<div class=\"scr\"><div class=\"col\"><div class=\"title\">" + E(title) + "</div>"
		                "<div class=\"sub\">" + E(sub) + "</div>"
		                "<div style=\"margin-top: " + std::string(pad ? "36dp" : "64dp") + "\">" + boxes(t->text, 6, "nm", true, false) + "</div>"
		                "<div style=\"margin: 18dp auto 0dp auto; width: 160dp; height: 44dp; border-radius: 6dp; border: 2dp #ffffff40; background-color: " + swatch + ";\"></div>";
		if (pad) r += keypad(HEX, 8, 0, sel, true, "name");
		else r += "<div class=\"typed\"><div>" + E(tr::JUST_TYPE_IT) + "</div><div class=\"small\">" + E(tr::HEX_LETTERS) + "</div></div>";
		if (!t->problem.empty()) r += "<div class=\"problem\">" + E(t->problem) + "</div>";
		r += "</div>";
		return r + (pad ? foot(true, { { "A", "", tr::HINT_TYPE }, { "X", "", tr::HINT_DELETE }, { "Start", "", tr::HINT_SAVE }, { "B", "", tr::HINT_CANCEL } })
		                : foot(false, { { "", "Enter", tr::HINT_SAVE }, { "", "Backspace", tr::HINT_DELETE }, { "", "Esc", tr::HINT_CANCEL } })) + "</div>";
	};
	return p;
}

} // namespace online_menu
