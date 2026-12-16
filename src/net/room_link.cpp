#include "room_link.h"
#include "stun.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
static const sock_t NO_SOCKET = INVALID_SOCKET;
static void close_socket(sock_t s) { closesocket(s); }
static std::string last_error() { return "error " + std::to_string(WSAGetLastError()); }
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock_t;
static const sock_t NO_SOCKET = -1;
static void close_socket(sock_t s) { close(s); }
static std::string last_error() { return strerror(errno); }
#endif

namespace vfnet {

namespace {

constexpr double DIRECT_WAIT_MS = 1500;   // (a host's wait for a direct way before a relay's: direct_until)

double now_ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// "1.2.3.4:5678" / "[v6]:5678": its address part
std::string ip_of(const std::string &a)
{
	if (!a.empty() && a[0] == '[') return a.substr(1, a.find(']') - 1);
	const size_t c = a.rfind(':');
	return c == std::string::npos ? a : a.substr(0, c);
}

// A socket address as text, IPv4 mapped into IPv6 shown as IPv4
std::string text_of(const sockaddr_storage &ss)
{
	char host[INET6_ADDRSTRLEN] = {};
	if (ss.ss_family == AF_INET6) {
		const sockaddr_in6 &a = reinterpret_cast<const sockaddr_in6 &>(ss);
		const uint8_t *b = reinterpret_cast<const uint8_t *>(&a.sin6_addr);
		static const uint8_t mapped[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF };
		if (!memcmp(b, mapped, 12)) {
			inet_ntop(AF_INET, b + 12, host, sizeof host);
			return std::string(host) + ":" + std::to_string(ntohs(a.sin6_port));
		}
		inet_ntop(AF_INET6, &a.sin6_addr, host, sizeof host);
		return "[" + std::string(host) + "]:" + std::to_string(ntohs(a.sin6_port));
	}
	const sockaddr_in &a = reinterpret_cast<const sockaddr_in &>(ss);
	inet_ntop(AF_INET, &a.sin_addr, host, sizeof host);
	return std::string(host) + ":" + std::to_string(ntohs(a.sin_port));
}

// One way of writing an address, whoever wrote it (the STUN parser writes IPv6 in full, the socket's in short, a
// lobby in either case): compared as text, they must be written the same. "" if it isn't one.
bool sockaddr_of(const std::string &a, bool v6_socket, sockaddr_storage &ss, socklen_t &len);
std::string canon(const std::string &a)
{
	sockaddr_storage ss{};
	socklen_t len;
	return sockaddr_of(a, true, ss, len) ? text_of(ss) : std::string();
}

// "ip:port" (numbers only) as a socket address for a socket of this family (IPv4 mapped on an IPv6 one)
bool sockaddr_of(const std::string &a, bool v6_socket, sockaddr_storage &ss, socklen_t &len)
{
	std::string host = ip_of(a);
	const size_t c = a.rfind(':');
	if (c == std::string::npos) return false;
	const int port = atoi(a.c_str() + c + 1);
	if (port <= 0 || port > 65535) return false;
	memset(&ss, 0, sizeof ss);
	in_addr v4{};
	in6_addr v6{};
	if (inet_pton(AF_INET, host.c_str(), &v4) == 1) {
		if (v6_socket) {
			sockaddr_in6 &s6 = reinterpret_cast<sockaddr_in6 &>(ss);
			s6.sin6_family = AF_INET6;
#if defined(__APPLE__) || defined(__FreeBSD__)
			s6.sin6_len = sizeof s6;
#endif
			s6.sin6_port = htons(uint16_t(port));
			uint8_t *b = reinterpret_cast<uint8_t *>(&s6.sin6_addr);
			b[10] = b[11] = 0xFF;
			memcpy(b + 12, &v4, 4);
			len = sizeof s6;
		} else {
			sockaddr_in &s4 = reinterpret_cast<sockaddr_in &>(ss);
			s4.sin_family = AF_INET;
#if defined(__APPLE__) || defined(__FreeBSD__)
			s4.sin_len = sizeof s4;
#endif
			s4.sin_port = htons(uint16_t(port));
			s4.sin_addr = v4;
			len = sizeof s4;
		}
		return true;
	}
	if (v6_socket && inet_pton(AF_INET6, host.c_str(), &v6) == 1) {
		sockaddr_in6 &s6 = reinterpret_cast<sockaddr_in6 &>(ss);
		s6.sin6_family = AF_INET6;
#if defined(__APPLE__) || defined(__FreeBSD__)
		s6.sin6_len = sizeof s6;
#endif
		s6.sin6_port = htons(uint16_t(port));
		s6.sin6_addr = v6;
		len = sizeof s6;
		return true;
	}
	return false;
}

// "ip:port" as STUN carries it
bool stun_of(const std::string &a, stun::Address &x)
{
	sockaddr_storage ss;
	socklen_t len = 0;
	if (!sockaddr_of(a, false, ss, len)) {   // (IPv6)
		if (!sockaddr_of(a, true, ss, len)) return false;
		const sockaddr_in6 &s6 = reinterpret_cast<const sockaddr_in6 &>(ss);
		x.v6 = true;
		memcpy(x.ip, &s6.sin6_addr, 16);
		x.port = ntohs(s6.sin6_port);
		return true;
	}
	const sockaddr_in &s4 = reinterpret_cast<const sockaddr_in &>(ss);
	x.v6 = false;
	memcpy(x.ip, &s4.sin_addr, 4);
	x.port = ntohs(s4.sin_port);
	return true;
}

// A private network's address (192.168.x.x and the like, IPv6's fc00::/7 and fe80::/10): a relay on the internet
// can't reach it, so nothing's sent to it through one
bool private_address(const std::string &a)
{
	const std::string ip = ip_of(a);
	unsigned b[4];
	if (sscanf(ip.c_str(), "%u.%u.%u.%u", &b[0], &b[1], &b[2], &b[3]) == 4)
		return b[0] == 10 || (b[0] == 172 && b[1] >= 16 && b[1] <= 31) || (b[0] == 192 && b[1] == 168) || (b[0] == 169 && b[1] == 254);
	std::string l = ip.substr(0, 2);
	for (char &c : l) c = char(tolower(uint8_t(c)));
	return !ip.empty() && (l == "fc" || l == "fd" || l == "fe");
}

// An address a player's game can have, as the other side gives it (through the lobby): not this machine's own
// (loopback: unless testing on one machine), nor none, multicast or broadcast, nor port 0. A game is never made to
// send to anything else on the other side's say-so.
bool player_address(const std::string &a, bool loopback_ok)
{
	const std::string ip = ip_of(a);
	const size_t colon = a.rfind(':');
	if (ip.empty() || colon == std::string::npos || atoi(a.c_str() + colon + 1) <= 0 || atoi(a.c_str() + colon + 1) > 65535) return false;
	unsigned b[4];
	if (sscanf(ip.c_str(), "%u.%u.%u.%u", &b[0], &b[1], &b[2], &b[3]) == 4)
		return b[0] <= 255 && b[1] <= 255 && b[2] <= 255 && b[3] <= 255 && b[0] != 0 && b[0] < 224 && (b[0] != 127 || loopback_ok);
	std::string l = ip;
	for (char &c : l) c = char(tolower(c));
	if (l == "::" || l.rfind("ff", 0) == 0 || l.rfind("::ffff:", 0) == 0) return false;   // (mapped IPv4: given as IPv4, or not at all)
	return l != "::1" || loopback_ok;
}

std::string tid_key(const uint8_t tid[12]) { return std::string(reinterpret_cast<const char *>(tid), 12); }

} // namespace

struct RoomLink::Impl
{
	sock_t s = NO_SOCKET;
	bool v6 = true;
#ifdef _WIN32
	bool wsa = false;
#endif
	double started = now_ms();   // (gathering's start: when the servers were given)

