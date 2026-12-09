// relaytest: a room match's way when the relay's answer comes first (no STUN or TURN server needed). Two sessions over
// RoomLinks on this machine, each given the other's "own" address and "relay" address; both are forwarders here, so
// how each way behaves can be set: the relay's straight away, the direct one shut for a while, slower, never open, or
// open one way only. A relay's way that won the race should give way to the direct one once it's open both ways, and
// only then; the match runs on throughout.
//   relaytest [--only N]
#include "../src/net/room_link.h"
#include "../src/net/session.h"
#include <arpa/inet.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

double now_ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

struct Count : vfnet::Game
{
	uint64_t s = 0;
	bool begin(const std::vector<uint8_t> &blob) override { s = blob.size(); return true; }
	void save(std::vector<uint8_t> &st) override { st.resize(8); memcpy(st.data(), &s, 8); }
	bool load(const std::vector<uint8_t> &st) override { if (st.size() != 8) return false; memcpy(&s, st.data(), 8); return true; }
	void advance(const uint16_t in[2], bool) override { s = (s ^ in[0] ^ uint64_t(in[1]) << 16) * 0x9E3779B97F4A7C15ull + 1; }
};

// One way between the two: a UDP socket on 127.0.0.1 passing what the host sends to the guest and back
struct Forwarder
{
	int s = -1;
	uint16_t port = 0, host = 0, guest = 0;
	double delay = 0, open_at = 0, shut_at = 1e300;   // (each datagram held this long; everything dropped before open_at)
	bool shut_to_guest = true;              // (from shut_at: the guest's way shut too, not only the host's)
	bool to_guest = true, to_host = true;   // (a direction shut for good)
	uint16_t no_answers_to = 0;             // (a probe's answer, VFNA, to this side lost: host or guest, 0 none)
	double answers_late = 0;                // (each VFNA held this much longer than the rest)
	int passed = 0;
	struct Held { double at; uint16_t to; std::vector<uint8_t> b; };
	std::deque<Held> held;
	bool open()
	{
		s = socket(AF_INET, SOCK_DGRAM, 0);
		sockaddr_in a{};
		a.sin_family = AF_INET;
		a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		if (bind(s, reinterpret_cast<sockaddr *>(&a), sizeof a) != 0) return false;
		socklen_t n = sizeof a;
		getsockname(s, reinterpret_cast<sockaddr *>(&a), &n);
		port = ntohs(a.sin_port);
		fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
		return true;
	}
	~Forwarder() { if (s >= 0) close(s); }
	std::string address() const { return "127.0.0.1:" + std::to_string(port); }
	void pump(double t)
	{
		uint8_t b[2048];
		for (;;) {
			sockaddr_in from{};
			socklen_t n = sizeof from;
			const ssize_t len = recvfrom(s, b, sizeof b, 0, reinterpret_cast<sockaddr *>(&from), &n);
			if (len < 0) break;
			const uint16_t p = ntohs(from.sin_port);
			uint16_t to = 0;
			if (p == host && to_guest) to = guest;
			else if (p == guest && to_host) to = host;
			if (!to || t < open_at) continue;
			if (t >= shut_at && (to == host || shut_to_guest)) continue;   // (gone mid-match: a router's mapping dropped)
			const bool answer = len >= 4 && memcmp(b, "VFNA", 4) == 0;
			if (answer && to == no_answers_to) continue;
			held.push_back({ t + delay + (answer ? answers_late : 0), to, std::vector<uint8_t>(b, b + len) });
		}
		for (auto h = held.begin(); h != held.end();) {   // (in order of when each is due: a late answer overtaken)
			if (h->at > t) { ++h; continue; }
			sockaddr_in a{};
			a.sin_family = AF_INET;
			a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
			a.sin_port = htons(h->to);
			sendto(s, h->b.data(), h->b.size(), 0, reinterpret_cast<sockaddr *>(&a), sizeof a);
			h = held.erase(h);
			passed++;
		}
	}
};

