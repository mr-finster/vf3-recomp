// Game > Customize in the game (customize.h): the program's patches for each program known, made here from their
// sites (so Revision D's and Team Battle's are the same code), Model3::set_customize, and the looks' table in RAM.
#include "customize.h"
#include "model3.h"

#include <algorithm>
#include <cmath>
#include <functional>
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
constexpr uint32_t xor_(int ra, int rs, int rb) { return X(uint32_t(rs), uint32_t(ra), uint32_t(rb), 316); }
constexpr uint32_t or_dot(int ra, int rs) { return X(uint32_t(rs), uint32_t(ra), uint32_t(rs), 444) | 1; }   // (mr. ra,rs)
constexpr uint32_t xoris(int ra, int rs, uint32_t v) { return D(27, uint32_t(rs), uint32_t(ra), int32_t(v)); }
constexpr uint32_t rlwnm_dot(int ra, int rs, int rb, int mb, int me) { return 23u << 26 | uint32_t(rs) << 21 | uint32_t(ra) << 16 | uint32_t(rb) << 11 | uint32_t(mb) << 6 | uint32_t(me) << 1 | 1; }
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
	// The select's pick: rlwnm. r2,r4,r5,0,0, "Start held" (the second outfit, the side's other), with r3 the side and
	// r7 the fighter (Revision D a test a side, Team Battle one for both; 0 none)
	uint32_t pick_start[2];
	// The costumes' records (the costume table), their load lists (A: the models changed each frame, B: the static ones)
	uint32_t costume_table, list_a, list_b;
	bool tb;                   // (Team Battle: a fighter's texture row by its Start bit alone, not only in a versus)
	// The fighter's number (+0x71) read for what's the body's, not the moves': each an lbz rX,0x71(rY) that reads the
	// body's table instead (by costume), and the voice's (the sound words by fighter)
	const uint32_t *body;
	size_t body_count;
	const uint32_t *voice;
	size_t voice_count;
};

// Revision D's: the body's (found by the reads of +0x71 through a match's start and a fight, each read in its context):
// the names under the energy bars (0x8974, 0x89B0: the pictures 0x73894[]), the HUD's and the VS screen's names and
// portraits (0x2D728-0x2E3CC), the hair and cloth (0x46B14-0x489A0), the camera's
// framing by fighter (0x4A90C-0x4B174), the texture loads (0x4CD14-0x4D4D8, 0x550B4, 0x55A14), the model loads and the
// strands (0x52A60-0x54B24), the hands' and faces' pieces (0x57CD0), the draw (0x5C308-0x5F700: Dural's chrome,
// Taka-Arashi's, Aoi's), player 2's fighter for the stage (0x6005C)
const uint32_t REV_D_BODY[] = {
	0x8974, 0x89B0,
	0x2D728, 0x2D7F0, 0x2D934, 0x2D9E8, 0x2DB88, 0x2DC50, 0x2DDA4, 0x2DE54, 0x2E068, 0x2E3C8, 0x2E3CC,
	0x46B14, 0x46EF4, 0x47564, 0x47C90, 0x48084, 0x48178, 0x48558, 0x4874C, 0x489A0,
	0x4A90C, 0x4A918, 0x4A924, 0x4AD64, 0x4AD68, 0x4B174,
	0x4CD14, 0x4D0D8, 0x4D108, 0x4D468, 0x4D4D8, 0x550B4, 0x55A14,
	0x52A60, 0x52BBC, 0x52DF4, 0x52E28, 0x53724, 0x53734, 0x546E0, 0x54734, 0x548B4, 0x54B24, 0x57CD0,
	0x5C308, 0x5C4EC, 0x5C5B0, 0x5D654, 0x5DA90, 0x5DC58, 0x5DF24, 0x5DF5C, 0x5F700, 0x6005C,
};
// the voice: the sound words by fighter (0x298C: 0x72C80[])
const uint32_t REV_D_VOICE[] = { 0x298C };
// Team Battle's: the same reads, found by matching Revision D's code around each (its names' code is its own: both
// fighters' read at 0xA8F0 too)
const uint32_t TB_BODY[] = {
	0xA8F0, 0xA8F4, 0xA94C, 0xA988,
	0x31AF8, 0x31BC0, 0x31CF8, 0x31DAC, 0x31F68, 0x32030, 0x32178, 0x32228, 0x324E0, 0x32848, 0x3284C,
	0x4C194, 0x4C568, 0x4CBD8, 0x4D304, 0x4D6F8, 0x4D7EC, 0x4DBCC, 0x4DDC0, 0x4E020,
	0x4FFF4, 0x50000, 0x5000C, 0x504B8, 0x504BC, 0x50928,
	0x525A8, 0x52978, 0x5299C, 0x52CF0, 0x52D60, 0x5A6D8, 0x5A95C,
	0x582DC, 0x58438, 0x58670, 0x586A4, 0x58FA0, 0x58FB0, 0x59F48, 0x59F80, 0x5A150, 0x5A494, 0x5D0D8,
	0x618B4, 0x61A94, 0x61B70, 0x62C80, 0x630EC, 0x632BC, 0x63588, 0x635C0, 0x64E14, 0x65774,
};
const uint32_t TB_VOICE[] = { 0x2F34 };