	// STUN: this side's public address
	std::string stun_server, pub;
	int stun_tries = 0;
	double stun_next = 0;
	bool stun_done = true;

	// TURN: a relay address, kept alive
	enum Turn { OFF, ASKING, READY, FAILED } turn = OFF;
	std::string turn_server, user, password, realm, nonce, relay;
	std::vector<uint8_t> key;
	int turn_tries = 0;
	std::string alloc_tid;            // the latest ALLOCATE asked: its id, and its bytes (sent again as they are)
	std::vector<uint8_t> alloc_bytes;
	bool alloc_keyed = false;          // (with the login: a 401 to it is the login refused)
	double turn_first = 0;             // (when the first ALLOCATE went: the relay's time to answer counts from it)
	double turn_next = 0, refresh_at = 0, perm_at = 0;
	bool perm_dirty = false;
	double lifetime_s = 600;
	// Kept alive: a REFRESH every KEEP_MS, not only at half the allocation's life. With no match on nothing else goes
	// to the relay, and a router's UDP mapping to it can lapse in a few minutes (a room's player in line 11 minutes,
	// 14 Dec: every way through the relay silent at the next seat, twice, the relay still "ready"). And known dead:
	// three REFRESHes unanswered and nothing at all from the relay for DEAD_MS is the relay gone (the room's link is
	// then gathered again as one with no relay is). Data through it counts as an answer: never mid-match by a lost
	// reply or two
	static constexpr double KEEP_MS = 20000, DEAD_MS = 75000;
	double relay_alive_at = 0;
	int refresh_unanswered = 0, refresh_oks = 0;
	bool relay_lost = false;   // (a relay there was, known dead)
	double deaf_at = 0;   // (a test's: from then on nothing from the relay is heard, as after a lapsed mapping)
	std::map<std::string, uint16_t> pending;   // a request's transaction id: its kind (to ask again on a stale nonce)
	std::map<std::string, std::string> perm_of;   // a permission request's transaction id: the address it's for

	// for the log, when a connection can't be made: what went each way, and what the relay said
	struct Count { int sent = 0, failed = 0, got = 0, knocks = 0; int error = 0; };
	std::map<std::string, Count> counts;   // by way: "d " or "r " and the address
	struct Said { std::string text, addr, after; bool operator==(const Said &o) const { return text == o.text && addr == o.addr && after == o.after; } };
	std::vector<Said> said;                 // what the relay said ("the relay refused " 1.2.3.4 ": 403")
	int strangers = 0;                      // datagrams from no one expected
	std::vector<std::string> stranger_from; // (the first few's addresses)
	void note(const std::string &text, const std::string &addr = "", const std::string &after = "")
	{
		const Said w{ text, addr, after };
		if (said.size() < 12 && std::find(said.begin(), said.end(), w) == said.end()) said.push_back(w);
	}

	// the other player
	bool host = false, have_peer = false, relay_only = false, loopback_ok = false;
	std::vector<std::string> peer;   // their addresses, the relay's among them
	std::string peer_relay;
	int learned = 0;                 // (a guest's: the host's addresses learnt from its knocks, not the lobby's)
	struct Way { std::string to; bool relay = false; bool operator==(const Way &o) const { return to == o.to && relay == o.relay; } };
	bool have_last = false, is_locked = false;
	Way last, way;
	double punch_until = 0, punch_next = 0;
	// A host's wait for a direct way (from set_peer, this long at most): a guest's hello through a relay isn't let up to
	// the session meanwhile, so the first good hello (which the session locks onto) is a direct one whenever direct gets
	// through in time. Both sides' NATs open only once each has sent the other's address something (the guest's hellos,
	// the host's knocks), a round trip or so, while a relay's way can be open already (its permission still kept from
	// the seat before): Rooms 2's matches settled on the relay with direct working. Only when the guest gave addresses
	// of its own besides its relay (a Hide my IP guest has none: no wait). The guest's hellos keep coming every 100 ms
	// meanwhile, so nothing the other side sends changes: only which of them the host answers first.
	double direct_until = 0;