struct Case
{
	const char *what;
	double direct_delay, direct_open_ms, relay_delay;
	bool direct_to_guest, direct_to_host;
	bool begin_relayed, end_relayed;   // (as each side should see it: at the start, and at the end)
	double direct_shut_ms = 0;         // (the direct way gone this long after the start, 0 never)
	bool shut_both = true;             // (both ways gone then, or only the one to the host)
	int stall = 0;                     // (a side not listening from 5.0 s to 6.2 s, a window dragged or a hitch: 1 the host, 2 the guest)
	bool stall_all = false;            // (its frames held up too, not only its polls: the whole game stopped)
	bool two_direct = false;           // (two direct ways, each side's probe answered on a different one: the
	                                   // first's answers to the guest lost, the second's to the host)
	double answers_late = 0;           // (the direct way's probe answers held this much longer than the rest)
};

bool run(const Case &c)
{
	vfnet::RoomLink a, b;
	std::string err;
	if (!a.open(0, err) || !b.open(0, err)) { printf("  open: %s\n", err.c_str()); return false; }
	a.allow_loopback(true);
	b.allow_loopback(true);
	Forwarder direct, relay, direct2;
	if (!direct.open() || !relay.open() || !direct2.open()) { printf("  a forwarder didn't open\n"); return false; }
	for (Forwarder *f : { &direct, &relay, &direct2 }) f->host = a.local_port(), f->guest = b.local_port();
	const double t0 = now_ms();
	for (Forwarder *f : { &direct, &direct2 }) {
		f->delay = c.direct_delay, f->open_at = t0 + c.direct_open_ms;
		f->to_guest = c.direct_to_guest, f->to_host = c.direct_to_host;
		f->answers_late = c.answers_late;
		if (c.direct_shut_ms > 0) f->shut_at = t0 + c.direct_shut_ms, f->shut_to_guest = c.shut_both;
	}
	relay.delay = c.relay_delay;
	// (each side's "own" address, as the lobby gives it, is the direct forwarder; its "relay" the relay one)
	std::vector<std::string> own = { direct.address() };
	if (c.two_direct) {
		own.push_back(direct2.address());
		direct.no_answers_to = b.local_port(), direct2.no_answers_to = a.local_port();
	}
	a.set_peer(own, relay.address(), true);
	b.set_peer(own, relay.address(), false);
	Count ga, gb;
	vfnet::Config cfg;
	cfg.token = 0x1234567890ABCDEFull;
	vfnet::Session sa(a, ga, { "test", "v1", 1, "HOST" }, cfg, true, std::vector<uint8_t>(3000, 7));
	vfnet::Session sb(b, gb, { "test", "v1", 1, "GUEST" }, cfg, false);
	double next = now_ms();
	bool seen_lock = false, began[2] = {};
	while ((sa.frame() < 700 || sb.frame() < 700) && sa.state() != vfnet::Session::State::ended && sb.state() != vfnet::Session::State::ended &&
	       now_ms() - t0 < 25000) {
		const double t = now_ms();
		direct.pump(t);
		direct2.pump(t);
		relay.pump(t);
		const bool stalled = t - t0 >= 5000 && t - t0 < 6200;
		const bool deaf[2] = { stalled && c.stall == 1, stalled && c.stall == 2 };
		if (!deaf[0]) sa.poll(t);
		if (!deaf[1]) sb.poll(t);
		if (!seen_lock && a.locked() && b.locked()) { seen_lock = true; began[0] = a.via_relay(), began[1] = b.via_relay(); }
		if (t >= next) {
			if (!(deaf[0] && c.stall_all)) sa.step(uint16_t(sa.frame() / 7));
			if (!(deaf[1] && c.stall_all)) sb.step(uint16_t(sb.frame() / 5));
			next += 16.7;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	auto id = [](const std::string &x) { return x; };
	const bool ran = sa.frame() >= 700 && sb.frame() >= 700 && sa.state() == vfnet::Session::State::running && sb.state() == vfnet::Session::State::running;
	const bool ok = ran && began[0] == c.begin_relayed && began[1] == c.begin_relayed && a.via_relay() == c.end_relayed && b.via_relay() == c.end_relayed;
	printf("  %-4s %s: frames %u/%u in %.1f s; began %s/%s, ended %s/%s; ping %.0f ms; direct passed %d, relay %d\n", ok ? "ok" : "FAIL", c.what,
	       sa.frame(), sb.frame(), (now_ms() - t0) / 1000, began[0] ? "relay" : "direct", began[1] ? "relay" : "direct", a.via_relay() ? "relay" : "direct",
	       b.via_relay() ? "relay" : "direct", sa.stats().rtt_ms, direct.passed, relay.passed);
	if (!ok) printf("       host: %s\n       guest: %s\n", a.report(id).c_str(), b.report(id).c_str());
	return ok;
}

// A Rooms 2 member keeps one link seat after seat: each new opponent's counts start again, not the last one's addresses
// and strangers carried on (their lines in the log, and on a Mac the Local Network note, from a refusal seats before)
bool counts_start_again()
{
	vfnet::RoomLink a;
	std::string err;
	if (!a.open(0, err)) { printf("  open: %s\n", err.c_str()); return false; }
	a.allow_loopback(true);
	Forwarder first, second;
	if (!first.open() || !second.open()) { printf("  a forwarder didn't open\n"); return false; }
	a.set_peer({ first.address() }, "", true);   // (its knocks go to the first opponent: counted)
	const int x = socket(AF_INET, SOCK_DGRAM, 0);   // (and a datagram from no one expected)
	sockaddr_in to{};
	to.sin_family = AF_INET;
	to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	to.sin_port = htons(a.local_port());
	sendto(x, "hello", 5, 0, reinterpret_cast<sockaddr *>(&to), sizeof to);
	std::this_thread::sleep_for(std::chrono::milliseconds(50));
	std::vector<uint8_t> got;
	while (a.recv(got)) {}
	close(x);
	auto id = [](const std::string &s) { return s; };
	const std::string before = a.report(id);
	a.set_peer({ second.address() }, "", true);
	const std::string after = a.report(id);
	const bool ok = before.find(first.address()) != std::string::npos && before.find("no one expected") != std::string::npos &&
	                after.find(first.address()) == std::string::npos && after.find("no one expected") == std::string::npos;
	printf("  %-4s the next opponent's counts start again\n", ok ? "ok" : "FAIL");
	if (!ok) printf("       before: %s\n       after: %s\n", before.c_str(), after.c_str());
	return ok;
}

} // namespace

int main(int argc, char **argv)
{
	int only = 0;
	for (int i = 1; i + 1 < argc; i++)
		if (!strcmp(argv[i], "--only")) only = atoi(argv[++i]);
	const Case cases[] = {
		{ "direct first", 0, 0, 30, true, true, false, false },
		// (the relay first by 30 ms, but the host's wait for a direct hello, DIRECT_WAIT_MS, has it begin direct)
		{ "the relay first, direct slower", 30, 0, 0, true, true, false, false },
		{ "the relay first, direct open 2 s on", 0, 2000, 0, true, true, true, false },
		{ "direct never open", 0, 1e9, 0, true, true, true, true },
		{ "direct to the guest only", 0, 0, 20, true, false, true, true },
		{ "direct open 12 s on (too late)", 0, 12000, 0, true, true, true, true },
		{ "moved direct, then direct gone at 5 s", 0, 2000, 0, true, true, true, true, 5000, true },
		{ "moved direct, then the way to the host gone at 5 s", 0, 2000, 0, true, true, true, true, 5000, false },
		// (one side not listening for 1.2 s with the direct way open: still direct, a stall isn't the way gone)
		{ "moved direct, the host's polls held up 5.0-6.2 s", 0, 2000, 0, true, true, true, false, 0, true, 1 },
		{ "moved direct, the guest's game stopped 5.0-6.2 s", 0, 2000, 0, true, true, true, false, 0, true, 2, true },
		{ "moved direct, direct gone at 5 s and the host's polls held up 5.0-6.2 s", 0, 2000, 0, true, true, true, true, 5000, true, 1 },
		// (the host moved to one of the guest's own addresses and the guest to another: each hears the other straight,
		// not on its own way, and that's the direct way working)
		{ "moved direct on two ways, each side's answer on the other", 0, 2000, 0, true, true, true, false, 0, true, 0, false, true },
		// (answers 4 s late: moved direct at about 6 s, direct gone at 7 s, back on the relay at about 9 s with answers
		// still coming: those mustn't move it direct again)
		{ "moved direct, direct gone at 7 s, answers 4 s late", 0, 2000, 0, true, true, true, true, 7000, true, 0, false, false, 4000 },
	};
	int failed = 0, n = 0;
	for (const Case &c : cases)
		if (++n == only || !only) failed += !run(c);
	if (++n == only || !only) failed += !counts_start_again();
	printf(failed ? "%d FAILED\n" : "all passed\n", failed);
	return failed ? 1 : 0;
}