const Sites SITES[] = {
	{ "vf3", 0x9D24, { 0x126BC, 0x126C4 }, { 0x126CC, 0x126D4 }, { 0x126D0, 0x126D8 }, 0xFFFDC268, true, 0x106029, { 0x2C9FC, 0x2CA6C },
	  0xFFFC2A34, 0xFFFD4FD2, 0xFFFD5042, false,
	  REV_D_BODY, sizeof REV_D_BODY / sizeof REV_D_BODY[0], REV_D_VOICE, sizeof REV_D_VOICE / sizeof REV_D_VOICE[0] },
	{ "vf3tb", 0xBF38, { 0x149E4, 0x149E8 }, { 0x149F4, 0x149FC }, { 0x149F8, 0x14A00 }, 0x0007ABA4, false, 0x106029, { 0x30874, 0 },
	  0xFFFC0F94, 0xFFFD3A92, 0xFFFD3B02, true,
	  TB_BODY, sizeof TB_BODY / sizeof TB_BODY[0], TB_VOICE, sizeof TB_VOICE / sizeof TB_VOICE[0] },
};

const Sites *sites_for(const Profile *p)
{
	for (const Sites &s : SITES)
		if (p && strcmp(p->set, s.set) == 0) return &s;
	return nullptr;
}

struct Word { uint32_t at, known, now; };