	// A match locked onto a relay while a direct way may yet open (the relay's hello simply got there first, the
	// routers' holes not made yet: rooms, 8 Dec, a direct datagram got through but the relay's won): for a while each
	// side sends "VFNU" and a number of its own to the other's own addresses, and the other answers "VFNA" with it.
	// The answer from an address is both ways working there, so that's this side's way from then on; what comes by
	// the relay still counts, and so does what comes from an address this side has answered (the other side's moved)
	uint8_t probe_id[12] = {};
	double upgrade_until = 0, upgrade_next = 0, locked_at = 0, upgraded_after = -1;
	bool have_prev = false;
	// (and back: the direct way gone quiet for two seconds (a router's mapping dropped mid-match), the relay's way that
	// worked is this side's again, for the rest of the match: never moved again, so never back and forth. Quiet only
	// while this side was listening: a gap between ticks (the window dragged, a hitch) moves got_way_at on by as much,
	// and it's judged once the socket's been read, not before what waited there is seen)
	double got_way_at = 0, fell_back_after = -1, ticked_at = 0;
	static constexpr double QUIET_MS = 2000, DEAF_MS = 250;
	Way prev;
	std::vector<std::string> answered;   // (the other player's own addresses this side has answered from)
	bool relayish(const Way &w) const { return w.relay || (!peer_relay.empty() && w.to == peer_relay); }
	bool own_address(const Way &w) const   // (the other player's own, as given or learnt: not by or to a relay)
	{
		return !w.relay && w.to != peer_relay && std::find(peer.begin(), peer.end(), w.to) != peer.end();
	}

	~Impl()
	{
		if (s != NO_SOCKET) {
			if (turn == READY) refresh(0);   // (the relay let go at once, not left to time out)
			close_socket(s);
		}
#ifdef _WIN32
		if (wsa) WSACleanup();
#endif
	}

	void send_to(const std::string &to, const uint8_t *p, size_t n)
	{
		sockaddr_storage ss;
		socklen_t len = 0;
		if (s == NO_SOCKET || !sockaddr_of(to, v6, ss, len)) return;
		sendto(s, reinterpret_cast<const char *>(p), int(n), 0, reinterpret_cast<const sockaddr *>(&ss), len);
	}
	// (the other player's ways: counted, and why a send failed kept)
	void send_counted(const std::string &to, const uint8_t *p, size_t n)
	{
		sockaddr_storage ss;
		socklen_t len = 0;
		Count &c = counts["d " + to];
		c.sent++;
		if (s == NO_SOCKET || !sockaddr_of(to, v6, ss, len)) { c.failed++; return; }
		if (sendto(s, reinterpret_cast<const char *>(p), int(n), 0, reinterpret_cast<const sockaddr *>(&ss), len) < 0) {
			c.failed++;
#ifdef _WIN32
			c.error = WSAGetLastError();
#else
			c.error = errno;
#endif
		}
	}
	void send_to(const std::string &to, const std::vector<uint8_t> &b) { send_to(to, b.data(), b.size()); }

	// ---- STUN ----
	void binding()
	{
		stun::Message q;
		q.type = stun::BINDING;
		stun::random_tid(q.tid);
		pending[tid_key(q.tid)] = stun::BINDING;
		send_to(stun_server, q.encode());
	}

