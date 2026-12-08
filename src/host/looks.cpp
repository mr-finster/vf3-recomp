// Game > Customize's saved looks and share codes (looks.h), VF2 Recomp's with VF3's look
#include "looks.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace looks {

using namespace fighter_look;

Book::Book()
{
	for (int p = 0; p < PROFILES; p++) profiles[size_t(p)].name = "PLAYER " + std::to_string(p + 1);
}

namespace {
std::string trim(const std::string &s)
{
	const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
	return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}
} // namespace

bool Book::load(const std::string &path)
{
	FILE *f = fopen(path.c_str(), "r");
	if (!f) return false;
	char line[512];
	int at = -1;   // (the profile being read)
	while (fgets(line, sizeof line, f))
	{
		const std::string l = line;
		const size_t eq = l.find('=');
		if (eq == std::string::npos || l[0] == '#') continue;
		const std::string k = trim(l.substr(0, eq)), v = trim(l.substr(eq + 1));
		if (k == "player1" || k == "player2") player[k == "player2"] = std::clamp(atoi(v.c_str()), 0, PROFILES - 1);
		else if (k == "profile") { if (++at < PROFILES) profiles[size_t(at)].name = v.substr(0, MAX_NAME); }
		else if (at < 0 || at >= PROFILES) continue;
		else if (k == "online") profiles[size_t(at)].online = std::clamp(atoi(v.c_str()), -1, FIGHTERS - 1);
		else if (k == "random") profiles[size_t(at)].random_lock = uint8_t(std::clamp(atoi(v.c_str()), 0, 2));
		else if (k == "active")
		{
			const char *q = v.c_str();
			for (int i = 0; i < FIGHTERS; i++)
			{
				char *e;
				const long n = strtol(q, &e, 10);
				if (e == q) break;
				profiles[size_t(at)].active[size_t(i)] = uint8_t(std::clamp<long>(n, 0, SLOTS - 1));
				q = e;
			}
		}
		else if (k == "slot")   // fighter, slot, the look's share code, then its name
		{
			int fi = -1, si = -1, n = 0;
			char code[64] = {};
			if (sscanf(v.c_str(), "%d %d %63s %n", &fi, &si, code, &n) < 3 || fi < 0 || fi >= FIGHTERS || si < 0 || si >= SLOTS) continue;
			int cf = -1;
			Look lk;
			if (!read_code(code, cf, lk) || cf != fi) continue;
			Slot &s = profiles[size_t(at)].slots[size_t(fi)][size_t(si)];
			s.look = lk;
			s.name = n > 0 ? trim(v.substr(size_t(n))).substr(0, MAX_NAME) : std::string();
		}
	}
	fclose(f);
	return true;
}

bool Book::save(const std::string &path) const
{
	// written beside the old file, every write checked, flushed to the disk, then swapped in over it (std::filesystem's
	// rename replaces the old on Windows too, where std::rename fails when it's there): a failure keeps the old file
	const std::string tmp = path + ".new";
	FILE *f = fopen(tmp.c_str(), "w");
	if (!f) return false;
	fprintf(f, "# Game > Customize's looks: each profile, the look worn by each fighter (active: Akira, Jacky, Sarah, Kage, Lau,\n");
	fprintf(f, "# Jeffry, Pai, Wolf, Shun, Dural, Lion, Aoi, Taka-Arashi), and its looks (slot = fighter, slot, the look's share code, its name;\n");
	fprintf(f, "# online = the fighter whose look goes online)\n");
	fprintf(f, "player1 = %d\nplayer2 = %d\n", player[0], player[1]);
	for (const Profile &p : profiles)
	{
		fprintf(f, "\nprofile = %s\nactive =", p.name.c_str());
		for (uint8_t a : p.active) fprintf(f, " %d", a);
		fprintf(f, "\n");
		if (p.online >= 0) fprintf(f, "online = %d\n", p.online);
		if (p.random_lock) fprintf(f, "random = %d\n", p.random_lock);
		for (int fi = 0; fi < FIGHTERS; fi++)
			for (int si = 0; si < SLOTS; si++)
				if (const Slot &s = p.slots[size_t(fi)][size_t(si)]; !(s == Slot{}))
					fprintf(f, "slot = %d %d %s%s%s\n", fi, si, share_code(fi, s.look).c_str(), s.name.empty() ? "" : " ", s.name.c_str());
	}
	bool ok = !ferror(f) && fflush(f) == 0;
#ifdef _WIN32
	ok = ok && _commit(_fileno(f)) == 0;
#else
	ok = ok && fsync(fileno(f)) == 0;
#endif
	std::error_code ec;
	if (fclose(f) != 0 || !ok) { std::filesystem::remove(tmp, ec); return false; }
	std::filesystem::rename(tmp, path, ec);
	if (ec) { std::filesystem::remove(tmp, ec); return false; }
	return true;
}

