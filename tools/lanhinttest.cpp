// lanhinttest: Quick Match's same-network hint (src/net/room_link.h, RoomLink::lan_hint_of/lan_of_hint): this side's
// LAN address scrambled with its public address, read back only with the same public address. No network, no ROM.
#include "../src/net/room_link.h"
#include <cstdio>
#include <cstdint>
#include <string>

static int fails = 0;
static void check(bool ok, const char *what)
{
	if (!ok) { printf("FAIL: %s\n", what); fails++; }
}

int main()
{
	using vfnet::RoomLink;
	const std::string lan = "192.168.1.23:51234", pub = "203.0.113.7:40000";
	const std::string h = RoomLink::lan_hint_of(lan, pub);
	check(h.rfind("[2001:db8:5646:", 0) == 0 && h.size() > 6 && h.compare(h.size() - 5, 5, ":1]:7") == 0, "the hint is a 2001:db8:5646:: address, port 7");
	check(RoomLink::lan_of_hint(h, pub) == lan, "round trip with the same public address");
	check(RoomLink::lan_of_hint(h, "203.0.113.7:1") == lan, "the public port doesn't matter (each game's own)");
	check(RoomLink::lan_of_hint(h, "203.0.113.8:40000").empty(), "another public address doesn't read it");
	check(RoomLink::lan_of_hint(h, "").empty(), "no public address: nothing read");
	check(RoomLink::lan_of_hint("203.0.113.7:40000", pub).empty(), "an ordinary address isn't a hint");
	check(RoomLink::lan_hint_of("203.0.113.9:4000", pub).empty(), "a public address isn't hinted");
	check(RoomLink::lan_hint_of(lan, "").empty(), "no public address: no hint");
	for (const char *a : {"10.0.0.1:1", "172.16.0.9:65535", "172.31.255.255:7000", "192.168.0.2:3000"})
		check(RoomLink::lan_of_hint(RoomLink::lan_hint_of(a, pub), pub) == a, a);
	// (VF4 Recomp's scheme, "vf-lan-v1": this exact hint, so every game reads every other's)
	check(h == "[2001:db8:5646:918b:767b:74d6:548c:1]:7", "the same hint as VF4 Recomp's");

	// Other networks: none reads this one's hint as an address (the 16-bit check: about 1 in 65536 might, and then
	// only as a private address, tried first and dropped if no answer)
	int false_reads = 0;
	const int N = 200000;
	uint32_t x = 12345;
	for (int i = 0; i < N; i++) {
		x = x * 1664525u + 1013904223u;
		const std::string other = std::to_string(x >> 24) + "." + std::to_string(x >> 16 & 255) + "." + std::to_string(x >> 8 & 255) + "." + std::to_string(x & 255) + ":1000";
		if (other.compare(0, other.find(':'), "203.0.113.7") == 0) continue;
		if (!RoomLink::lan_of_hint(h, other).empty()) false_reads++;
	}
	printf("lanhinttest: %d of %d other networks read the hint\n", false_reads, N);
	check(false_reads <= 10, "other networks' false reads (expected ~0)");
	if (fails) return 1;
	printf("lanhinttest: all passed\n");
	return 0;
}