	// ---- TURN ----
	std::vector<uint8_t> turn_send(stun::Message &q)
	{
		stun::random_tid(q.tid);
		if (!key.empty()) {
			q.add_string(stun::A_USERNAME, user);
			q.add_string(stun::A_REALM, realm);
			q.add_string(stun::A_NONCE, nonce);
		}
		pending[tid_key(q.tid)] = q.type;
		std::vector<uint8_t> bytes = q.encode(key);
		send_to(turn_server, bytes);
		if (pending.size() > 64) pending.erase(pending.begin());
		return bytes;
	}
	// A new ALLOCATE (at the start, or with a new login or nonce); one not answered is sent again as it was, the same
	// id: a new id for the same thing is another request to the relay, and the second of two is refused (437)
	void allocate()
	{
		stun::Message q;
		q.type = stun::ALLOCATE;
		q.add_u32(stun::A_TRANSPORT, 17u << 24);   // (UDP)
		q.add_u32(stun::A_LIFETIME, 600);
		alloc_keyed = !key.empty();
		alloc_bytes = turn_send(q);
		alloc_tid = tid_key(q.tid);
		turn_next = now_ms() + 500;
	}
	void refresh(uint32_t lifetime)
	{
		stun::Message q;
		q.type = stun::REFRESH;
		q.add_u32(stun::A_LIFETIME, lifetime);
		turn_send(q);
	}
	// One request for each of the other player's addresses a relay can reach: a relay refuses a request with any
	// address it won't relay to (a private network's, as Cloudflare's does), and one refused mustn't take the rest
	void permit()
	{
		for (const std::string &a : peer) permit_one(a);
	}
	void permit_one(const std::string &a)
	{
		stun::Address x;
		if (private_address(a) || !stun_of(a, x)) return;
		x.port = 0;
		stun::Message q;
		q.type = stun::PERMISSION;
		q.add_address(stun::A_PEER, x);
		turn_send(q);
		perm_of[tid_key(q.tid)] = a;
		if (perm_of.size() > 64) perm_of.erase(perm_of.begin());
	}
	void turn_reply(const stun::Message &r)
	{
		auto it = pending.find(tid_key(r.tid));
		if (it == pending.end()) return;   // (not a reply to anything asked: a stranger's, or one too late)
		const uint16_t asked = it->second;
		pending.erase(it);
		relay_alive_at = now_ms();   // (any answer to something asked: the relay hears this socket and is heard)
		refresh_unanswered = 0;
		const int code = r.error_code();
		std::string perm_for;
		if (auto p = perm_of.find(tid_key(r.tid)); p != perm_of.end()) { perm_for = p->second; perm_of.erase(p); }
		// an ALLOCATE's answer counts only for the latest asked, and only while it's being asked (a late one's
		// answer, or one to a copy, says nothing of the allocation there is)
		if (asked == stun::ALLOCATE && (turn != ASKING || tid_key(r.tid) != alloc_tid)) return;
		if (code == 401 || code == 438) {   // (a login wanted, or a nonce gone stale: again with the new one)
			const std::string rl = r.get_string(stun::A_REALM), nc = r.get_string(stun::A_NONCE);
			if (nc.empty()) { if (asked == stun::ALLOCATE) { turn = FAILED; note("the relay refused this side: " + std::to_string(code)); } return; }
			if (code == 401 && asked == stun::ALLOCATE && alloc_keyed && rl == realm) { turn = FAILED; note("the relay refused the login"); return; }
			if (!rl.empty()) realm = rl;
			nonce = nc;
			key = stun::long_term_key(user, realm, password);
			if (asked == stun::ALLOCATE) { turn_tries = std::min(turn_tries, 4); allocate(); }   // (the login's own tries)
			else if (asked == stun::REFRESH) refresh(uint32_t(lifetime_s));
			else if (asked == stun::PERMISSION && !perm_for.empty()) permit_one(perm_for);   // (that one again: not all of them)
			return;
		}
		if (r.type == stun::ALLOCATE_OK) {
			stun::Address a;
			if (r.get_address(stun::A_RELAYED, a)) relay = canon(a.text());
			if (pub.empty() && r.get_address(stun::A_XOR_MAPPED, a)) pub = canon(a.text());
			if (const auto *v = r.get(stun::A_LIFETIME); v && v->size() == 4)
				lifetime_s = std::max(60.0, double(uint32_t((*v)[0]) << 24 | uint32_t((*v)[1]) << 16 | uint32_t((*v)[2]) << 8 | (*v)[3]));
			turn = relay.empty() ? FAILED : READY;
			refresh_at = now_ms() + std::min(lifetime_s * 500, KEEP_MS);
			perm_dirty = have_peer;
			if (static int tested = 0; turn == READY && tested++ == 0)   // (the process's first link only: the one gathered after hears)
				if (const char *e = getenv("VF_TEST_RELAY_DEAF_S")) deaf_at = now_ms() + atof(e) * 1000;
		} else if (r.type == stun::ALLOCATE_ERR) { turn = FAILED; note("the relay refused this side: " + std::to_string(code)); }
		else if (r.type == stun::REFRESH_OK) refresh_oks++, refresh_at = now_ms() + std::min(lifetime_s * 500, KEEP_MS);
		else if (r.type == stun::REFRESH_ERR) {   // (the allocation gone: a sleep, the relay restarted; nothing more through it)
			note("the relay refused to keep it: " + std::to_string(code));
			relay.clear();
			turn = FAILED;
		}
		else if (r.type == stun::PERMISSION_OK) { perm_at = now_ms(); note("the relay let through ", perm_for); }
		else if (r.type == stun::PERMISSION_ERR) note("the relay refused ", perm_for, ": " + std::to_string(code));
	}

	// ---- the ways to the other player ----
	std::vector<Way> ways() const
	{
		std::vector<Way> w;
		if (!relay_only)
			for (const std::string &a : peer) w.push_back({ a, false });
		if (turn == READY)
			for (const std::string &a : peer)
				if (!private_address(a)) w.push_back({ a, true });
		return w;
	}
	void send_way(const Way &w, const uint8_t *p, size_t n)
	{
		if (!w.relay) { send_counted(w.to, p, n); return; }
		counts["r " + w.to].sent++;
		stun::Message q;   // (a send indication: through this side's relay)
		q.type = stun::SEND;
		stun::random_tid(q.tid);
		stun::Address x;
		if (!stun_of(w.to, x)) return;
		q.add_address(stun::A_PEER, x);
		q.add(stun::A_DATA, p, n);
		send_to(turn_server, q.encode());
	}
	bool peer_ip(const std::string &from) const
	{
		const std::string ip = ip_of(from);
		for (const std::string &a : peer)
			if (ip_of(a) == ip) return true;
		return false;
	}

	// A guest: the host's knock (or datagram) from its own IP but a port the lobby didn't give, the host's router
	// having made a new mapping for this side (a symmetric NAT: a mapping per destination, the lobby's port being the
	// one made for the STUN server). That address is the host's way back, so it's tried as one of the host's: hellos go
	// there too. Only the lobby's host's IP, and a few: the session still lets in only the host's welcome with this
	// game's token, as it does at any address. (A host needs none of this: it answers whoever sent a good hello.)
	void learn(const Way &came)
	{
		if (host || !have_peer || is_locked || learned >= 4) return;
		if (relay_only && !came.relay) return;
		// (the IP of an address of the host's own, not its relay's: a relay's IP is shared by everyone on it)
		bool theirs = false;
		for (const std::string &a : peer)
			if (a != peer_relay && ip_of(a) == ip_of(came.to) && ip_of(a) != ip_of(peer_relay)) theirs = true;
		if (!theirs) return;
		if (std::find(peer.begin(), peer.end(), came.to) != peer.end()) return;
		peer.push_back(came.to);
		learned++;
		perm_dirty = true;
	}

