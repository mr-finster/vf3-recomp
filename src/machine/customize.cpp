// Game > Customize in the game (customize.h): the program's patches for each program known, made here from their
// sites (so Revision D's and Team Battle's are the same code), Model3::set_customize, and the looks' table in RAM.
#include "customize.h"
#include "model3.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace m3 {

namespace {

using fighter_look::Look;

// ---- PowerPC words (the few the stubs use) ----
constexpr uint32_t D(uint32_t op, uint32_t rt, uint32_t ra, int32_t d) { return op << 26 | rt << 21 | ra << 16 | (uint32_t(d) & 0xFFFF); }
constexpr uint32_t lbz(int rt, int d, int ra) { return D(34, uint32_t(rt), uint32_t(ra), d); }
constexpr uint32_t stb(int rs, int d, int ra) { return D(38, uint32_t(rs), uint32_t(ra), d); }
constexpr uint32_t lwz(int rt, int d, int ra) { return D(32, uint32_t(rt), uint32_t(ra), d); }
constexpr uint32_t stw(int rs, int d, int ra) { return D(36, uint32_t(rs), uint32_t(ra), d); }
constexpr uint32_t addi(int rt, int ra, int d) { return D(14, uint32_t(rt), uint32_t(ra), d); }
constexpr uint32_t addis(int rt, int ra, int d) { return D(15, uint32_t(rt), uint32_t(ra), d); }
constexpr uint32_t cmplwi(int ra, uint32_t v) { return D(10, 0, uint32_t(ra), int32_t(v)); }
constexpr uint32_t andi_(int ra, int rs, uint32_t v) { return D(28, uint32_t(rs), uint32_t(ra), int32_t(v)); }
constexpr uint32_t X(uint32_t rt, uint32_t ra, uint32_t rb, uint32_t xo) { return 31u << 26 | rt << 21 | ra << 16 | rb << 11 | xo << 1; }
constexpr uint32_t add(int rt, int ra, int rb) { return X(uint32_t(rt), uint32_t(ra), uint32_t(rb), 266); }
constexpr uint32_t lwzx(int rt, int ra, int rb) { return X(uint32_t(rt), uint32_t(ra), uint32_t(rb), 23); }
constexpr uint32_t srw(int ra, int rs, int rb) { return X(uint32_t(rs), uint32_t(ra), uint32_t(rb), 536); }
constexpr uint32_t mr(int ra, int rs) { return X(uint32_t(rs), uint32_t(ra), uint32_t(rs), 444); }   // (or ra,rs,rs)
constexpr uint32_t slwi(int ra, int rs, int n) { return 21u << 26 | uint32_t(rs) << 21 | uint32_t(ra) << 16 | uint32_t(n) << 11 | uint32_t(31 - n) << 1; }
constexpr uint32_t b(uint32_t from, uint32_t to) { return 18u << 26 | ((to - from) & 0x3FFFFFC); }
// a conditional branch on cr0: lt, gt, eq (bo 12 taken if set, 4 if clear)
enum Cond { LT = 0, GT = 1, EQ = 2 };
constexpr uint32_t bc(bool set, Cond c, uint32_t from, uint32_t to) { return 16u << 26 | (set ? 12u : 4u) << 21 | uint32_t(c) << 16 | ((to - from) & 0xFFFC); }
constexpr int16_t lo(uint32_t a) { return int16_t(a & 0xFFFF); }
constexpr int16_t ha(uint32_t a) { return int16_t((a + 0x8000) >> 16); }

// Where a program's code is (Revision D's found in the study, Team Battle's by matching the same code)
struct Sites
{
	const char *set;
	uint32_t record_store;     // the record fill's stw r3,0x64(r14), after the costume's record is taken
	uint32_t sphere_lbz[2];    // the hit spheres' lbz r22,0x71(r14), lbz r23,0x71(r15)
	uint32_t sphere_addis[2];  // their table's addis (r22, r23)
	uint32_t sphere_addi[2];   // and addi
	uint32_t sphere_table;     // the table's address (the pointers to each fighter's 28 radii)
	bool sphere_table_crom;    // (in the fixed CROM: Revision D's; Team Battle's is the program's own, in RAM)
	uint32_t playing;          // the players' bits (bit 0 player 1, bit 1 player 2; r13 - 0x1FD7)
};

const Sites SITES[] = {
	{ "vf3", 0x9D24, { 0x126BC, 0x126C4 }, { 0x126CC, 0x126D4 }, { 0x126D0, 0x126D8 }, 0xFFFDC268, true, 0x106029 },
	{ "vf3tb", 0xBF38, { 0x149E4, 0x149E8 }, { 0x149F4, 0x149FC }, { 0x149F8, 0x14A00 }, 0x0007ABA4, false, 0x106029 },
};

const Sites *sites_for(const Profile *p)
{
	for (const Sites &s : SITES)
		if (p && strcmp(p->set, s.set) == 0) return &s;
	return nullptr;
}

struct Word { uint32_t at, known, now; };

// The patches for a program (empty: not known)
std::vector<Word> patches(const Sites &s)
{
	std::vector<Word> w;
	const uint32_t back = s.record_store + 4;
	// The record fill's stub: r14 the fighter's object, r3 its costume's record; r4-r10 and cr0 free (the code after
	// loads each before use)
	std::vector<uint32_t> a;
	auto at = [&] { return custom::STUBS + 4 * uint32_t(a.size()); };
	a.push_back(stw(3, 0x64, 14));                         // (the word replaced)
	a.push_back(lbz(4, 0x70, 14));                         // r4 = costume
	a.push_back(cmplwi(4, 13));
	a.push_back(bc(true, LT, at(), at() + 8));
	a.push_back(addi(4, 4, -13));                          // r4 = the fighter (the costume less the outfit)
	a.push_back(mr(8, 4));                                 // r8 = the body's fighter (the spheres')
	a.push_back(lbz(5, 4, 14));                            // r5 = side
	a.push_back(addis(6, 0, ha(s.playing)));
	a.push_back(lbz(6, lo(s.playing), 6));                 // the players' bits
	a.push_back(srw(6, 6, 5));
	a.push_back(andi_(6, 6, 1));
	const size_t skip1 = a.size(); a.push_back(0);         // beq skip (the CPU's side: as made)
	a.push_back(slwi(7, 5, 4));
	a.push_back(add(7, 7, 4));
	a.push_back(slwi(7, 7, 4));                            // (side x 16 + fighter) x 16
	a.push_back(addis(7, 7, ha(custom::ENTRIES)));
	a.push_back(lbz(6, lo(custom::ENTRIES) + custom::E_FLAGS, 7));
	a.push_back(andi_(6, 6, 1));
	const size_t skip2 = a.size(); a.push_back(0);         // beq skip (no look)
	a.push_back(lbz(6, lo(custom::ENTRIES) + custom::E_MOVES, 7));
	a.push_back(cmplwi(6, 13));
	const size_t skip3 = a.size(); a.push_back(0);         // bge skip (own)
	a.push_back(stb(6, 0x71, 14));                         // the moves' fighter
	const uint32_t skip = at();
	for (size_t k : { skip1, skip2 }) a[k] = bc(true, EQ, custom::STUBS + 4 * uint32_t(k), skip);
	a[skip3] = bc(false, LT, custom::STUBS + 4 * uint32_t(skip3), skip);
	// the hit spheres' table, by costume: the body's own fighter's
	a.push_back(slwi(9, 8, 2));
	a.push_back(addis(10, 0, ha(s.sphere_table)));
	a.push_back(addi(10, 10, lo(s.sphere_table)));
	a.push_back(lwzx(9, 10, 9));
	a.push_back(lbz(10, 0x70, 14));
	a.push_back(slwi(10, 10, 2));
	a.push_back(addis(10, 10, ha(custom::SPHERES)));
	a.push_back(stw(9, lo(custom::SPHERES), 10));
	a.push_back(b(at(), back));
	w.push_back({ s.record_store, stw(3, 0x64, 14), b(s.record_store, custom::STUBS) });
	for (size_t k = 0; k < a.size(); k++) w.push_back({ custom::STUBS + 4 * uint32_t(k), 0xFFFFFFFFu, a[k] });
	// The hit spheres: by costume (+0x70) from the table the stub fills
	const int reg[2] = { 22, 23 }, obj[2] = { 14, 15 };
	for (int i = 0; i < 2; i++) {
		w.push_back({ s.sphere_lbz[i], lbz(reg[i], 0x71, obj[i]), lbz(reg[i], 0x70, obj[i]) });
		w.push_back({ s.sphere_addis[i], addis(reg[i], reg[i], ha(s.sphere_table)), addis(reg[i], reg[i], ha(custom::SPHERES)) });
		w.push_back({ s.sphere_addi[i], addi(reg[i], reg[i], lo(s.sphere_table)), addi(reg[i], reg[i], lo(custom::SPHERES)) });
	}
	return w;
}

} // namespace

