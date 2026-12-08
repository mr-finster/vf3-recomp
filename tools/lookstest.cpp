// lookstest: Game > Customize's share codes and looks.ini (src/host/looks.h), no ROM: round trips (look to code to look
// and code to look to code, the online form too), typos caught (every one-letter change and neighbour swap of many
// codes), codes of the other games refused (VF4's, its own layout and check seed 0x2F3; and VF1's or VF2's, the
// family's layout checked with their seeds 0x1F1, 0x2F2: the check below written from the spec, not looks.cpp's),
// the longest look within the online extra, looks.ini saved and read back. Exits 1 on any failure.
#include "../src/host/looks.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

using namespace fighter_look;

namespace {
int failures = 0;
void expect(bool ok, const char *what, const std::string &detail = "")
{
	if (ok) return;
	failures++;
	printf("FAILED: %s %s\n", what, detail.c_str());
}

const char *const DIGITS = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

// a random look (any field), normalised as the screen keeps them (for its fighter)
Look random_look(std::mt19937 &r, int how, int fighter)
{
	Look l;
	auto num = [&]() { return int8_t(r() % unsigned(VF3.n)); };
	auto costume = [&]() { return int8_t(r() % unsigned(COSTUMES)); };
	auto maybe = [&](int in) { return int(r() % unsigned(in)) == 0; };
	const int odds = how == 0 ? 3 : how == 1 ? 2 : 1;   // (0 a few fields, 2 everything)
	if (maybe(odds)) l.outfit = int8_t(r() % 2);
	if (maybe(odds)) l.head = costume();
	if (maybe(odds)) l.upper = costume();
	if (maybe(odds)) l.lower = costume();
	if (maybe(odds)) l.moves = num();
	if (maybe(odds)) l.voice = num();
	if (maybe(odds)) l.clothes = maybe(2) ? looks::clothes_chips()[r() % 16] : rgb15(r() & 0xffffff);
	if (maybe(odds)) l.skin = maybe(2) ? looks::skin_chips()[r() % 16] : rgb15(r() & 0xffffff);
	if (maybe(odds)) l.hair = maybe(2) ? looks::hair_chips()[r() % 16] : rgb15(r() & 0xffffff);
	return looks::normalise(fighter, l);
}

// The longest look a code can hold: every part another's, another's moves and voice, every colour its own RGB
Look longest(int fighter)
{
	Look l;
	l.outfit = 1; l.head = 19; l.upper = 25; l.lower = 17;
	l.moves = int8_t((fighter + 1) % 9); l.voice = int8_t((fighter + 2) % 13);
	l.clothes = rgb15(0x13a5e7); l.skin = rgb15(0x8a5031); l.hair = rgb15(0x5d2b91);
	return looks::normalise(fighter, l);
}

// The family's check (docs/CUSTOMIZE-FAMILY.md, VF4's CUSTOMIZE-SPEC.md section 6), from the spec: h = seed ^ fighter *
// 0x9E37; for each 5 bits of the look before the check, the last first: h = (h * 31 + those 5 bits + 7) & 0xFFFFF;
// check = (h ^ h >> 10) & 0x3FF. A code's letters with its check made again with another game's seed
std::string reseeded(const std::string &code, unsigned seed, int fighter)
{
	std::string body;
	for (char c : code.substr(3)) if (c != '-') body += c;
	std::vector<int> v;
	for (char c : body) v.push_back(int(strchr(DIGITS, c) - DIGITS));
	// the bits before the check: all the letters but the last two, then the top 0 bits of those two (10 bits: exactly
	// the last two letters)
	uint32_t h = seed ^ uint32_t(fighter) * 0x9E37u;
	for (size_t i = v.size() - 2; i-- > 0;) h = (h * 31 + uint32_t(v[i]) + 7) & 0xFFFFF;
	const uint32_t check = (h ^ h >> 10) & 0x3FF;
	v[v.size() - 2] = int(check >> 5);
	v[v.size() - 1] = int(check & 31);
	std::string out = code.substr(0, 2);
	for (size_t i = 0; i < v.size(); i++) { if (i % 4 == 0) out += "-"; out += DIGITS[v[i]]; }
	return out;
}

// VF4's own code (vf4-recomp-private src/host/looks.cpp, version 1): version 1, 4 items of 7 bits, 4 colours of 4, hair
// 2, eyes 2, its 10-bit check seeded 0x2F3; tags AK SR LA SH JE PA JA KA LI WO AO LE VA DU GO BR
std::string vf4_code(int fighter, const uint8_t item[4], const uint8_t colour[4], int hair, int eye)
{
	static const char *const TAGS[16] = { "AK", "SR", "LA", "SH", "JE", "PA", "JA", "KA", "LI", "WO", "AO", "LE", "VA", "DU", "GO", "BR" };
	unsigned __int128 v = 1;
	for (int i = 0; i < 4; i++) v = v << 7 | (item[i] & 127);
	for (int i = 0; i < 4; i++) v = v << 4 | (colour[i] & 15);
	v = v << 2 | unsigned(hair & 3);
	v = v << 2 | unsigned(eye & 3);
	uint32_t h = 0x2F3u ^ uint32_t(fighter) * 0x9E37u;
	for (int i = 0; i < 50; i += 5) h = (h * 31 + uint32_t(v >> i & 31) + 7) & 0xFFFFF;
	const unsigned __int128 all = v << 10 | ((h ^ h >> 10) & 0x3FF);
	std::string body;
	for (int i = 11; i >= 0; i--) body += DIGITS[int(all >> (5 * i) & 31)];
	std::string code = TAGS[fighter];
	for (size_t i = 0; i < body.size(); i += 4) code += "-" + body.substr(i, 4);
	return code;
}
} // namespace