	void fall_back_if_quiet()   // (once the socket's been read: what came while this side wasn't looking counted)
	{
		const double t = now_ms();
		if (is_locked && have_prev && fell_back_after < 0 && !relayish(way) && relayish(prev) && t - got_way_at > QUIET_MS) {
			std::swap(way, prev);
			fell_back_after = t - locked_at;
			upgrade_until = 0;
		}
	}

	void tick()
	{
		const double t = now_ms();
		if (ticked_at > 0 && t - ticked_at > DEAF_MS) got_way_at += t - ticked_at;   // (not listening then: no quiet of theirs)
		ticked_at = t;
		if (!stun_done && t >= stun_next) {
			if (stun_tries++ < 12) { binding(); stun_next = t + 250; }
			else stun_done = true;
		}
		if (turn == ASKING && t >= turn_next) {
			if (turn_tries == 0) turn_first = t;
			if (turn_tries++ < 8) {
				if (alloc_bytes.empty()) allocate();
				else { pending[alloc_tid] = stun::ALLOCATE; send_to(turn_server, alloc_bytes); turn_next = t + 500; }   // (the same request again, still asked)
			}
			else { turn = FAILED; note("the relay didn't answer"); }
		}
		if (turn == READY) {
			if (t >= refresh_at) {
				if (refresh_unanswered >= 3 && t - relay_alive_at > DEAD_MS) {
					const Said w{ "the relay stopped answering", "", "" };
					if (std::find(said.begin(), said.end(), w) == said.end()) said.push_back(w);   // (said whatever else has been)
					relay.clear();
					turn = FAILED;
					relay_lost = true;
				} else {
					refresh(uint32_t(lifetime_s));
					refresh_unanswered++;
					refresh_at = t + KEEP_MS;
				}
			}
		}
		if (turn == READY) {
			if (have_peer && (perm_dirty || t - perm_at > 240000)) { permit(); perm_dirty = false; perm_at = t; }
		}
		if (t - started > 4000) {   // (gathering's time is up: what's found is what there is)
			stun_done = true;
			if (turn == ASKING && relay.empty() && turn_tries > 0 && t - turn_first > 6000) { turn = FAILED; note("the relay didn't answer in time"); }
		}
		if (host && have_peer && !is_locked && t < punch_until && t >= punch_next) {
			static const uint8_t knock[8] = { 'V', 'F', 'N', 'Q', 0, 0, 0, 0 };
			for (const Way &w : ways()) send_way(w, knock, sizeof knock);
			punch_next = t + 150;
		}
		if (is_locked && !relay_only && relayish(way) && t < upgrade_until && t >= upgrade_next) {
			uint8_t probe[16] = { 'V', 'F', 'N', 'U' };
			memcpy(probe + 4, probe_id, 12);
			for (const std::string &a : peer)
				if (a != peer_relay) send_counted(a, probe, sizeof probe);
			upgrade_next = t + 100;
		}
	}
};

RoomLink::RoomLink() : m(std::make_unique<Impl>()) {}
RoomLink::~RoomLink() = default;

bool RoomLink::open(uint16_t port, std::string &error)
{
#ifdef _WIN32
	if (!m->wsa) {
		WSADATA d;
		if (WSAStartup(MAKEWORD(2, 2), &d) != 0) { error = "Couldn't start the network (Winsock)."; return false; }
		m->wsa = true;
	}
#endif
	m->s = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
	m->v6 = m->s != NO_SOCKET;
	if (!m->v6) m->s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (m->s == NO_SOCKET) { error = "Couldn't open a UDP socket: " + last_error(); return false; }
	if (m->v6) {
		int off = 0;
		setsockopt(m->s, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char *>(&off), sizeof off);
	}
	int buf = 256 * 1024;
	setsockopt(m->s, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char *>(&buf), sizeof buf);
	setsockopt(m->s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char *>(&buf), sizeof buf);
#ifdef _WIN32
	u_long nb = 1;
	ioctlsocket(m->s, FIONBIO, &nb);
#else
	fcntl(m->s, F_SETFL, fcntl(m->s, F_GETFL, 0) | O_NONBLOCK);
#endif
	sockaddr_storage ss{};
	socklen_t len;
	if (m->v6) {
		sockaddr_in6 &a = reinterpret_cast<sockaddr_in6 &>(ss);
		a.sin6_family = AF_INET6;
		a.sin6_addr = in6addr_any;
		a.sin6_port = htons(port);
		len = sizeof a;
	} else {
		sockaddr_in &a = reinterpret_cast<sockaddr_in &>(ss);
		a.sin_family = AF_INET;
		a.sin_addr.s_addr = htonl(INADDR_ANY);
		a.sin_port = htons(port);
		len = sizeof a;
	}
	if (::bind(m->s, reinterpret_cast<const sockaddr *>(&ss), len) != 0) {
		if (port == 0) { error = "Couldn't open a port: " + last_error(); return false; }
		return open(0, error);   // (that port's taken: any other does, a room's peers are told which)
	}
	return true;
}

std::string RoomLink::resolve(const std::string &host, int port)
{
#ifdef _WIN32
	WSADATA d;
	if (WSAStartup(MAKEWORD(2, 2), &d) != 0) return "";
#endif
	std::string out;
	for (int family : { AF_INET, AF_INET6 }) {   // (IPv4 first: every network has it)
		addrinfo hints{}, *res = nullptr;
		hints.ai_family = family;
		hints.ai_socktype = SOCK_DGRAM;
		if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) == 0 && res) {
			sockaddr_storage ss{};
			memcpy(&ss, res->ai_addr, std::min<size_t>(res->ai_addrlen, sizeof ss));
			out = text_of(ss);
			freeaddrinfo(res);
			break;
		}
	}