std::array<Look, FIGHTERS> Book::worn_by(int pl) const
{
	std::array<Look, FIGHTERS> out{};
	const int pr = std::clamp(player[size_t(pl & 1)], 0, PROFILES - 1);
	const Profile &p = profiles[size_t(pr)];
	for (int f = 0; f < FIGHTERS; f++) out[size_t(f)] = on_outfit(p.worn(f), made_outfit(pr));
	return out;
}

int Profile::online_fighter() const
{
	if (online >= 0 && online < FIGHTERS && !worn(online).made()) return online;
	// (none chosen: the first fighter whose look shows, colours, outfit, parts or voice; a look of the moves alone only
	// if none shows)
	for (int f = 0; f < FIGHTERS; f++) {
		Look l = worn(f);
		l.moves = fighter_look::OWN;
		if (!l.made()) return f;
	}
	for (int f = 0; f < FIGHTERS; f++) if (!worn(f).made()) return f;
	return -1;
}

bool Book::any() const
{
	for (int pl = 0; pl < 2; pl++)
		for (const Look &l : worn_by(pl))
			if (!l.made()) return true;
	return false;
}

// ---- chips ----

namespace {
std::array<uint32_t, 16> grid(const uint32_t (&rgb)[16])
{
	std::array<uint32_t, 16> o{};
	for (int i = 0; i < 16; i++) o[size_t(i)] = rgb15(rgb[i]);
	return o;
}
} // namespace

const std::array<uint32_t, 16> &skin_chips()
{
	static const uint32_t RGB[16] = { 0xffe0d0, 0xf6cfb4, 0xeab896, 0xd9a07a, 0xc68a62, 0xb07450, 0x965e3e, 0x7c4a2e,   // (light to deep)
	                                  0x603822, 0x48281a, 0xc8c8c8, 0x7aa0e0, 0x80c070, 0xd04040, 0xd8b040, 0x404040 };   // (grey, blue, green, red, gold, dark)
	static const std::array<uint32_t, 16> c = grid(RGB);
	return c;
}

const std::array<uint32_t, 16> &clothes_chips()
{
	static const uint32_t RGB[16] = { 0xf0f0f0, 0x202020, 0x808080, 0xd02020, 0x801818, 0xe87018, 0xf0d020, 0xc09030,
	                                  0x30a030, 0x185818, 0x20a0a0, 0x60a8f0, 0x2040d0, 0x182060, 0x8030c0, 0xf080b0 };
	static const std::array<uint32_t, 16> c = grid(RGB);
	return c;
}

const std::array<uint32_t, 16> &hair_chips()
{
	static const uint32_t RGB[16] = { 0x101010, 0x3a2418, 0x5a3820, 0x8a5a30, 0xb07838, 0xd8b060, 0xf0e0a0, 0xe8e8e8,   // (black to platinum)
	                                  0x909090, 0xa02818, 0xe05820, 0xd03070, 0x8040c0, 0x3050d0, 0x30a0a0, 0x40a040 };   // (grey, reds, violet, blue, teal, green)
	static const std::array<uint32_t, 16> c = grid(RGB);
	return c;
}

// ---- share codes ----