int Model3::set_customize(bool on, bool live)
{
	const size_t CROM_AT = profile->program_at;
	auto crom_word = [&](size_t a) -> uint32_t & { return *reinterpret_cast<uint32_t *>(&crom[CROM_AT + a]); };
	auto ram_word = [&](size_t a) -> uint32_t & { return *reinterpret_cast<uint32_t *>(&ram[a]); };
	if (!on) {
		for (auto it = custom_words.rbegin(); it != custom_words.rend(); ++it) {
			crom_word(it->first) = it->second;
			if (live) ram_word(it->first) = it->second;
		}
		if (!custom_words.empty() && ram.size() >= custom::RAM_END) std::fill(ram.begin() + custom::RAM_AT, ram.begin() + custom::RAM_END, 0);
		custom_words.clear();
		custom_ram.clear();
		return 0;
	}
	if (!custom_words.empty()) {   // (on already: live, the program in RAM made the patched one again, as after a state from before)
		if (live) {
			for (const auto &[a, was] : custom_words)
				if (ram_word(a) == was) ram_word(a) = crom_word(a);
			if (!custom_ram.empty() && *reinterpret_cast<uint32_t *>(&ram[custom::SPHERES]) == 0)   // (and its table, if that state had none)
				memcpy(&ram[custom::RAM_AT], custom_ram.data(), custom_ram.size());
		}
		return int(custom_words.size());
	}
	const Sites *s = sites_for(profile);
	if (!s || crom.size() < CROM_AT + profile->program_size || ram.size() < custom::RAM_END) return 0;
	const std::vector<Word> w = patches(*s);
	for (const Word &k : w)
		if (crom_word(k.at) != k.known || (live && ram_word(k.at) != k.known)) return 0;
	for (const Word &k : w) {
		custom_words.push_back({ k.at, k.known });
		crom_word(k.at) = k.now;
		if (live) ram_word(k.at) = k.now;
	}
	custom_ram.assign(custom::RAM_END - custom::RAM_AT, 0);
	std::fill(ram.begin() + custom::RAM_AT, ram.begin() + custom::RAM_END, 0);
	custom::reset_spheres(*this);
	return int(custom_words.size());
}