#ifdef _WIN32
	WSACleanup();
#endif
	return out;
}

void RoomLink::use_stun(const std::string &server)
{
	if (server.empty()) return;
	m->stun_server = server;
	m->stun_done = false;
	m->started = now_ms();   // (gathering's time from now: not from when the link was made, the lobby asked meanwhile)
	m->stun_tries = 0;
	m->stun_next = 0;
}

void RoomLink::use_turn(const std::string &server, const std::string &user, const std::string &password)
{
	if (server.empty()) return;
	m->turn_server = server;
	m->user = user;
	m->password = password;
	m->turn = Impl::ASKING;
	m->started = now_ms();
	m->turn_tries = 0;
	m->turn_next = 0;
	m->alloc_tid.clear();
	m->alloc_bytes.clear();
	m->key.clear();
}

bool RoomLink::gathered() const { return m->stun_done && m->turn != Impl::ASKING; }

void RoomLink::set_relay_only(bool on) { m->relay_only = on; }
void RoomLink::allow_loopback(bool on) { m->loopback_ok = on; }

std::vector<std::string> RoomLink::candidates() const
{
	std::vector<std::string> out;
	if (m->relay_only) return out;   // (none given out: the relay's is the only way to this side)
	const std::string lan = lan_address();
	if (!lan.empty()) out.push_back(lan + ":" + std::to_string(local_port()));
	if (!m->pub.empty() && std::find(out.begin(), out.end(), m->pub) == out.end()) out.push_back(m->pub);
	return out;
}

namespace {
// (the scrambling: an FNV-1a 64 of the public address (its IP, the port left off: each game's own), XOR'd over the
// LAN address's 4 bytes, its port and a 16-bit check of them; "vf-lan-v1" as VF4 Recomp's, so every game reads every other's)
uint64_t lan_key(const std::string &pub)
{
	const std::string ip = pub.substr(0, pub.rfind(':'));
	uint64_t h = 0xcbf29ce484222325ull;
	for (char c : "vf-lan-v1|" + ip) h = (h ^ uint8_t(c)) * 0x100000001b3ull;
	return h;
}
uint16_t lan_check(uint64_t v)
{
	uint64_t h = 0xcbf29ce484222325ull;
	for (int i = 0; i < 6; i++) h = (h ^ uint8_t(v >> (8 * i))) * 0x100000001b3ull;
	return uint16_t(h ^ h >> 16 ^ h >> 32);
}
bool v4_lan(const std::string &a, uint32_t &ip, uint16_t &port)
{
	unsigned b[4], p;
	if (sscanf(a.c_str(), "%u.%u.%u.%u:%u", &b[0], &b[1], &b[2], &b[3], &p) != 5 || p == 0 || p > 65535) return false;
	for (unsigned x : b) if (x > 255) return false;
	if (!(b[0] == 10 || (b[0] == 172 && b[1] >= 16 && b[1] <= 31) || (b[0] == 192 && b[1] == 168))) return false;
	ip = b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3], port = uint16_t(p);
	return true;
}
} // namespace

std::string RoomLink::lan_hint_of(const std::string &lan, const std::string &pub)
{
	uint32_t ip;
	uint16_t port;
	if (pub.empty() || !v4_lan(lan, ip, port)) return "";
	const uint64_t body = uint64_t(ip) << 16 | port;
	const uint64_t v = (body << 16 | lan_check(body)) ^ lan_key(pub);
	char b[80];
	snprintf(b, sizeof b, "[2001:db8:5646:%x:%x:%x:%x:1]:7", unsigned(v >> 48 & 0xFFFF), unsigned(v >> 32 & 0xFFFF), unsigned(v >> 16 & 0xFFFF), unsigned(v & 0xFFFF));
	return b;
}

std::string RoomLink::lan_of_hint(const std::string &h, const std::string &pub)
{
	unsigned g[4];
	if (pub.empty() || sscanf(h.c_str(), "[2001:db8:5646:%x:%x:%x:%x:1]:7", &g[0], &g[1], &g[2], &g[3]) != 4) return "";
	for (unsigned x : g) if (x > 0xFFFF) return "";
	const uint64_t v = (uint64_t(g[0]) << 48 | uint64_t(g[1]) << 32 | uint64_t(g[2]) << 16 | g[3]) ^ lan_key(pub);
	const uint64_t body = v >> 16;
	if (lan_check(body) != uint16_t(v)) return "";   // (another network's: not ours to read)
	const uint32_t ip = uint32_t(body >> 16);
	const std::string a = std::to_string(ip >> 24) + "." + std::to_string(ip >> 16 & 255) + "." + std::to_string(ip >> 8 & 255) + "." +
	                      std::to_string(ip & 255) + ":" + std::to_string(body & 0xFFFF);
	uint32_t i2;
	uint16_t p2;
	return v4_lan(a, i2, p2) ? a : "";
}

std::string RoomLink::lan_hint() const
{
	if (m->relay_only || m->pub.empty()) return "";
	const std::string lan = lan_address();
	return lan.empty() ? "" : lan_hint_of(lan + ":" + std::to_string(local_port()), m->pub);
}

std::string RoomLink::relay_address() const { return m->turn == Impl::READY ? m->relay : ""; }
bool RoomLink::relay_lost() const { return m->relay_lost; }
std::string RoomLink::public_address() const { return m->pub; }