// The patches for a program (empty: not known)
std::vector<Word> patches(const Sites &s, const std::function<uint32_t(uint32_t)> &s_word)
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
	a.push_back(mr(9, 4));                                 // r9 = the voice's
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
	a.push_back(lbz(6, lo(custom::ENTRIES) + custom::E_VOICE, 7));
	a.push_back(cmplwi(6, 13));
	a.push_back(bc(false, LT, at(), at() + 8));            // (own: the body's)
	a.push_back(mr(9, 6));
	a.push_back(lbz(6, lo(custom::ENTRIES) + custom::E_MOVES, 7));
	a.push_back(cmplwi(6, 13));
	const size_t skip3 = a.size(); a.push_back(0);         // bge skip (own)
	a.push_back(stb(6, 0x71, 14));                         // the moves' fighter
	const uint32_t skip = at();
	for (size_t k : { skip1, skip2 }) a[k] = bc(true, EQ, custom::STUBS + 4 * uint32_t(k), skip);
	a[skip3] = bc(false, LT, custom::STUBS + 4 * uint32_t(skip3), skip);
	// the body's and the voice's fighter, by costume (the reads the patches below send there)
	a.push_back(lbz(10, 0x70, 14));
	a.push_back(addis(10, 10, ha(custom::BODY)));
	a.push_back(stb(8, lo(custom::BODY), 10));
	a.push_back(stb(9, lo(custom::VOICE), 10));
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
	// The select's pick: Start held as the player presses it, or the look's outfit when it's the side's other (player
	// 1's second, player 2's first): the game's own Start held then, whatever follows (another player's same costume:
	// the other). r3 the side, r7 the fighter, r4/r5 the Start test's; r0, r8 free (r8 loaded before it's read)
	const uint32_t pick = custom::STUBS + 4 * uint32_t(a.size());
	std::vector<uint32_t> p;
	auto pat = [&] { return pick + 4 * uint32_t(p.size()); };
	p.push_back(rlwnm_dot(2, 4, 5, 0, 0));                 // (the word replaced: Start held)
	p.push_back(slwi(8, 3, 4));
	p.push_back(add(8, 8, 7));
	p.push_back(slwi(8, 8, 4));                            // (side x 16 + fighter) x 16
	p.push_back(addis(8, 8, ha(custom::ENTRIES)));
	p.push_back(lbz(0, lo(custom::ENTRIES) + custom::E_FLAGS, 8));
	p.push_back(andi_(0, 0, 1));
	const size_t d1 = p.size(); p.push_back(0);            // beq done (no look)
	p.push_back(lbz(0, lo(custom::ENTRIES) + custom::E_OUTFIT, 8));
	p.push_back(cmplwi(0, 1));
	const size_t d2 = p.size(); p.push_back(0);            // bgt done (own)
	p.push_back(xor_(0, 0, 3));
	p.push_back(cmplwi(0, 0));
	const size_t d3 = p.size(); p.push_back(0);            // beq done (the side's own outfit)
	p.push_back(xoris(2, 2, 0x8000));                      // Start held, or not
	const uint32_t done = pat();
	p[d1] = bc(true, EQ, pick + 4 * uint32_t(d1), done);
	p[d2] = bc(true, GT, pick + 4 * uint32_t(d2), done);
	p[d3] = bc(true, EQ, pick + 4 * uint32_t(d3), done);
	p.push_back(or_dot(2, 2));                             // (cr0 as the test left it)
	const size_t ret = p.size(); p.push_back(0);           // b back (each site its own return: below)
	for (size_t k = 0; k < p.size(); k++) w.push_back({ pick + 4 * uint32_t(k), 0xFFFFFFFFu, p[k] });
	// (a second site returns through a second copy of the last words)
	uint32_t tail = pick + 4 * uint32_t(p.size());
	for (int i = 0; i < 2; i++) {
		const uint32_t site = s.pick_start[i];
		if (!site) continue;
		if (i == 0) {
			w.back().now = b(pick + 4 * uint32_t(ret), site + 4);
			w.push_back({ site, rlwnm_dot(2, 4, 5, 0, 0), b(site, pick) });
		} else {
			// its own copy (the branches within are relative: the same words), returning to its own site
			const uint32_t copy = tail;
			for (size_t k = 0; k < p.size(); k++) {
				uint32_t v = p[k];
				if (k == ret) v = b(copy + 4 * uint32_t(k), site + 4);
				w.push_back({ copy + 4 * uint32_t(k), 0xFFFFFFFFu, v });
			}
			w.push_back({ site, rlwnm_dot(2, 4, 5, 0, 0), b(site, copy) });
			tail = copy + 4 * uint32_t(p.size());
		}
	}
	// The body's reads of +0x71 (and the voice's): each to a stub of its own that reads the table by costume instead.
	// rX not r0: lbz rX,0x70(rY); oris rX,rX,0x7F; lbz rX,table(rX), no condition register touched. rX r0 (no base
	// register): the costume less its outfit (every such read is followed by a compare of its own)
	uint32_t r = custom::STUBS + 0x400;
	bool known = true;
	auto redirect = [&](uint32_t site, uint32_t table) {
		const uint32_t was = s_word(site);
		if ((was & 0xFC00FFFF) != 0x88000071) { known = false; return; }
		const int rx = int(was >> 21 & 31), ry = int(was >> 16 & 31);
		std::vector<uint32_t> q;
		if (rx) {
			q.push_back(lbz(rx, 0x70, ry));
			q.push_back(D(25, uint32_t(rx), uint32_t(rx), int32_t(custom::RAM_AT >> 16)));   // oris rX,rX,0x7F
			q.push_back(lbz(rx, int(table & 0xFFFF), rx));
		} else {
			q.push_back(lbz(0, 0x70, ry));
			q.push_back(cmplwi(0, 13));
			q.push_back(bc(true, LT, r + 8, r + 16));
			q.push_back(addi(0, 0, -13));
		}
		q.push_back(b(r + 4 * uint32_t(q.size()), site + 4));
		w.push_back({ site, was, b(site, r) });
		for (size_t k = 0; k < q.size(); k++) w.push_back({ r + 4 * uint32_t(k), 0xFFFFFFFFu, q[k] });
		r += 4 * uint32_t(q.size());
	};
	for (size_t i = 0; i < s.body_count; i++) redirect(s.body[i], custom::BODY);
	for (size_t i = 0; i < s.voice_count; i++) redirect(s.voice[i], custom::VOICE);
	if (!known) return {};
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