int main()
{
	std::mt19937 r(2026);
	// ---- examples: lengths ----
	struct ex { const char *what; int fighter; Look look; };
	std::vector<ex> examples;
	{
		Look a; examples.push_back({ "as made (Akira)", 0, a });
		Look b; b.moves = 12; examples.push_back({ "Akira with Taka-Arashi's moves", 0, b });
		Look c = b; c.outfit = 1; examples.push_back({ "... in his second outfit", 0, c });
		Look d = c; d.clothes = looks::clothes_chips()[3]; d.skin = looks::skin_chips()[2]; d.hair = looks::hair_chips()[9]; examples.push_back({ "... in chips' colours", 0, d });
		Look e = d; e.head = 6; examples.push_back({ "... Pai's head", 0, e });
		examples.push_back({ "the longest", 0, longest(0) });
	}
	for (const ex &e : examples) {
		const std::string c = looks::share_code(e.fighter, e.look), o = looks::online_code(e.fighter, e.look);
		int f = -1; Look back;
		const bool ok = looks::read_code(c, f, back) && f == e.fighter && back == looks::normalise(e.fighter, e.look);
		size_t letters = 0;
		for (char ch : c) letters += ch != '-';
		printf("%-34s %-28s %2zu letters; online %2zu: %s\n", e.what, c.c_str(), letters - 2, o.size(), ok ? "round trip ok" : "ROUND TRIP FAILED");
		expect(ok, "example round trip", e.what);
	}
	// ---- round trips ----
	int trips = 0;
	for (int i = 0; i < 30000; i++) {
		const int fighter = int(r() % unsigned(VF3.n));
		const Look l = random_look(r, i % 3, fighter);
		const std::string c = looks::share_code(fighter, l);
		int f = -1; Look back;
		const bool ok = looks::read_code(c, f, back) && f == fighter && back == l && looks::share_code(f, back) == c;
		expect(ok, "round trip", c);
		// the same in lower case, without dashes, with I L O typed for 1 1 0
		std::string typed;
		for (char ch : c) if (ch != '-') typed += char(tolower(uint8_t(ch)));
		for (size_t k = 2; k < typed.size(); k++) { if (typed[k] == '1') typed[k] = (k & 1) ? 'l' : 'i'; else if (typed[k] == '0') typed[k] = 'o'; }
		expect(looks::read_code(typed, f, back) && back == l, "read as typed", typed);
		const std::string o = looks::online_code(fighter, l);
		if (!l.made()) {
			expect(o.size() <= looks::MAX_ONLINE && o[0] == 'C', "online code's length", o);
			expect(looks::read_online_code(o, f, back) && f == fighter && back == l, "online round trip", o);
		} else expect(o.empty(), "a look as made sends nothing", o);
		trips++;
	}
	printf("round trips: %d looks (share code, typed in lower case with I L O, online form)\n", trips);
	// ---- the longest fits the online extra ----
	{
		const std::string o = looks::online_code(10, longest(10));
		printf("the longest look online: %s (%zu of %zu)\n", o.c_str(), o.size(), looks::MAX_ONLINE);
		expect(o.size() <= 32, "the longest look within the online extra (C and at most 31 letters)", o);
		// (what goes online: the look's form, "C" for none; a release's extras and C= forms aren't one)
		int f = -2;
		Look back;
		expect(looks::online_extra(3, Look{}) == "C" && looks::read_online_extra("C", f, back) && f == -1 && back.made(), "no look online: C", "C");
		expect(looks::online_extra(10, longest(10)) == o && looks::read_online_extra(o, f, back) && f == 10 && back == longest(10), "the longest online and back", o);
		for (const char *x : { "", "R", "S12", "C=R", "C=S12", "X", "c" }) expect(!looks::read_online_extra(x, f, back), "not a look's online form", x);
		// (the online fighter: the one set if it wears a look, else the first wearing one, else none)
		looks::Profile p;
		expect(p.online_fighter() == -1, "no look worn: no online fighter", "");
		p.worn(6) = longest(6);
		p.worn(2) = longest(2);
		expect(p.online_fighter() == 2, "the first wearing one", "");
		p.online = 6;
		expect(p.online_fighter() == 6, "the one chosen", "");
		p.online = 4;
		expect(p.online_fighter() == 2, "the one chosen wears none: the first", "");
		printf("online: \"C\" for none, the longest's form read back, a release's extras refused, the online fighter\n");
	}
	// ---- typos ----
	long caught = 0, total = 0;
	for (int i = 0; i < 4000; i++) {
		const int fighter = int(r() % unsigned(VF3.n));
		const Look l = random_look(r, i % 3, fighter);
		const std::string c = looks::share_code(fighter, l);
		std::string body;
		for (char ch : c.substr(3)) if (ch != '-') body += ch;
		for (size_t k = 0; k < body.size(); k++) {
			for (int d = 0; d < 32; d++) {   // (every letter changed to every other)
				if (DIGITS[d] == body[k]) continue;
				std::string t = body;
				t[k] = DIGITS[d];
				int f; Look back;
				caught += !looks::read_code(c.substr(0, 2) + t, f, back);
				total++;
			}
			if (k + 1 < body.size() && body[k] != body[k + 1]) {   // (neighbours swapped)
				std::string t = body;
				std::swap(t[k], t[k + 1]);
				int f; Look back;
				caught += !looks::read_code(c.substr(0, 2) + t, f, back);
				total++;
			}
		}
	}
	printf("typos caught: %ld of %ld (%.3f%%)\n", caught, total, 100.0 * double(caught) / double(total));
	expect(double(caught) / double(total) > 0.998, "typos caught (a 10-bit check: about 1 in 1024 slips through)");
	// ---- another fighter's tag, other games' codes ----
	long wrong_tag = 0, wrong_total = 0, vf1 = 0, vf2 = 0, others = 0;
	for (int i = 0; i < 6000; i++) {
		const int fighter = int(r() % unsigned(VF3.n));
		const Look l = random_look(r, i % 3, fighter);
		const std::string c = looks::share_code(fighter, l);
		int f; Look back;
		const int to = (fighter + 1 + int(r() % unsigned(VF3.n - 1))) % VF3.n;
		wrong_tag += !looks::read_code(VF3.cast[to].tag + c.substr(2), f, back);
		wrong_total++;
		vf1 += !looks::read_code(reseeded(c, 0x1F1, fighter), f, back);
		vf2 += !looks::read_code(reseeded(c, 0x2F2, fighter), f, back);
		others++;
		// (the spec's check gives back VF3's own code with VF3's seed: the reseeding is right)
		if (i < 200) expect(reseeded(c, 0x3F3, fighter) == c, "the spec's check is the code's", c);
	}
	printf("a code under another fighter's tag refused: %ld of %ld\n", wrong_tag, wrong_total);
	printf("the same looks' codes checked with VF1's seed refused: %ld of %ld; VF2's: %ld of %ld\n", vf1, others, vf2, others);
	expect(double(wrong_tag) / double(wrong_total) > 0.995 && double(vf1) / double(others) > 0.995 && double(vf2) / double(others) > 0.995,
	       "codes for another fighter or game refused (all but the check's chance)");
	long vf4 = 0, vf4_total = 0;
	for (int fighter = 0; fighter < 16; fighter++)
		for (int k = 0; k < 400; k++) {
			uint8_t item[4], colour[4];
			for (int j = 0; j < 4; j++) { item[j] = uint8_t(r() % 128); colour[j] = uint8_t(r() % 16); }
			const std::string c = vf4_code(fighter, item, colour, int(r() % 3), int(r() % 4));
			int f; Look back;
			vf4 += !looks::read_code(c, f, back);
			vf4_total++;
		}
	printf("VF4's codes refused: %ld of %ld\n", vf4, vf4_total);
	expect(vf4 == vf4_total, "every VF4 code refused");
	// (named examples: always refused)
	{
		int f; Look back;
		const uint8_t item[4] = { 3, 0, 12, 0 }, colour[4] = { 4, 0, 0, 9 };
		const std::string c = vf4_code(1, item, colour, 1, 2);
		expect(!looks::read_code(c, f, back), "VF4's Sarah code refused", c);
		expect(!looks::read_code("SR-4K7Q-9M2P-X3D0", f, back), "VF4's spec example refused");
		Look l; l.moves = 6;
		const std::string mine = looks::share_code(7, l);
		expect(!looks::read_code(reseeded(mine, 0x1F1, 7), f, back), "a VF1-seeded code refused", reseeded(mine, 0x1F1, 7));
		expect(!looks::read_code(reseeded(mine, 0x2F2, 7), f, back), "a VF2-seeded code refused", reseeded(mine, 0x2F2, 7));
		expect(!looks::read_code(reseeded(mine, 0x2F3, 7), f, back), "a VF4-seeded code refused", reseeded(mine, 0x2F3, 7));
		expect(!looks::read_online_code("R", f, back) && !looks::read_online_code("S12", f, back) && !looks::read_online_code("C", f, back) &&
		       !looks::read_online_code(std::string("C") + std::string(32, '0'), f, back), "other extras refused");
	}
	// ---- looks.ini ----
	{
		const std::string path = (std::filesystem::temp_directory_path() / "lookstest-looks.ini").string();
		looks::Book b;
		b.player = { 2, 1 };
		b.profiles[2].name = "PLAYER1";
		for (int i = 0; i < 40; i++) {
			const int p = int(r() % looks::PROFILES), fi = int(r() % looks::FIGHTERS), si = int(r() % looks::SLOTS);
			b.profiles[size_t(p)].slots[size_t(fi)][size_t(si)] = { i % 2 ? "LOOK " + std::to_string(i) : "", random_look(r, i % 3, fi) };
			b.profiles[size_t(p)].active[size_t(fi)] = uint8_t(si);
		}
		expect(b.save(path), "looks.ini saved");
		// (a second save over the first, changed: read back as the second; the first build's std::rename left every
		// save after the first in looks.ini.new on Windows)
		looks::Book b1 = b;
		b1.profiles[0].name = "FIRST";
		expect(b1.save(path), "looks.ini saved (first of two)");
		looks::Book c1;
		expect(c1.load(path) && c1.profiles[0].name == "FIRST", "looks.ini read back after the first save");
		expect(b.save(path), "looks.ini saved over it (second of two)");
		expect(!std::filesystem::exists(path + ".new"), "no looks.ini.new left behind");
		looks::Book c;
		expect(c.load(path), "looks.ini read");
		bool same = c.player == b.player;
		for (int p = 0; p < looks::PROFILES; p++) {
			same = same && c.profiles[size_t(p)].name == b.profiles[size_t(p)].name && c.profiles[size_t(p)].active == b.profiles[size_t(p)].active;
			for (int fi = 0; fi < looks::FIGHTERS; fi++)
				for (int si = 0; si < looks::SLOTS; si++) same = same && c.profiles[size_t(p)].slots[size_t(fi)][size_t(si)] == b.profiles[size_t(p)].slots[size_t(fi)][size_t(si)];
		}
		expect(same, "looks.ini round trip");
		expect(c.worn_by(0)[3] == b.profiles[2].worn(3), "player 1's looks from their profile");
		looks::Book none;
		expect(!none.any() && !none.load(path + ".none"), "no looks.ini: nothing worn");
		std::filesystem::remove(path);
		expect(!b.save(std::filesystem::temp_directory_path().string() + "/no-such-folder/looks.ini"), "a save that can't be written says so");
		printf("looks.ini: saved twice and read back each time (4 profiles, 40 looks); a failed save reported\n");
	}
	// ---- the online look picked when none's chosen: the first whose look shows, not one of the moves alone ----
	{
		looks::Profile p;
		expect(p.online_fighter() == -1, "no look: none online");
		p.worn(1).moves = 5;
		expect(p.online_fighter() == 1, "the moves alone: still sent when nothing shows");
		p.worn(4).skin = fighter_look::rgb15(0x804020);
		expect(p.online_fighter() == 4, "a look that shows before one of the moves alone");
		p.worn(2).voice = 7;
		expect(p.online_fighter() == 2, "a voice shows");
		p.online = 1;
		expect(p.online_fighter() == 1, "the one chosen kept");
		printf("online look: the first fighter whose look shows, the moves alone only if none does, a chosen one kept\n");
	}
	printf(failures ? "lookstest: %d FAILED\n" : "lookstest: all passed\n", failures);
	return failures ? 1 : 0;
}