void RoomLink::set_peer(const std::vector<std::string> &cands, const std::string &relay, bool host)
{
	m->peer.clear();
	std::vector<std::string> all;   // (a same-network hint read first, if it's this network's: its address tried first)
	for (const std::string &given : cands)
		if (const std::string lan = lan_of_hint(given, m->pub); !lan.empty()) all.push_back(lan);
	for (const std::string &given : cands)
		if (given.rfind("[2001:db8:5646:", 0) != 0) all.push_back(given);   // (a hint's never an address itself)
	for (const std::string &given : all) {
		sockaddr_storage ss;
		socklen_t len;
		const std::string a = canon(given);
		if (m->peer.size() < 8 && !a.empty() && player_address(a, m->loopback_ok) && sockaddr_of(a, m->v6, ss, len) && std::find(m->peer.begin(), m->peer.end(), a) == m->peer.end())
			m->peer.push_back(a);
	}
	sockaddr_storage ss;
	socklen_t len;
	m->peer_relay.clear();
	const std::string relay_c = canon(relay);
	if (!relay_c.empty() && player_address(relay_c, m->loopback_ok) && sockaddr_of(relay_c, m->v6, ss, len) &&
	    std::find(m->peer.begin(), m->peer.end(), relay_c) == m->peer.end()) { m->peer.push_back(relay_c); m->peer_relay = relay_c; }
	m->host = host;
	m->have_peer = !m->peer.empty();
	m->is_locked = false;
	m->have_last = false;
	m->learned = 0;
	m->perm_dirty = true;
	m->punch_until = now_ms() + 30000;
	m->punch_next = 0;
	// (each opponent's counts its own: a Rooms 2 member keeps one link for hours, seat after seat, and the last seat's
	// addresses and a refusal from it grew the log's lines and set the local network's note for every later match)
	m->counts.clear();
	m->strangers = 0;
	m->stranger_from.clear();
	bool direct = false;   // (the guest's own addresses given, not only its relay's)
	for (const std::string &a : m->peer) direct = direct || a != m->peer_relay;
	m->direct_until = host && direct && !m->relay_only ? now_ms() + DIRECT_WAIT_MS : 0;
	tick();
}

void RoomLink::clear_peer()
{
	m->peer.clear();
	m->have_peer = m->is_locked = m->have_last = false;
}

void RoomLink::tick() { m->tick(); }

void RoomLink::send(const uint8_t *p, size_t n)
{
	if (m->is_locked) m->send_way(m->way, p, n);
	else if (m->host) { if (m->have_last) m->send_way(m->last, p, n); }
	else
		for (const Impl::Way &w : m->ways()) m->send_way(w, p, n);   // (a guest's hello: every way at once)
}

bool RoomLink::recv(std::vector<uint8_t> &out)
{
	if (m->s == NO_SOCKET) return false;
	m->tick();
	for (int skipped = 0; skipped < 256; skipped++) {
		uint8_t buf[2048];
		sockaddr_storage from{};
		socklen_t from_len = sizeof from;
		const auto n = recvfrom(m->s, reinterpret_cast<char *>(buf), sizeof buf, 0, reinterpret_cast<sockaddr *>(&from), &from_len);
		if (n < 0) {
#ifdef _WIN32
			const int e = WSAGetLastError();
			if (e == WSAEMSGSIZE || e == WSAECONNRESET) continue;
#else
			if (errno == ECONNREFUSED || errno == EINTR) continue;
#endif
			m->fall_back_if_quiet();   // (all that waited is read)
			return false;
		}
		const std::string who = text_of(from);
		const uint8_t *data = buf;
		size_t len = size_t(n);
		Impl::Way came{ who, false };
		if (stun::Message::is_stun(buf, len)) {
			stun::Message r;
			if (!stun::Message::decode(buf, len, r)) continue;
			if (who == m->stun_server && r.type == stun::BINDING_OK && m->pending.erase(tid_key(r.tid))) {
				stun::Address a;
				if (r.get_address(stun::A_XOR_MAPPED, a) || r.get_address(stun::A_MAPPED, a)) m->pub = canon(a.text());
				m->stun_done = true;
				continue;
			}
			if (who != m->turn_server) continue;
			if (m->deaf_at > 0 && now_ms() >= m->deaf_at) continue;
			if (r.type != stun::DATA_IND) { m->turn_reply(r); continue; }
			m->relay_alive_at = now_ms();
			m->refresh_unanswered = 0;
			// a datagram through the relay: from whom, and what
			stun::Address peer;
			const std::vector<uint8_t> *d = r.get(stun::A_DATA);
			if (!d || !r.get_address(stun::A_PEER, peer) || d->size() > sizeof buf) continue;
			memcpy(buf, d->data(), d->size());
			len = d->size();
			came = { canon(peer.text()), true };
		}
		if (len >= 4 && memcmp(data, "VFN", 3) == 0 && m->peer_ip(came.to)) {
			Impl::Count &c = m->counts[(came.relay ? "r " : "d ") + came.to];
			if (data[3] == 'Q') c.knocks++;
			else c.got++;
			m->learn(came);
		} else {
			m->strangers++;
			if (m->stranger_from.size() < 3 && std::find(m->stranger_from.begin(), m->stranger_from.end(), came.to) == m->stranger_from.end())
				m->stranger_from.push_back((came.relay ? "relayed " : "") + came.to);
		}
		if (m->relay_only && !came.relay) continue;   // (only the relay's way: anything straight to this socket, dropped)
		if (len < 4 || memcmp(data, "VFN", 3) != 0) continue;
		if (data[3] == 'Q') continue;   // (a knock: it made the hole, nothing more)
		if (data[3] == 'U' || data[3] == 'A') {   // (a direct way's probe, or the answer to this side's)
			if (len != 16 || !m->is_locked || m->relay_only || !m->own_address(came)) continue;
			if (data[3] == 'U') {
				uint8_t answer[16];
				memcpy(answer, data, 16);
				answer[3] = 'A';
				m->send_counted(came.to, answer, sizeof answer);
				if (std::find(m->answered.begin(), m->answered.end(), came.to) == m->answered.end() && m->answered.size() < 8) m->answered.push_back(came.to);
			} else if (m->relayish(m->way) && m->fell_back_after < 0 && now_ms() < m->upgrade_until && memcmp(data + 4, m->probe_id, 12) == 0) {
				// (only while this side is still asking: a late or repeated answer after falling back to the relay would
				// move it direct again with no fall-back left)
				m->prev = m->way, m->have_prev = true;
				m->way = came;
				m->upgrade_until = 0;
				m->upgraded_after = now_ms() - m->locked_at;
				m->got_way_at = now_ms();
			}
			continue;
		}
		if (data[3] != 'P') continue;
		if (m->is_locked) {
			// (the way, the one before it, or the other side's own address once it's moved there)
			const bool moved_here = !m->relay_only && m->own_address(came) && std::find(m->answered.begin(), m->answered.end(), came.to) != m->answered.end();
			if (!(came == m->way) && !(m->have_prev && came == m->prev) && !moved_here) continue;
			if (!m->relayish(came)) m->got_way_at = now_ms();   // (heard straight from them, at any of their own addresses: the direct way works)
		} else if (m->host) {
			const bool relayed = came.relay || (!m->peer_relay.empty() && came.to == m->peer_relay);
			if (relayed && now_ms() < m->direct_until) continue;   // (a direct way's hello waited for a while first)
			m->last = came;   // (the session locks onto it if its hello is good)
			m->have_last = true;
		} else {
			// (the session locks onto it once it's the host's welcome, with this game's token: an address alone
			// isn't enough, a relay's being shared by everyone on it)
			if (!m->peer_ip(came.to)) continue;
			m->last = came;
			m->have_last = true;
		}
		out.assign(data, data + len);
		return true;
	}
	return false;
}