void Model3::customize_crom(bool patched)
{
	for (size_t i = 0; i < custom_words.size(); i++) {
		uint32_t &w = *reinterpret_cast<uint32_t *>(&crom[profile->program_at + custom_words[i].first]);
		if (i < custom_patched.size()) w = patched ? custom_patched[i] : custom_words[i].second;
	}
}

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
		custom_patched.clear();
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
	const std::vector<Word> w = patches(*s, [&](uint32_t a) { return crom_word(a); });
	if (w.empty()) return 0;
	for (const Word &k : w)
		if (crom_word(k.at) != k.known || (live && ram_word(k.at) != k.known)) return 0;
	for (const Word &k : w) {
		custom_words.push_back({ k.at, k.known });
		custom_patched.push_back(k.now);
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
		put8(board, e + E_VOICE, l.voice >= 0 && l.voice < fighter_look::FIGHTERS ? uint8_t(l.voice) : 0xFF);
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

// ---- the colours ----

namespace {

enum Group : uint8_t { G_NONE, G_BODY, G_HEAD, G_HAIR };
struct Rect { uint16_t x, y, w, h; uint8_t group; };

uint8_t ram8(const Model3 &b, uint32_t a) { return b.ram[a ^ 3]; }
uint32_t ram32(const Model3 &b, uint32_t a) { return *reinterpret_cast<const uint32_t *>(&b.ram[a]); }

// A model's polygons' texture places (the study's reader: 7-word headers, the textured ones' place and size)
void model_rects(const Model3 &b, uint32_t id, uint8_t group, std::vector<Rect> &out)
{
	static const int SHARED[16] = { 0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4 };
	if (id == 0xFFFF || id == 0) return;
	const uint32_t n = b.peek32(0xFFA10000 + 8 * id), off = b.peek32(0xFFA10004 + 8 * id);
	const size_t at = 0x1000000 + size_t(off) * 4;
	if (!n || n > 0x40000 || at + size_t(n) * 4 > b.banked.size()) return;
	auto word = [&](uint32_t i) { const uint32_t v = *reinterpret_cast<const uint32_t *>(&b.banked[at + 4 * size_t(i)]); return __builtin_bswap32(v); };
	for (uint32_t i = 0; i + 7 <= n;) {
		uint32_t h[7];
		for (int k = 0; k < 7; k++) h[k] = word(i + uint32_t(k));
		if (h[6] == 0) break;
		if (h[6] & 0x400) {
			const unsigned sx = h[3] >> 3 & 7, sy = h[3] & 7;
			Rect r;
			r.x = uint16_t((32 * (((h[4] & 0x1F) << 1) | ((h[5] >> 7) & 1))) & 2047);
			r.y = uint16_t((32 * (h[5] & 0x1F)) & 1023);
			r.w = uint16_t(32 << (sx < 6 ? sx : 0));
			r.h = uint16_t(32 << (sy < 6 ? sy : 0));
			r.group = group;
			if ((h[4] >> 6 & 1) == 1) out.push_back(r);   // (sheet 1: the fighters')
		}
		const int count = (h[0] & 0x40) ? 4 : 3;
		if (h[1] & 4) break;
		i += 7 + uint32_t(count - SHARED[h[0] & 0xF]) * 4;
	}
}

// A costume's texture places by group (from its record and load lists in the ROM), the hair's first, the body's last
// (where they share a place the body's wins)
const std::vector<Rect> &costume_rects(const Model3 &b, const Sites &s, int c)
{
	static std::vector<Rect> cache[2][fighter_look::COSTUMES];
	static bool done[2][fighter_look::COSTUMES];
	const int pi = s.tb ? 1 : 0;
	if (done[pi][c]) return cache[pi][c];
	std::vector<Rect> &out = cache[pi][c];
	const uint32_t rec = b.peek32(s.costume_table + 4 * uint32_t(c));
	std::vector<uint32_t> body, head, all;
	const uint32_t parts = b.peek32(rec);
	for (int k = 1; k <= 18; k++) {
		const uint32_t v = b.peek32(parts + 4 * uint32_t(k));
		if (v != 0xFFFFFFFF) (k == 3 ? head : body).push_back(v & 0xFFFF);
	}
	head.push_back(b.peek32(rec + 0x20) & 0xFFFF);
	for (uint32_t o = 0x2C; o < 0x36; o += 2) head.push_back(o & 2 ? b.peek32(rec + o - 2) & 0xFFFF : b.peek32(rec + o) >> 16);
	if (const uint32_t j = b.peek32(rec + 0x24))
		for (int k = 0; k < 20; k++) { const uint32_t v = b.peek32(j + 4 * uint32_t(k)); if (v != 0xFFFFFFFF) body.push_back(v & 0xFFFF); }
	if (const uint32_t x = b.peek32(rec + 0x38))
		for (int k = 1; k <= 26; k++) { const uint32_t v = b.peek32(x + 4 * uint32_t(k)); if (v != 0xFFFFFFFF) body.push_back(v & 0xFFFF); }
	for (uint32_t list : { s.list_a, s.list_b })
		if (const uint32_t p = b.peek32(list + 4 * uint32_t(c)))
			for (uint32_t k = 0; k < 400; k++) {
				const uint32_t v = b.peek32((p + 2 * k) & ~3u) >> ((p + 2 * k) & 2 ? 0 : 16) & 0xFFFF;
				if (v == 0xFFFF) break;
				all.push_back(v);
			}
	auto has = [](const std::vector<uint32_t> &v, uint32_t id) { for (uint32_t x : v) if (x == id) return true; return false; };
	// the hands' poses (+0x28: lists of halfwords; those the load lists have)
	if (const uint32_t hp = b.peek32(rec + 0x28))
		for (uint32_t k = 0; k < 160; k++) {
			const uint32_t a = hp + 2 * k;
			const uint32_t v = b.peek32(a & ~3u) >> (a & 2 ? 0 : 16) & 0xFFFF;
			if (v != 0xFFFF && has(all, v) && !has(body, v)) body.push_back(v);
		}
	// (the rest of the load lists' pieces: the hair's when their textures are in the head's tiles, else the body's
	// (cloth pieces: an apron, a sash); the hair's first, the body's last, so where they share a place the body's wins)
	std::vector<Rect> heads;
	for (uint32_t id : head) model_rects(b, id, G_HEAD, heads);
	auto in_head_tiles = [&](const Rect &r) {
		for (const Rect &h : heads) if ((h.x >> 8) == (r.x >> 8) && (h.y >> 8) == (r.y >> 8)) return true;
		return false;
	};
	std::vector<Rect> rest;
	for (uint32_t id : all)
		if (!has(body, id) && !has(head, id)) {
			std::vector<Rect> m;
			model_rects(b, id, G_HAIR, m);
			const bool hair = std::all_of(m.begin(), m.end(), in_head_tiles);
			for (Rect &r : m) { r.group = hair ? G_HAIR : G_BODY; (hair ? out : rest).push_back(r); }
		}
	out.insert(out.end(), heads.begin(), heads.end());
	out.insert(out.end(), rest.begin(), rest.end());
	for (uint32_t id : body) model_rects(b, id, G_BODY, out);
	done[pi][c] = true;
	return out;
}

struct Rgb { float r, g, b; };
Rgb texel_rgb(uint16_t t) { return { float(t >> 10 & 31) / 31, float(t >> 5 & 31) / 31, float(t & 31) / 31 }; }
float luma(const Rgb &c) { return 0.299f * c.r + 0.587f * c.g + 0.114f * c.b; }
struct Hsv { float h, s, v; };
Hsv hsv(const Rgb &c)
{
	const float mx = std::max(c.r, std::max(c.g, c.b)), mn = std::min(c.r, std::min(c.g, c.b)), d = mx - mn;
	Hsv o{ 0, mx > 0 ? d / mx : 0, mx };
	if (d > 0) o.h = mx == c.r ? 60 * std::fmod((c.g - c.b) / d + 6, 6.0f) : mx == c.g ? 60 * ((c.b - c.r) / d + 2) : 60 * ((c.r - c.g) / d + 4);
	return o;
}
bool skin_like(const Rgb &c)
{
	const Hsv k = hsv(c);
	return k.v >= 0.15f && k.s >= 0.15f && k.s <= 0.72f && k.h >= 6 && k.h <= 45;
}
// the clothes' main colour (the most of them: a hue, or none for black, grey and white) and whether a texel is of it
// (the rest, trims and prints of other colours, kept)
constexpr int ACHROMATIC = 0xFFFF;
bool main_colour(const Rgb &c, int dominant)
{
	const Hsv k = hsv(c);
	if (dominant == ACHROMATIC) return k.s < 0.25f || k.v < 0.12f;
	if (k.v < 0.12f) return true;
	if (k.s < 0.12f) return false;
	const float d = std::fabs(std::fmod(k.h - float(dominant) + 540, 360.0f) - 180);
	return d <= 55;
}
// a class's colour on a texel: the colour at the texel's shading against the class's reference
uint16_t tint(uint16_t t, const Rgb &to, float k)
{
	Rgb o;
	if (k <= 1) o = { to.r * k, to.g * k, to.b * k };
	else { const float w = std::min(1.0f, k - 1) * 0.6f; o = { to.r + (1 - to.r) * w, to.g + (1 - to.g) * w, to.b + (1 - to.b) * w }; }
	auto q = [](float v) { return uint16_t(std::lround(std::clamp(v, 0.0f, 1.0f) * 31)); };
	return uint16_t((t & 0x8000) | q(o.r) << 10 | q(o.g) << 5 | q(o.b));
}

enum Class { K_NONE = -1, K_CLOTHES = 0, K_SKIN = 1, K_HAIR = 2 };
Class class_of(uint8_t group, const Rgb &c)
{
	switch (group) {
	case G_BODY: return skin_like(c) ? K_SKIN : K_CLOTHES;
	case G_HEAD: return skin_like(c) ? K_SKIN : hsv(c).v < 0.35f ? K_HAIR : K_NONE;   // (the face's skin; the hairline's dark)
	case G_HAIR: return K_HAIR;
	default: return K_NONE;
	}
}

} // namespace

namespace {

const int MIP_X[] = { 0, 1024, 1536, 1792, 1920, 1984, 2016, 2032, 2040, 2044, 2046, 2047 };   // (model3.cpp's levels)
const int MIP_Y[] = { 0, 512, 768, 896, 960, 992, 1008, 1016, 1020, 1022, 1023 };

// a tile's groups (its 256 x 256 texels): the costume's places, moved to the row its side's in
std::vector<uint8_t> tile_map(const std::vector<Rect> &rects, unsigned row, unsigned x0, unsigned y0)
{
	std::vector<uint8_t> map(256 * 256, G_NONE);
	for (const Rect &r : rects) {
		const unsigned ry = (r.y & ~256u) | (row << 8);
		const unsigned ax = std::max<unsigned>(r.x, x0), ay = std::max<unsigned>(ry, y0);
		const unsigned bx = std::min<unsigned>(r.x + r.w, x0 + 256), by = std::min<unsigned>(ry + r.h, y0 + 256);
		for (unsigned yy = ay; yy < by; yy++)
			for (unsigned xx = ax; xx < bx; xx++) map[size_t(yy - y0) * 256 + (xx - x0)] = r.group;
	}
	return map;
}

} // namespace

void recolour_upload(Model3 &b, unsigned page, unsigned x0, unsigned y0, const TexLevel *levels, int n)
{
	const Sites *s = sites_for(b.profile);
	if (!s || page != 1 || n < 1 || levels[0].shift != 0 || levels[0].w != 256 || levels[0].h != 256 || (x0 & 255) || (y0 & 255) ||
	    b.ram.size() < RAM_END)
		return;
	// whose tile: the side whose fighter's texture row is this one (the game's rule: the costume's own row, the other
	// when its fighter's Start bit is set, in a versus or always in Team Battle)
	const unsigned row = (y0 >> 8) & 1;
	const bool versus = ram8(b, s->playing) == 3;
	const uint32_t bits = ram32(b, 0x102088);
	int side = -1, costume = 0;
	for (int sd = 0; sd < 2; sd++) {
		const uint32_t obj = ram32(b, 0x102108 + 4 * uint32_t(sd));
		if (obj < 0x100000 || obj >= 0x200000) continue;
		const int c = ram8(b, obj + 0x70);
		if (c >= fighter_look::COSTUMES) continue;
		const bool bit = bits >> (31 - c % 13) & 1;
		const unsigned r = ((s->tb || versus) && bit) ? (c < 13) : (c >= 13);
		if (r == row) { side = sd; costume = c; }
	}
	if (side < 0 || !(ram8(b, s->playing) >> side & 1)) return;
	const uint32_t e = ENTRIES + uint32_t(side * 16 + costume % 13) * ENTRY;
	if ((ram8(b, e + E_FLAGS) & 3) != 3) return;
	Rgb to[3];
	bool want[3];
	for (int k = 0; k < 3; k++) {
		const uint32_t a = e + E_CLOTHES + 2 * uint32_t(k);
		const uint16_t v = uint16_t(ram8(b, a) << 8 | ram8(b, a + 1));
		want[k] = v & 0x8000;
		to[k] = texel_rgb(v);
	}
	if (!want[0] && !want[1] && !want[2]) return;
	// The side's state in RAM (game state): the costume, the tiles of it uploaded, then once all are in the clothes' main
	// colour and each class's reference shade, taken over all its tiles (so every tile the same), then every tile
	// recoloured; a tile uploaded again after, recoloured with them
	const std::vector<Rect> &rects = costume_rects(b, *s, costume);
	uint16_t expected = 0;
	for (const Rect &r : rects) {
		const unsigned ry = (r.y & ~256u) | (row << 8);
		for (unsigned ty = ry >> 8; ty <= (ry + r.h - 1) >> 8; ty++)
			for (unsigned tx = r.x >> 8; tx <= (r.x + r.w - 1u) >> 8 && tx < 8; tx++)
				if ((ty & 1) == row) expected |= uint16_t(1u << ((ty >> 1 & 1) * 8 + tx));
	}
	const uint32_t st = REFS + 16 * uint32_t(side);
	if (ram8(b, st) != costume + 1) {
		put8(b, st, uint8_t(costume + 1));
		for (uint32_t k = 1; k < 16; k++) put8(b, st + k, 0);
	}
	const uint16_t tile_bit = uint16_t(1u << ((y0 >> 9 & 1) * 8 + (x0 >> 8)));
	uint16_t seen = uint16_t(ram8(b, st + 10) << 8 | ram8(b, st + 11));
	seen |= tile_bit;
	put16(b, st + 10, seen);
	const bool done = ram8(b, st + 12);
	if (!done && (seen & expected) != expected) return;   // (the rest still to come)
	auto tile_y0 = [&](int t) { return unsigned((t >> 3) * 512 + int(row) * 256); };
	if (!done) {
		// the clothes' main colour (hues in 12 bins, the achromatic ones apart) and each class's mean brightness
		int bins[12] = {}, grey = 0, total = 0;
		float hsum[12] = {};
		std::vector<std::vector<uint8_t>> maps(16);
		for (int t = 0; t < 16; t++) {
			if (!(expected >> t & 1)) continue;
			maps[size_t(t)] = tile_map(rects, row, unsigned(t & 7) * 256, tile_y0(t));
			for (unsigned i = 0; i < 256 * 256; i++) {
				if (maps[size_t(t)][i] != G_BODY) continue;
				const Rgb c = texel_rgb(b.tex_ram[size_t(1024 + tile_y0(t) + i / 256) * 2048 + unsigned(t & 7) * 256 + i % 256]);
				if (skin_like(c)) continue;
				const Hsv k = hsv(c);
				if (k.v < 0.12f) continue;   // (too dark to say)
				total++;
				if (k.s < 0.2f) { grey++; continue; }
				const int bin = int(k.h / 30) % 12;
				bins[bin]++;
				hsum[bin] += k.h;
			}
		}
		int best = 0;
		for (int i = 1; i < 12; i++) if (bins[i] > bins[best]) best = i;
		const int dominant = !total || grey >= bins[best] ? ACHROMATIC : 1 + int(std::lround(hsum[best] / float(bins[best])));
		put16(b, st + 8, uint16_t(dominant));
		const int dom = dominant == ACHROMATIC ? ACHROMATIC : dominant - 1;
		float sum[3] = {};
		int count[3] = {};
		for (int t = 0; t < 16; t++) {
			if (!(expected >> t & 1)) continue;
			for (unsigned i = 0; i < 256 * 256; i++) {
				const uint8_t g = maps[size_t(t)][i];
				if (g == G_NONE) continue;
				const Rgb c = texel_rgb(b.tex_ram[size_t(1024 + tile_y0(t) + i / 256) * 2048 + unsigned(t & 7) * 256 + i % 256]);
				Class k = class_of(g, c);
				if (k == K_CLOTHES && !main_colour(c, dom)) k = K_NONE;
				if (k == K_NONE) continue;
				sum[k] += luma(c);
				count[k]++;
			}
		}
		for (int k = 0; k < 3; k++)
			put16(b, st + 2 + 2 * uint32_t(k), uint16_t(std::clamp(count[k] ? std::lround(sum[k] / float(count[k]) * 65535) : 32768L, 1L, 65535L)));
		put8(b, st + 12, 1);
	}
	const int dominant = ram8(b, st + 8) << 8 | ram8(b, st + 9);
	const int dom = dominant == ACHROMATIC ? ACHROMATIC : dominant - 1;
	float refs[3];
	for (int k = 0; k < 3; k++) refs[k] = std::max(0.05f, float(ram8(b, st + 2 + 2 * uint32_t(k)) << 8 | ram8(b, st + 3 + 2 * uint32_t(k))) / 65535);
	// recolour: this tile (once the set's done), or every tile of the set (as it's completed), each level by its base
	// texel's group
	auto recolour_tile = [&](unsigned tx0, unsigned ty0) {
		const std::vector<uint8_t> map = tile_map(rects, row, tx0, ty0);
		unsigned w = 256, h = 256;
		for (int i = 0; i < int(std::size(MIP_Y)) && w >= 2 && h >= 2; i++) {
			const unsigned lx = i ? unsigned(MIP_X[i]) + (tx0 >> i) : tx0, ly = 1024 + (i ? unsigned(MIP_Y[i]) + (ty0 >> i) : ty0);
			for (unsigned yy = 0; yy < h; yy++)
				for (unsigned xx = 0; xx < w; xx++) {
					const uint8_t g = map[size_t(yy << i) * 256 + (xx << i)];
					if (g == G_NONE) continue;
					uint16_t &t = b.tex_ram[size_t((ly + yy) & 2047) * 2048 + ((lx + xx) & 2047)];
					const Rgb c = texel_rgb(t);
					Class k = class_of(g, c);
					if (k == K_CLOTHES && !main_colour(c, dom)) k = K_NONE;
					if (k == K_NONE || !want[k]) continue;
					t = tint(t, to[k], luma(c) / refs[k]);
				}
			b.tex_changed(lx, ly, w, h);
			if (i + 1 < int(std::size(MIP_Y)) && (w < 4 || h < 4)) break;
			if (i > 0 || true) { w /= 2; h /= 2; }
		}
	};
	if (done) recolour_tile(x0, y0);
	else
		for (int t = 0; t < 16; t++)
			if (expected >> t & 1) recolour_tile(unsigned(t & 7) * 256, tile_y0(t));
}

void recolour_side(Model3 &b, int side)
{
	const Sites *s = sites_for(b.profile);
	if (!s || side < 0 || side > 1 || b.ram.size() < RAM_END) return;
	const uint32_t obj = ram32(b, 0x102108 + 4 * uint32_t(side));
	if (obj < 0x100000 || obj >= 0x200000) return;
	const int c = ram8(b, obj + 0x70);
	if (c >= fighter_look::COSTUMES) return;
	const bool versus = ram8(b, s->playing) == 3, bit = ram32(b, 0x102088) >> (31 - c % 13) & 1;
	const unsigned row = ((s->tb || versus) && bit) ? (c < 13) : (c >= 13);
	const uint32_t st = REFS + 16 * uint32_t(side);
	for (uint32_t k = 0; k < 16; k++) put8(b, st + k, 0);
	for (unsigned t = 0; t < 16; t++) {   // (each of the row's tiles as if uploaded: the last of the costume's completes the set)
		const unsigned x = (t & 7) * 256, y = (t >> 3) * 512 + row * 256;
		const TexLevel l{ x, 1024 + y, 256, 256, 0 };
		recolour_upload(b, 1, x, y, &l, 1);
	}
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
		put8(board, BODY + c, uint8_t(c % 13));   // (the body's and the voice's fighter: the costume's own)
		put8(board, VOICE + c, uint8_t(c % 13));
	}
}

} // namespace custom
} // namespace m3