namespace custom {

namespace {
// (the board's copy too, custom_ram: what a reset puts back)
void put8(Model3 &b, uint32_t a, uint8_t v)
{
	b.ram[a ^ 3] = v;
	if (b.custom_ram.size() == RAM_END - RAM_AT) b.custom_ram[(a - RAM_AT) ^ 3] = v;
}
void put16(Model3 &b, uint32_t a, uint16_t v) { put8(b, a, uint8_t(v >> 8)); put8(b, a + 1, uint8_t(v)); }
void put32(Model3 &b, uint32_t a, uint32_t v) { for (int k = 0; k < 4; k++) put8(b, a + uint32_t(k), uint8_t(v >> (24 - 8 * k))); }
} // namespace

void write_looks(Model3 &board, int side, const Look (&looks)[fighter_look::FIGHTERS])
{
	if (board.ram.size() < RAM_END || side < 0 || side > 1) return;
	for (int f = 0; f < 16; f++) {
		const uint32_t e = ENTRIES + uint32_t(side * 16 + f) * ENTRY;
		for (uint32_t k = 0; k < ENTRY; k++) put8(board, e + k, 0);
		if (f >= fighter_look::FIGHTERS || looks[f].made()) continue;
		const Look &l = looks[f];
		const bool colours = l.clothes || l.skin || l.hair;
		put8(board, e + E_FLAGS, uint8_t(1 | (colours ? 2 : 0)));
		put8(board, e + E_MOVES, l.moves >= 0 && l.moves < fighter_look::FIGHTERS && fighter_look::VF3_CAST[l.moves].moves ? uint8_t(l.moves) : 0xFF);
		put8(board, e + E_OUTFIT, l.outfit == 0 || l.outfit == 1 ? uint8_t(l.outfit) : 0xFF);
		put8(board, e + E_VOICE, 0xFF);
		put16(board, e + E_CLOTHES, l.clothes ? uint16_t(0x8000 | fighter_look::to555(l.clothes)) : 0);
		put16(board, e + E_SKIN, l.skin ? uint16_t(0x8000 | fighter_look::to555(l.skin)) : 0);
		put16(board, e + E_HAIR, l.hair ? uint16_t(0x8000 | fighter_look::to555(l.hair)) : 0);
	}
}

void clear_looks(Model3 &board)
{
	if (board.ram.size() < RAM_END) return;
	for (uint32_t a = ENTRIES; a < ENTRIES + 2 * 16 * ENTRY; a++) put8(board, a, 0);
}

void reset_spheres(Model3 &board)
{
	const Sites *s = sites_for(board.profile);
	if (!s || board.ram.size() < RAM_END) return;
	for (uint32_t c = 0; c < 26; c++) {
		const uint32_t a = s->sphere_table + 4 * (c % 13);
		// (Revision D's in the fixed CROM; Team Battle's in the program, read from the CROM the boot copies it from)
		const uint32_t v = s->sphere_table_crom ? board.peek32(a) : *reinterpret_cast<const uint32_t *>(&board.crom[board.profile->program_at + a]);
		put32(board, SPHERES + 4 * c, v);
	}
}

} // namespace custom
} // namespace m3