void RoomLink::lock()
{
	if (m->is_locked || !m->have_last) return;
	m->way = m->last;
	m->is_locked = true;
	m->locked_at = now_ms();
	m->have_prev = false;
	m->answered.clear();
	m->upgraded_after = -1;
	m->fell_back_after = -1;
	m->upgrade_until = 0;
	if (!m->relay_only && m->relayish(m->way))   // (by a relay: its own addresses tried for 10 s)
		for (const std::string &a : m->peer)
			if (a != m->peer_relay) {
				stun::random_tid(m->probe_id);
				m->upgrade_until = m->locked_at + 10000;
				m->upgrade_next = 0;
				break;
			}
}

bool RoomLink::locked() const { return m->is_locked; }
bool RoomLink::via_relay() const { return m->is_locked && (m->way.relay || (!m->peer_relay.empty() && m->way.to == m->peer_relay)); }

std::string RoomLink::report(const std::function<std::string(const std::string &)> &mask) const
{
	std::string out = "relay " + std::string(m->turn == Impl::READY ? "ready" : m->turn == Impl::FAILED ? "failed" : m->turn == Impl::ASKING ? "still asking" : "none");
	if (m->turn == Impl::READY) {   // (how alive: a relay "ready" and silent was all a log could say)
		char b[96];
		snprintf(b, sizeof b, " (kept %d time(s), heard %.0f s ago)", m->refresh_oks, (now_ms() - m->relay_alive_at) / 1000);
		out += b;
	}
	if (m->upgraded_after >= 0) {
		char b[64];
		snprintf(b, sizeof b, " after %.1f s", m->upgraded_after / 1000);
		out += "; moved from the relay to " + mask(m->fell_back_after >= 0 ? m->prev.to : m->way.to) + b;
	}
	if (m->fell_back_after >= 0) {
		char b[64];
		snprintf(b, sizeof b, " after %.1f s", m->fell_back_after / 1000);
		out += "; the direct way went quiet: back on the relay" + std::string(b);
	}
	for (const Impl::Said &w : m->said) out += "; " + w.text + (w.addr.empty() ? "" : mask(w.addr)) + w.after;
	for (const auto &[k, c] : m->counts) {
		out += "; " + std::string(k[0] == 'r' ? "through this side's relay to " : "to ") + mask(k.substr(2)) + ": sent " + std::to_string(c.sent);
		if (c.failed) out += " (" + std::to_string(c.failed) + " failed, error " + std::to_string(c.error) + ")";
		out += ", got " + std::to_string(c.got) + " and " + std::to_string(c.knocks) + " knocks";
	}
	// (what came in on ways this side doesn't send by: the other side's relay to this side's own address)
	if (m->strangers) {
		out += "; " + std::to_string(m->strangers) + " from no one expected (";
		for (size_t i = 0; i < m->stranger_from.size(); i++) out += (i ? ", " : "") + mask(m->stranger_from[i]);
		out += ")";
	}
	return out;
}

bool RoomLink::local_blocked() const
{
#ifdef __APPLE__   // (macOS's Local Network permission, off: sends to the network's addresses refused, "no route to host")
	for (const auto &[k, c] : m->counts)
		if (k[0] == 'd' && private_address(k.substr(2)) && c.failed && c.error == EHOSTUNREACH) return true;
#endif
	return false;
}

std::string RoomLink::way() const
{
	if (!m->is_locked) return "no way yet";
	return std::string(m->way.relay ? "through this side's relay to " : "to ") + m->way.to;
}

uint16_t RoomLink::local_port() const
{
	sockaddr_storage a{};
	socklen_t n = sizeof a;
	if (m->s == NO_SOCKET || getsockname(m->s, reinterpret_cast<sockaddr *>(&a), &n) != 0) return 0;
	return ntohs(a.ss_family == AF_INET6 ? reinterpret_cast<sockaddr_in6 *>(&a)->sin6_port : reinterpret_cast<sockaddr_in *>(&a)->sin_port);
}

} // namespace vfnet