namespace {
const char *const DIGITS = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";   // (Crockford's: no I, L, O, U)
constexpr int VERSION = 1;
const int CAST_BITS = 4;
static_assert(GAME.n <= 16, "a fighter number in 4 bits");

int bits_for(uint64_t values) { int n = 0; while ((uint64_t(1) << n) < values) n++; return n; }
uint64_t power(uint64_t r, int k) { uint64_t v = 1; while (k-- > 0) v *= r; return v; }

struct writer
{
	std::vector<uint8_t> b;   // (a bit each, the most significant first)
	void put(uint64_t v, int n) { for (int i = n - 1; i >= 0; i--) b.push_back(uint8_t(v >> i & 1)); }
	void radix(const int *v, int k, int r)   // (k values under r, as one number: the fewest bits)
	{
		uint64_t x = 0;
		for (int i = 0; i < k; i++) x = x * uint64_t(r) + uint64_t(v[i]);
		put(x, bits_for(power(uint64_t(r), k)));
	}
};
struct reader
{
	const std::vector<uint8_t> &b;
	size_t at = 0, end;
	bool ok = true;
	reader(const std::vector<uint8_t> &bits, size_t e) : b(bits), end(e) {}
	uint64_t get(int n)
	{
		uint64_t v = 0;
		for (int i = 0; i < n; i++) { if (at >= end) { ok = false; return 0; } v = v << 1 | b[at++]; }
		return v;
	}
	bool radix(int *v, int k, int r)
	{
		uint64_t x = get(bits_for(power(uint64_t(r), k)));
		if (x >= power(uint64_t(r), k)) return ok = false;
		for (int i = k - 1; i >= 0; i--) { v[i] = int(x % uint64_t(r)); x /= uint64_t(r); }
		return true;
	}
};

int chip_of(uint32_t rgb, const std::array<uint32_t, 16> &chips)
{
	for (int i = 0; i < 16; i++) if (chips[size_t(i)] == rgb) return i;
	return -1;
}
uint32_t rgb15_bits(uint32_t c) { return (c >> 19 & 31) << 10 | (c >> 11 & 31) << 5 | (c >> 3 & 31); }
uint32_t rgb15_of(uint32_t v) { auto e = [](uint32_t q) { return (q << 3) | (q >> 2); }; return 0x01000000u | e(v >> 10 & 31) << 16 | e(v >> 5 & 31) << 8 | e(v & 31); }
bool costume_ok(int v) { return v >= 0 && v < fighter_look::COSTUMES; }

// the look's fields (normalised first)
void put_fields(writer &w, const Look &l)
{
	w.put(VERSION, 2);
	w.put(l.outfit == OWN ? 0 : 1 + l.outfit, 2);
	for (int8_t p : { l.head, l.upper, l.lower }) {
		w.put(p != OWN, 1);
		if (p != OWN) w.put(uint64_t(p), 5);
	}
	for (int8_t n : { l.moves, l.voice }) {
		w.put(n != OWN, 1);
		if (n != OWN) w.put(uint64_t(n), CAST_BITS);
	}
	const bool colours = l.clothes || l.skin || l.hair;
	w.put(colours, 1);
	if (!colours) return;
	auto rgb = [&](uint32_t c, const std::array<uint32_t, 16> &chips) {
		const int k = chip_of(c, chips);
		if (!c) w.put(0, 2);
		else if (k >= 0) { w.put(1, 2); w.put(uint64_t(k), 4); }
		else { w.put(2, 2); w.put(rgb15_bits(c), 15); }
	};
	rgb(l.clothes, clothes_chips());
	rgb(l.skin, skin_chips());
	rgb(l.hair, hair_chips());
}

bool get_fields(reader &r, Look &out)
{
	Look l;
	if (r.get(2) != VERSION) return false;
	switch (r.get(2)) { case 0: break; case 1: l.outfit = 0; break; case 2: l.outfit = 1; break; default: return false; }
	for (int8_t *p : { &l.head, &l.upper, &l.lower })
		if (r.get(1)) { const int v = int(r.get(5)); if (!costume_ok(v)) return false; *p = int8_t(v); }
	for (int8_t *n : { &l.moves, &l.voice })
		if (r.get(1)) { const int v = int(r.get(CAST_BITS)); if (v >= GAME.n) return false; *n = int8_t(v); }
	if (r.get(1)) {
		auto rgb = [&](uint32_t &c, const std::array<uint32_t, 16> &chips) {
			switch (r.get(2)) {
			case 0: c = 0; return true;
			case 1: c = chips[size_t(r.get(4))]; return true;
			case 2: c = rgb15_of(uint32_t(r.get(15))); return true;
			default: return false;
			}
		};
		if (!rgb(l.clothes, clothes_chips()) || !rgb(l.skin, skin_chips()) || !rgb(l.hair, hair_chips())) return false;
	}
	if (!r.ok) return false;
	out = l;
	return true;
}

// (a 10-bit check of the fighter and the bits before it, each 5 of them from the last: VF4's, seeded per game)
uint32_t check(int fighter, const std::vector<uint8_t> &b, size_t n)
{
	uint32_t h = uint32_t(GAME.code_seed) ^ uint32_t(fighter) * 0x9E37u;
	for (size_t end = n; end >= 5; end -= 5) {
		uint32_t g = 0;
		for (size_t i = end - 5; i < end; i++) g = g << 1 | b[i];
		h = (h * 31 + g + 7) & 0xFFFFF;
	}
	return (h ^ h >> 10) & 0x3FF;
}

std::string letters(const std::vector<uint8_t> &b)
{
	std::string s;
	for (size_t i = 0; i + 5 <= b.size(); i += 5) {
		int v = 0;
		for (size_t k = i; k < i + 5; k++) v = v << 1 | b[k];
		s += DIGITS[v];
	}
	return s;
}
bool bits_of(const std::string &s, std::vector<uint8_t> &b)
{
	b.clear();
	for (char c : s) {
		const char *d = strchr(DIGITS, c);
		if (!d || !*d) return false;
		const int v = int(d - DIGITS);
		for (int k = 4; k >= 0; k--) b.push_back(uint8_t(v >> k & 1));
	}
	return true;
}
std::string body(const std::string &code, std::string &tag)   // (the letters after the tag, as the alphabet reads them; the tag as typed)
{
	std::string s;
	tag.clear();
	for (char c : code) {
		if (!isalnum(uint8_t(c))) continue;
		c = char(toupper(uint8_t(c)));
		if (tag.size() < 2) { if (isalpha(uint8_t(c))) tag += c; else return ""; continue; }
		if (c == 'I' || c == 'L') c = '1';
		if (c == 'O') c = '0';
		s += c;
	}
	return s;
}
} // namespace

Look normalise(int fighter, const Look &in)
{
	Look l = in;
	if (l.outfit != OWN && l.outfit != 0 && l.outfit != 1) l.outfit = OWN;
	for (int8_t *p : { &l.head, &l.upper, &l.lower }) if (*p != OWN && !costume_ok(*p)) *p = OWN;
	if (l.moves != OWN && (l.moves == fighter || l.moves < 0 || l.moves >= GAME.n || !GAME.cast[l.moves].moves)) l.moves = OWN;
	if (l.voice != OWN && (l.voice == fighter || l.voice < 0 || l.voice >= GAME.n)) l.voice = OWN;
	if (l.clothes) l.clothes = rgb15(l.clothes);
	if (l.skin) l.skin = rgb15(l.skin);
	if (l.hair) l.hair = rgb15(l.hair);
	return l;
}

std::string share_code(int fighter, const Look &look)
{
	if (fighter < 0 || fighter >= GAME.n) return "";
	writer w;
	put_fields(w, normalise(fighter, look));
	const size_t total = (w.b.size() + 10 + 19) / 20 * 20;   // (whole groups of 4 letters)
	w.put(0, int(total - 10 - w.b.size()));
	w.put(check(fighter, w.b, w.b.size()), 10);
	const std::string s = letters(w.b);
	std::string code = GAME.cast[fighter].tag;
	for (size_t i = 0; i < s.size(); i += 4) code += "-" + s.substr(i, 4);
	return code;
}

bool read_code(const std::string &code, int &fighter, Look &look)
{
	std::string tag;
	const std::string s = body(code, tag);
	if (tag.size() != 2 || s.empty() || s.size() % 4) return false;
	int f = -1;
	for (int i = 0; i < GAME.n; i++) if (tag == GAME.cast[i].tag) f = i;
	std::vector<uint8_t> b;
	if (f < 0 || !bits_of(s, b) || b.size() < 20) return false;
	const size_t n = b.size() - 10;
	uint32_t c = 0;
	for (size_t i = n; i < b.size(); i++) c = c << 1 | b[i];
	if (c != check(f, b, n)) return false;
	reader r(b, n);
	Look l;
	if (!get_fields(r, l)) return false;
	for (size_t i = r.at; i < n; i++) if (b[i]) return false;
	// (exactly the code this look has: the fewest groups, its fields as they're written: a look has one code)
	std::string again, t2;
	if (body(share_code(f, l), t2) != s) return false;
	fighter = f;
	look = l;
	return true;
}

std::string online_code(int fighter, const Look &look)
{
	const Look l = normalise(fighter, look);
	if (fighter < 0 || fighter >= GAME.n || l.made()) return "";
	writer w;
	w.put(uint64_t(fighter), CAST_BITS);
	put_fields(w, l);
	w.put(0, int((5 - w.b.size() % 5) % 5));
	return "C" + letters(w.b);
}

std::string online_extra(int fighter, const Look &look)
{
	const std::string c = online_code(fighter, look);
	return c.empty() ? std::string("C") : c;
}

bool read_online_extra(const std::string &extra, int &fighter, Look &look)
{
	fighter = -1;
	look = Look{};
	if (extra == "C") return true;
	if (!read_online_code(extra, fighter, look)) { fighter = -1; look = Look{}; return false; }
	return true;
}

bool read_online_code(const std::string &extra, int &fighter, Look &look)
{
	if (extra.size() < 2 || extra.size() > MAX_ONLINE || extra[0] != 'C') return false;
	std::vector<uint8_t> b;
	if (!bits_of(extra.substr(1), b)) return false;
	reader r(b, b.size());
	const int f = int(r.get(CAST_BITS));
	Look l;
	if (f >= GAME.n || !get_fields(r, l)) return false;
	if (online_code(f, l) != extra) return false;   // (the one way it's written)
	fighter = f;
	look = l;
	return true;
}

} // namespace looks
