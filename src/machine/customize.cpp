// Game > Customize in the game (customize.h): the program's patches for each program known, made here from their
// sites (so Revision D's and Team Battle's are the same code), Model3::set_customize, and the looks' table in RAM.
#include "customize.h"
#include "model3.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <functional>
#include <map>
#include <mutex>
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
constexpr uint32_t rlwinm(int ra, int rs, int sh, int mb, int me) { return 21u << 26 | uint32_t(rs) << 21 | uint32_t(ra) << 16 | uint32_t(sh) << 11 | uint32_t(mb) << 6 | uint32_t(me) << 1; }
constexpr uint32_t slwi(int ra, int rs, int n) { return 21u << 26 | uint32_t(rs) << 21 | uint32_t(ra) << 16 | uint32_t(n) << 11 | uint32_t(31 - n) << 1; }
constexpr uint32_t b(uint32_t from, uint32_t to) { return 18u << 26 | ((to - from) & 0x3FFFFFC); }
constexpr uint32_t lhz(int rt, int d, int ra) { return D(40, uint32_t(rt), uint32_t(ra), d); }
constexpr uint32_t xori(int ra, int rs, uint32_t v) { return D(26, uint32_t(rs), uint32_t(ra), int32_t(v)); }
constexpr uint32_t cmplw(int ra, int rb) { return X(0, uint32_t(ra), uint32_t(rb), 32); }
constexpr uint32_t li(int rt, int v) { return addi(rt, 0, v); }
constexpr uint32_t mulli(int rt, int ra, int v) { return D(7, uint32_t(rt), uint32_t(ra), v); }
constexpr uint32_t srwi(int ra, int rs, int n) { return 21u << 26 | uint32_t(rs) << 21 | uint32_t(ra) << 16 | uint32_t(32 - n) << 11 | uint32_t(n) << 6 | 31u << 1; }
constexpr uint32_t and_dot(int ra, int rs, int rb) { return X(uint32_t(rs), uint32_t(ra), uint32_t(rb), 28) | 1; }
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
	// Heads: the loader's two list reads (lis r9,...; addi r9,r9,...: list A's then list B's table), the model loader's
	// table read (lis r8,0xFFA1; slwi r5,r16,3; lwzux r6,r8,r5; lwz r7,4(r8): r16 the model, r14 the fighter), the eyes'
	// reads by costume (lbz r3,0x70(r14): their place, their two models, a third), and the texture loader's tables
	// (the CROM bank by set, a set's first place, the places for player 1's row and player 2's)
	uint32_t list_read[2];
	uint32_t loader;
	uint32_t eyes[5];
	uint32_t tex_bank, tex_start, tex_place[2];
	uint32_t head_tiles, head_bank;   // (the head set's loader 0x4D014: its first raw tile and count by costume, its bank)
	uint32_t eye_tables[3];           // (the eyes' models by costume, halfwords: the eyes' reads' tables)
	// Bodies: the hands' pieces' read (lbz r3,0x71(r14); lbz r4,0x70(r14): their table by fighter, the second outfit's
	// 0x40 on) and that table
	uint32_t hands_site, hands_table;
	// The dynamic models' copy into RAM (the joints, the head's: 0x3B2E0, from the ROM's table: its lis r6,0xFFA1 ...
	// add r6,r6,r5, with r3 the model and r4 where to)
	uint32_t dyn_copy;
	// Akira's head in the other texture row: the record fill puts 0x1C89 + side (his hair and headband made for it, not
	// in the load lists: drawn from the ROM) in the part list's head (+0x84) when he plays with his Start bit; its stw
	uint32_t akira_row_head;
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
	  REV_D_BODY, sizeof REV_D_BODY / sizeof REV_D_BODY[0], REV_D_VOICE, sizeof REV_D_VOICE / sizeof REV_D_VOICE[0],
	  { 0x5512C, 0x5514C }, 0x5490C, { 0x43088, 0x431F0, 0x4335C, 0x433A8, 0x43624 }, 0x7C640, 0x4C974, { 0x7C68C, 0x7C6BC }, 0x7C74C, 0x7C780, { 0xFFFDD55C, 0xFFFDD590, 0xFFFDD528 }, 0x57CD0, 0xFFFC91E0, 0x3B348, 0x9E30 },
	{ "vf3tb", 0xBF38, { 0x149E4, 0x149E8 }, { 0x149F4, 0x149FC }, { 0x149F8, 0x14A00 }, 0x0007ABA4, false, 0x106029, { 0x30874, 0 },
	  0xFFFC0F94, 0xFFFD3A92, 0xFFFD3B02, true,
	  TB_BODY, sizeof TB_BODY / sizeof TB_BODY[0], TB_VOICE, sizeof TB_VOICE / sizeof TB_VOICE[0],
	  { 0x5A764, 0x5A784 }, 0x5A190, { 0x48518, 0x48680, 0x487EC, 0x48838, 0x48AB4 }, 0x82830, 0x52214, { 0x8287C, 0x828AC }, 0x8293C, 0x82970, { 0x817CC, 0x81800, 0x81798 }, 0x5D0D8, 0xFFFC7CA0, 0x40158, 0xC050 },
};

const Sites *sites_for(const Profile *p)
{
	for (const Sites &s : SITES)
		if (p && strcmp(p->set, s.set) == 0) return &s;
	return nullptr;
}

struct Word { uint32_t at, known, now; };

// A side's block for a costume, as the loader (lists, models), the record stub and the hands' read decide it: rA = the
// block (HB[side][costume]) when the side is a player's and the other side neither plays a costume the block takes a
// part from nor has a look taking a part from one of the same (one place a model): the block's mask of donors against
// the other's costume and its block's mask; else 0. rC the costume, rS the side (kept); rT1-rT3 and cr0 used
void head_block(std::vector<uint32_t> &v, uint32_t base, const Sites &s, int rC, int rS, int rA, int rT1, int rT2, int rT3)
{
	constexpr int HI = int(custom::RAM_AT >> 16);
	auto at = [&] { return base + 4 * uint32_t(v.size()); };
	std::vector<size_t> to_none, to_ok;
	v.push_back(li(rA, 0));
	v.push_back(addis(rT1, 0, ha(s.playing)));
	v.push_back(lbz(rT1, lo(s.playing), rT1));
	v.push_back(srw(rT1, rT1, rS));
	v.push_back(andi_(rT1, rT1, 1));
	to_none.push_back(v.size()); v.push_back(0);           // beq none (the CPU's side)
	v.push_back(slwi(rT1, rS, 7));
	v.push_back(slwi(rT2, rC, 2));
	v.push_back(add(rT1, rT1, rT2));
	v.push_back(addis(rT1, rT1, HI));
	v.push_back(lwz(rA, int(custom::HB & 0xFFFF), rT1));
	v.push_back(cmplwi(rA, 0));
	to_ok.push_back(v.size()); v.push_back(0);             // beq end (none: rA 0)
	v.push_back(lwz(rT3, 20, rA));                         // the donors' mask
	v.push_back(xori(rT1, rS, 1));
	v.push_back(slwi(rT1, rT1, 2));
	v.push_back(addis(rT1, rT1, ha(0x102108)));
	v.push_back(lwz(rT1, lo(0x102108), rT1));             // the other side's fighter
	v.push_back(lbz(rT2, 0x70, rT1));                      // its costume
	v.push_back(srw(rT1, rT3, rT2));
	v.push_back(andi_(rT1, rT1, 1));
	const size_t nz = v.size(); v.push_back(0);            // bne none (it plays a donor)
	v.push_back(xori(rT1, rS, 1));
	v.push_back(slwi(rT1, rT1, 7));
	v.push_back(slwi(rT2, rT2, 2));
	v.push_back(add(rT1, rT1, rT2));
	v.push_back(addis(rT1, rT1, HI));
	v.push_back(lwz(rT1, int(custom::HB & 0xFFFF), rT1));
	v.push_back(cmplwi(rT1, 0));
	to_ok.push_back(v.size()); v.push_back(0);             // beq end
	v.push_back(lwz(rT1, 20, rT1));
	v.push_back(and_dot(rT1, rT1, rT3));
	to_ok.push_back(v.size()); v.push_back(0);             // beq end (no donor the same)
	const uint32_t none = at();
	v.push_back(li(rA, 0));
	const uint32_t end = at();
	for (size_t k : to_none) v[k] = bc(true, EQ, base + 4 * uint32_t(k), none);
	for (size_t k : to_ok) v[k] = bc(true, EQ, base + 4 * uint32_t(k), end);
	v[nz] = bc(false, EQ, base + 4 * uint32_t(nz), none);
}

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
	// The head: first the costume's own (its own eyes, no head this round), then a player's side's head look for it
	// when it plays (head_block below: the same choice the loader made for the lists and models): the block's record
	// (+0x64, and r3: the fill reads it on), the donor's eyes, and the donor's tiles to come
	{
		constexpr int HI = int(custom::RAM_AT >> 16);
		auto o = [](uint32_t x) { return int(x & 0xFFFF); };
		a.push_back(lbz(4, 0x70, 14));                     // r4 = costume
		a.push_back(lbz(5, 4, 14));                        // r5 = side
		a.push_back(addis(8, 4, HI));
		a.push_back(stb(4, o(custom::HEADC), 8));          // HEADC[c] = c
		a.push_back(addis(8, 5, HI));
		a.push_back(li(10, 0));
		a.push_back(stb(10, o(custom::HEADST), 8));        // HEADST[side] = 0, its tiles not in
		a.push_back(stb(10, o(custom::HEADST) + 2, 8));
		head_block(a, custom::STUBS, s, 4, 5, 9, 6, 7, 8);
		a.push_back(cmplwi(9, 0));
		const size_t h1 = a.size(); a.push_back(0);        // beq done
		a.push_back(lwz(3, 4, 9));                         // the record
		a.push_back(stw(3, 0x64, 14));
		a.push_back(lwz(7, 0, 9));                         // the donor
		a.push_back(addis(8, 4, HI));
		a.push_back(stb(7, o(custom::HEADC), 8));          // its eyes
		a.push_back(addis(8, 5, HI));
		a.push_back(addi(10, 7, 1));
		a.push_back(stb(10, o(custom::HEADST), 8));
		a[h1] = bc(true, EQ, custom::STUBS + 4 * uint32_t(h1), at());
	}
	a.push_back(b(at(), back));
	w.push_back({ s.record_store, stw(3, 0x64, 14), b(s.record_store, custom::STUBS) });
	for (size_t k = 0; k < a.size(); k++) w.push_back({ custom::STUBS + 4 * uint32_t(k), 0xFFFFFFFFu, a[k] });
	// The select's pick: Start held as the player presses it, or, for a look with its outfit (every look the match
	// wears: the outfit it was made on), that outfit whatever Start is: the game's own Start held for the side's other
	// (player 1's second, player 2's first), not for its own; whatever follows the game's (another player on that same
	// costume already, a mirror: the other outfit, the look's parts refitted to it as ever: a part that body refuses
	// comes off). r3 the side, r7 the fighter, r4/r5 the Start test's; r0, r8 free (r8 loaded before it's read)
	const uint32_t pick = custom::STUBS + 4 * uint32_t(a.size());
	std::vector<uint32_t> p;
	auto pat = [&] { return pick + 4 * uint32_t(p.size()); };
	p.push_back(rlwnm_dot(2, 4, 5, 0, 0));                 // (the word replaced: Start held)
	// the side's look for the fighter as staged taken now: its entry; its two outfits' head blocks none till the next
	// frame's start builds them (build_picks: the fighter + 1 left for it) (a fighter held, not picked again, keeps the
	// look it was picked with; r2 and cr0 kept: lwz/stw/addi only)
	{
		constexpr int HI = int(custom::RAM_AT >> 16);
		auto o = [](uint32_t x) { return int(x & 0xFFFF); };
		p.push_back(slwi(8, 3, 8));
		p.push_back(slwi(0, 7, 4));
		p.push_back(add(8, 8, 0));
		p.push_back(addis(8, 8, HI));
		for (int k = 0; k < 16; k += 4) {
			p.push_back(lwz(0, o(custom::ENTRIES_STAGE) + k, 8));
			p.push_back(stw(0, o(custom::ENTRIES) + k, 8));
		}
		p.push_back(slwi(8, 3, 7));
		p.push_back(slwi(0, 7, 2));
		p.push_back(add(8, 8, 0));
		p.push_back(addis(8, 8, HI));
		p.push_back(li(0, 0));
		for (int k : { 0, 13 * 4 }) p.push_back(stw(0, o(custom::HB) + k, 8));
		p.push_back(addis(8, 3, HI));
		p.push_back(addi(0, 7, 1));
		p.push_back(stb(0, o(custom::PICKED), 8));
	}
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
	// A mirror of two looks that want different outfits: each wears its own, whoever picks first (the owner: the match
	// follows the look). The game turns a pick to the other outfit when the other player's fighter is on the one it
	// would take (+0x70, the costume, their cursor's while they choose: the pick's own test after the Start test, and
	// the cursor's before it), so player 2's Akira A look picked while player 1's cursor rested on Akira (A) played B,
	// and player 1's Akira B look, picked next, A: both the other's. So, the other player's fighter on the costume this
	// look wants and their look for this fighter (staged: what their pick takes) wanting the other outfit, theirs is put
	// on them first (their +0x70, and the select's copy 3 before their cursor): their cursor's own test then keeps it
	// (it turns from this player's costume), and so does their pick (the Start test's mask: this pick's, a Start held
	// for the fighter only once) or their pick already made. The two outfits still differ, as the game needs to tell the
	// players apart. Their look wanting this same outfit, or theirs none (a Start held, the cursor), the game settles
	// as ever: then the outfit can differ from the preview and a part that body refuses comes off. Only the looks staged
	// and the picks decide it, so both sides of a match agree. (Revision D's select, read for it; Team Battle's as made)
	if (!s.tb) {
		constexpr uint32_t OBJ = 0x102108, SEL = 0x108042;   // (each side's fighter; player 1's pick, player 2's 0x80 on)
		struct Skip { size_t at; bool set; Cond c; };
		std::vector<Skip> skips;
		auto skip = [&](bool set, Cond c) { skips.push_back({ p.size(), set, c }); p.push_back(0); };
		auto other_obj = [&] {
			p.push_back(xori(8, 3, 1));
			p.push_back(slwi(8, 8, 2));
			p.push_back(addis(8, 8, ha(OBJ)));
			p.push_back(lwz(8, lo(OBJ), 8));
		};
		p.push_back(mulli(0, 0, 13));
		p.push_back(add(0, 0, 7));                         // r0: the costume this look wants
		other_obj();
		p.push_back(lbz(8, 0x70, 8));
		p.push_back(cmplw(8, 0));
		skip(false, EQ);                                   // bne: the other player's fighter isn't on it
		p.push_back(xori(8, 3, 1));
		p.push_back(slwi(8, 8, 4));
		p.push_back(add(8, 8, 7));
		p.push_back(slwi(8, 8, 4));
		p.push_back(addis(8, 8, ha(custom::ENTRIES_STAGE)));   // their look for this fighter, as staged
		p.push_back(lbz(0, lo(custom::ENTRIES_STAGE) + custom::E_FLAGS, 8));
		p.push_back(andi_(0, 0, 1));
		skip(true, EQ);                                    // beq: none
		p.push_back(lbz(0, lo(custom::ENTRIES_STAGE) + custom::E_OUTFIT, 8));
		p.push_back(cmplwi(0, 1));
		skip(true, GT);                                    // bgt: theirs as made
		p.push_back(mulli(0, 0, 13));
		p.push_back(add(0, 0, 7));                         // r0: the costume their look wants
		other_obj();
		p.push_back(lbz(8, 0x70, 8));
		p.push_back(cmplw(8, 0));
		skip(true, EQ);                                    // beq: the same one as this look's (the game's to settle)
		other_obj();
		p.push_back(stb(0, 0x70, 8));                      // theirs put on them
		p.push_back(xori(8, 3, 1));
		p.push_back(slwi(8, 8, 7));
		p.push_back(addis(8, 8, ha(SEL)));
		p.push_back(stb(0, lo(SEL), 8));                   // (and the select's copy)
		const uint32_t back = pat();
		for (const Skip &k : skips) p[k.at] = bc(k.set, k.c, pick + 4 * uint32_t(k.at), back);
		// (this look's outfit again)
		p.push_back(slwi(8, 3, 4));
		p.push_back(add(8, 8, 7));
		p.push_back(slwi(8, 8, 4));
		p.push_back(addis(8, 8, ha(custom::ENTRIES)));
		p.push_back(lbz(0, lo(custom::ENTRIES) + custom::E_OUTFIT, 8));
	}
	p.push_back(xor_(0, 0, 3));                            // (1: the side's other outfit)
	p.push_back(rlwinm(2, 0, 31, 0, 0));                   // Start held for the side's other, not for its own: the look's
	                                                       // outfit whatever Start is (the outfit it was made on)
	const uint32_t done = pat();
	p[d1] = bc(true, EQ, pick + 4 * uint32_t(d1), done);
	p[d2] = bc(true, GT, pick + 4 * uint32_t(d2), done);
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
	for (size_t i = 0; i < s.body_count; i++) if (s.body[i] != s.hands_site) redirect(s.body[i], custom::BODY);
	for (size_t i = 0; i < s.voice_count; i++) redirect(s.voice[i], custom::VOICE);
	if (!known) return {};
	// The hit spheres: by costume (+0x70) from the table the stub fills
	const int reg[2] = { 22, 23 }, obj[2] = { 14, 15 };
	for (int i = 0; i < 2; i++) {
		w.push_back({ s.sphere_lbz[i], lbz(reg[i], 0x71, obj[i]), lbz(reg[i], 0x70, obj[i]) });
		w.push_back({ s.sphere_addis[i], addis(reg[i], reg[i], ha(s.sphere_table)), addis(reg[i], reg[i], ha(custom::SPHERES)) });
		w.push_back({ s.sphere_addi[i], addi(reg[i], reg[i], lo(s.sphere_table)), addi(reg[i], reg[i], lo(custom::SPHERES)) });
	}
	// Heads. The loader's lists: a side's head look's (head_block) or the ROM's; lis r9 of each table to a stub that
	// gives r4 and returns to the code after the table's lwzx (r3, r5-r10 free there: set before they're read)
	for (int i = 0; i < 2; i++) {
		const uint32_t site = s.list_read[i], rom = i ? s.list_b : s.list_a;
		if (s_word(site) != addis(9, 0, ha(rom)) || s_word(site + 4) != addi(9, 9, lo(rom))) return {};
		std::vector<uint32_t> q;
		const uint32_t q0 = r;
		q.push_back(lbz(5, 4, 14));
		head_block(q, q0, s, 17, 5, 9, 6, 7, 8);
		q.push_back(cmplwi(9, 0));
		const size_t d = q.size(); q.push_back(0);         // beq the ROM's
		q.push_back(lwz(4, i ? 12 : 8, 9));
		q.push_back(b(q0 + 4 * uint32_t(q.size()), site + 16));
		q[d] = bc(true, EQ, q0 + 4 * uint32_t(d), q0 + 4 * uint32_t(q.size()));
		q.push_back(slwi(6, 17, 2));
		q.push_back(addis(6, 6, int(custom::RAM_AT >> 16)));
		q.push_back(lwz(4, int((i ? custom::DEF_B : custom::DEF_A) & 0xFFFF), 6));
		q.push_back(b(q0 + 4 * uint32_t(q.size()), site + 16));
		w.push_back({ site, addis(9, 0, ha(rom)), b(site, q0) });
		for (size_t k = 0; k < q.size(); k++) w.push_back({ q0 + 4 * uint32_t(k), 0xFFFFFFFFu, q[k] });
		r += 4 * uint32_t(q.size());
	}
	// The model loader: a model the side's head look has in RAM from there (its size and place), else the ROM's table
	{
		const uint32_t L = s.loader;
		const uint32_t was[4] = { addis(8, 0, -0x5F), slwi(5, 16, 3), X(6, 8, 5, 55), lwz(7, 4, 8) };   // (lwzux r6,r8,r5)
		std::vector<uint32_t> q;
		const uint32_t q0 = r;
		auto qat = [&] { return q0 + 4 * uint32_t(q.size()); };
		q.push_back(lbz(5, 4, 14));
		q.push_back(lbz(10, 0x70, 14));
		head_block(q, q0, s, 10, 5, 9, 6, 7, 8);
		q.push_back(cmplwi(9, 0));
		const size_t d1 = q.size(); q.push_back(0);        // beq the ROM's
		q.push_back(lwz(8, 16, 9));                        // the block's models
		const uint32_t loop = qat();
		q.push_back(lhz(5, 0, 8));
		q.push_back(cmplwi(5, 0xFFFF));
		const size_t d2 = q.size(); q.push_back(0);        // beq the ROM's
		q.push_back(cmplw(5, 16));
		const size_t f1 = q.size(); q.push_back(0);        // beq found
		q.push_back(addi(8, 8, 12));
		q.push_back(b(qat(), loop));
		const uint32_t found = qat();
		q.push_back(lwz(6, 4, 8));
		q.push_back(lwz(7, 8, 8));
		q.push_back(addis(7, 7, 0x100));                   // (the copy adds 0xFEFFFFFC: the RAM address less 4)
		q.push_back(b(qat(), L + 0x14));
		const uint32_t rom = qat();
		for (uint32_t k : was) q.push_back(k);
		q.push_back(b(qat(), L + 0x10));
		q[d1] = bc(true, EQ, q0 + 4 * uint32_t(d1), rom);
		q[d2] = bc(true, EQ, q0 + 4 * uint32_t(d2), rom);
		q[f1] = bc(true, EQ, q0 + 4 * uint32_t(f1), found);
		for (int k = 0; k < 4; k++) if (s_word(L + 4 * uint32_t(k)) != was[k]) return {};
		w.push_back({ L, was[0], b(L, q0) });
		for (size_t k = 0; k < q.size(); k++) w.push_back({ q0 + 4 * uint32_t(k), 0xFFFFFFFFu, q[k] });
		r += 4 * uint32_t(q.size());
	}
	// The eyes by the head's costume: lbz r3,0x70(r14); oris r3,r3,0x7F; lbz r3,HEADC(r3)
	for (uint32_t site : s.eyes) {
		if (s_word(site) != lbz(3, 0x70, 14)) return {};
		const uint32_t q[4] = { lbz(3, 0x70, 14), D(25, 3, 3, int32_t(custom::RAM_AT >> 16)), lbz(3, int(custom::HEADC & 0xFFFF), 3), b(r + 12, site + 4) };
		w.push_back({ site, lbz(3, 0x70, 14), b(site, r) });
		for (int k = 0; k < 4; k++) w.push_back({ r + 4 * uint32_t(k), 0xFFFFFFFFu, q[k] });
		r += 16;
	}
	// Akira's head for the other texture row (0x1C89 + side, when his Start bit is set): not under a borrowed head (the
	// costume's HEADC another's: the block's record put the donor's head in +0x84; Akira's own hair and headband were
	// drawn over it, on the side where his Start bit swaps the row: player 2's in the preview). r3, r4 free there
	{
		const uint32_t site = s.akira_row_head;
		if (s_word(site) != stw(6, 0x84, 14)) return {};
		const uint32_t q[7] = { lbz(3, 0x70, 14), addis(4, 3, int(custom::RAM_AT >> 16)), lbz(4, int(custom::HEADC & 0xFFFF), 4), cmplw(4, 3),
		                        bc(false, EQ, r + 16, r + 24), stw(6, 0x84, 14), b(r + 24, site + 4) };
		w.push_back({ site, stw(6, 0x84, 14), b(site, r) });
		for (int k = 0; k < 7; k++) w.push_back({ r + 4 * uint32_t(k), 0xFFFFFFFFu, q[k] });
		r += 28;
	}
	// The dynamic models' copies (their template in RAM, its polygons' places what's drawn each frame): a model either
	// side's block has in RAM from there (one place a model: a donor is on one side), else the ROM's. r19-r26 free there
	// (saved, and loaded before they're read)
	{
		const uint32_t site = s.dyn_copy;
		const uint32_t was[8] = { addis(6, 0, -0x5F), slwi(3, 3, 3), add(6, 6, 3), lwz(7, 0, 6), lwz(6, 4, 6), slwi(7, 7, 2), slwi(6, 6, 2), add(6, 6, 5) };
		for (int k = 0; k < 8; k++) if (s_word(site + 4 * uint32_t(k)) != was[k]) return {};
		if (s_word(site + 32) != add(7, 4, 7) || s_word(site + 36) != lwz(19, 0, 6)) return {};
		std::vector<uint32_t> q;
		const uint32_t q0 = r;
		auto qat = [&] { return q0 + 4 * uint32_t(q.size()); };
		q.push_back(li(20, 0));
		const uint32_t side_loop = qat();
		q.push_back(slwi(21, 20, 2));
		q.push_back(addis(21, 21, ha(0x102108)));
		q.push_back(lwz(21, lo(0x102108), 21));               // the side's fighter
		q.push_back(srwi(22, 21, 16));
		q.push_back(addi(22, 22, -0x10));
		q.push_back(cmplwi(22, 0x10));
		const size_t n0 = q.size(); q.push_back(0);           // bge next (not one: 0x100000-0x1FFFFF)
		q.push_back(lbz(22, 0x70, 21));
		head_block(q, q0, s, 22, 20, 23, 24, 25, 26);
		q.push_back(cmplwi(23, 0));
		const size_t n1 = q.size(); q.push_back(0);           // beq next
		q.push_back(lwz(24, 16, 23));
		const uint32_t search = qat();
		q.push_back(lhz(25, 0, 24));
		q.push_back(cmplwi(25, 0xFFFF));
		const size_t n2 = q.size(); q.push_back(0);           // beq next
		q.push_back(cmplw(25, 3));
		const size_t f1 = q.size(); q.push_back(0);           // beq found
		q.push_back(addi(24, 24, 12));
		q.push_back(b(qat(), search));
		const uint32_t found = qat();
		q.push_back(lwz(7, 4, 24));
		q.push_back(lwz(6, 8, 24));
		q.push_back(slwi(7, 7, 2));
		q.push_back(b(qat(), site + 32));                     // (add r7,r4,r7; the copy)
		const uint32_t next = qat();
		q.push_back(addi(20, 20, 1));
		q.push_back(cmplwi(20, 2));
		q.push_back(bc(true, LT, qat(), side_loop));
		for (uint32_t k : was) q.push_back(k);                // the ROM's
		q.push_back(b(qat(), site + 32));
		q[n0] = bc(false, LT, q0 + 4 * uint32_t(n0), next);
		q[n1] = bc(true, EQ, q0 + 4 * uint32_t(n1), next);
		q[n2] = bc(true, EQ, q0 + 4 * uint32_t(n2), next);
		q[f1] = bc(true, EQ, q0 + 4 * uint32_t(f1), found);
		w.push_back({ site, was[0], b(site, q0) });
		for (size_t k = 0; k < q.size(); k++) w.push_back({ q0 + 4 * uint32_t(k), 0xFFFFFFFFu, q[k] });
		r += 4 * uint32_t(q.size());
	}
	// The hands' pieces by the upper body's costume: r4 = the block's upper body (else the costume), r3 its fighter (r5-r10
	// and cr0 free: set before they're read)
	{
		const uint32_t site = s.hands_site;
		if (s_word(site) != lbz(3, 0x71, 14) || s_word(site + 4) != lbz(4, 0x70, 14)) return {};
		std::vector<uint32_t> q;
		const uint32_t q0 = r;
		q.push_back(lbz(4, 0x70, 14));
		q.push_back(lbz(5, 4, 14));
		head_block(q, q0, s, 4, 5, 9, 6, 7, 8);
		q.push_back(cmplwi(9, 0));
		q.push_back(bc(true, EQ, q0 + 4 * uint32_t(q.size()), q0 + 4 * uint32_t(q.size() + 2)));
		q.push_back(lwz(4, 24, 9));
		q.push_back(mr(3, 4));
		q.push_back(cmplwi(4, 13));
		q.push_back(bc(true, LT, q0 + 4 * uint32_t(q.size()), q0 + 4 * uint32_t(q.size() + 2)));
		q.push_back(addi(3, 4, -13));
		q.push_back(b(q0 + 4 * uint32_t(q.size()), site + 8));
		w.push_back({ site, lbz(3, 0x71, 14), b(site, q0) });
		for (size_t k = 0; k < q.size(); k++) w.push_back({ q0 + 4 * uint32_t(k), 0xFFFFFFFFu, q[k] });
		r += 4 * uint32_t(q.size());
	}
	// The joints' tasks' start (joint_entries): each lwz r29,0(r28) that reads a joint's entry (r28; r14 the fighter),
	// with lwz r29,0(r29); cmpwi r29,0 after it and its joints' count, 2 or 3, before the build (Revision D 0x38304, 0x38408): the side's block for the costume, past its
	// copies' list, its entries (the ROM's, ours, ours' routine); r28 and r30 ours where it's one of them. r3 free (set on both ways on), r20-r26 kept
	// on the stack, cr0 set again after
	{
		std::vector<uint32_t> sites;
		for (uint32_t a = 0x30000; a < 0x48000 && sites.size() < 3; a += 4)
			if (s_word(a) == lwz(29, 0, 28) && s_word(a + 4) == lwz(29, 0, 29) && s_word(a + 8) == 0x2C1D0000u &&   // (cmpwi r29,0)
			    s_word(a + 0x24) == addi(28, 28, 4) && (s_word(a + 0x34) == li(3, 2) || s_word(a + 0x34) == li(3, 3)) && (s_word(a + 0x38) & 0xFC000003u) == 0x48000001u)
				sites.push_back(a);   // (the joints' two: their models two or three, li r3,2 or 3; bl the build; not the others' tasks)
		if (sites.size() != 2) return {};
		for (uint32_t site : sites) {
			std::vector<uint32_t> q;
			const uint32_t q0 = r;
			auto qat = [&] { return q0 + 4 * uint32_t(q.size()); };
			q.push_back(addi(1, 1, -0x30));
			for (int k = 0; k < 7; k++) q.push_back(stw(20 + k, 8 + 4 * k, 1));
			q.push_back(lbz(22, 0x70, 14));
			q.push_back(lbz(20, 4, 14));
			head_block(q, q0, s, 22, 20, 23, 24, 25, 26);
			q.push_back(cmplwi(23, 0));
			const size_t n0 = q.size(); q.push_back(0);   // beq done
			q.push_back(lwz(24, 16, 23));                  // the copies' list
			const uint32_t walk = qat();
			q.push_back(lhz(25, 0, 24));
			q.push_back(cmplwi(25, 0xFFFF));
			const size_t n1 = q.size(); q.push_back(0);   // beq pairs
			q.push_back(addi(24, 24, 12));
			q.push_back(b(qat(), walk));
			const uint32_t pairs = qat();
			q.push_back(addi(24, 24, 4));
			const uint32_t look = qat();
			q.push_back(lwz(25, 0, 24));
			q.push_back(cmplwi(25, 0));
			const size_t n2 = q.size(); q.push_back(0);   // beq done
			q.push_back(cmplw(25, 28));
			const size_t n3 = q.size(); q.push_back(0);   // beq hit
			q.push_back(addi(24, 24, 12));
			q.push_back(b(qat(), look));
			const uint32_t hit = qat();
			q.push_back(lwz(28, 4, 24));
			q.push_back(lwz(30, 8, 24));   // (its routine too: r30, set just before the site by each task's start)
			const uint32_t done = qat();
			for (int k = 0; k < 7; k++) q.push_back(lwz(20 + k, 8 + 4 * k, 1));
			q.push_back(addi(1, 1, 0x30));
			q.push_back(lwz(29, 0, 28));
			q.push_back(b(qat(), site + 4));
			q[n0] = bc(true, EQ, q0 + 4 * uint32_t(n0), done);
			q[n1] = bc(true, EQ, q0 + 4 * uint32_t(n1), pairs);
			q[n2] = bc(true, EQ, q0 + 4 * uint32_t(n2), done);
			q[n3] = bc(true, EQ, q0 + 4 * uint32_t(n3), hit);
			w.push_back({ site, lwz(29, 0, 28), b(site, q0) });
			for (size_t k = 0; k < q.size(); k++) w.push_back({ q0 + 4 * uint32_t(k), 0xFFFFFFFFu, q[k] });
			r += 4 * uint32_t(q.size());
		}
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
		if (!custom_words.empty()) custom::clear_ram(*this);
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
				custom::restore_ram(*this);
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
	custom_ram.assign(custom::RAM_END - custom::CUSTOM_LO, 0);
	custom::clear_ram(*this);
	custom::reset_spheres(*this);
	return int(custom_words.size());
}

namespace custom {

namespace {
// (the board's copy too, custom_ram: what a reset puts back)
void put8(Model3 &b, uint32_t a, uint8_t v)
{
	b.ram[a ^ 3] = v;
	if (b.custom_ram.size() == RAM_END - CUSTOM_LO) b.custom_ram[(a - CUSTOM_LO) ^ 3] = v;
}
void put16(Model3 &b, uint32_t a, uint16_t v) { put8(b, a, uint8_t(v >> 8)); put8(b, a + 1, uint8_t(v)); }
void put32(Model3 &b, uint32_t a, uint32_t v) { for (int k = 0; k < 4; k++) put8(b, a + uint32_t(k), uint8_t(v >> (24 - 8 * k))); }
} // namespace

void restore_ram(Model3 &b)
{
	if (b.custom_ram.size() != RAM_END - CUSTOM_LO || b.ram.size() < RAM_END) return;
	memcpy(&b.ram[CUSTOM_LO], b.custom_ram.data(), DURAL_LO - CUSTOM_LO);
	memcpy(&b.ram[DURAL_HI], b.custom_ram.data() + (DURAL_HI - CUSTOM_LO), RAM_END - DURAL_HI);
}
void clear_ram(Model3 &b)
{
	if (b.ram.size() < RAM_END) return;
	std::fill(b.ram.begin() + CUSTOM_LO, b.ram.begin() + DURAL_LO, 0);
	std::fill(b.ram.begin() + DURAL_HI, b.ram.begin() + RAM_END, 0);
}

namespace {
uint8_t ram8(const Model3 &b, uint32_t a);
void write_parts(Model3 &board, const Sites &s, int side, int buf, const Look (&looks)[fighter_look::FIGHTERS]);
// (a side's blocks into the buffer its pick hasn't taken, then taken: the looks given)
void build_side(Model3 &board, int side, const Look (&looks)[fighter_look::FIGHTERS])
{
	const Sites *s = sites_for(board.profile);
	if (!s) return;
	const int buf = 1 - (ram8(board, STAGE_BUF + 2 + uint32_t(side)) & 1);
	write_parts(board, *s, side, buf, looks);
	put8(board, STAGE_BUF + 2 + uint32_t(side), uint8_t(buf));
}
}

void write_looks(Model3 &board, int side, const Look (&looks)[fighter_look::FIGHTERS], bool now)
{
	if (board.ram.size() < RAM_END || side < 0 || side > 1) return;
	// its entries staged (now: taken too, and every look's blocks built)
	for (int f = 0; f < 16; f++) {
		const uint32_t e = ENTRIES_STAGE + uint32_t(side * 16 + f) * ENTRY;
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
		put8(board, e + E_HEAD, l.head >= 0 && l.head < fighter_look::COSTUMES ? uint8_t(l.head) : 0xFF);
		put8(board, e + E_UPPER, l.upper >= 0 && l.upper < fighter_look::COSTUMES ? uint8_t(l.upper) : 0xFF);
		put8(board, e + E_LOWER, l.lower >= 0 && l.lower < fighter_look::COSTUMES ? uint8_t(l.lower) : 0xFF);
	}
	if (now) {
		for (uint32_t k = 0; k < 16 * ENTRY; k++) put8(board, ENTRIES + uint32_t(side) * 16 * ENTRY + k, ram8(board, ENTRIES_STAGE + uint32_t(side) * 16 * ENTRY + k));
		put8(board, PICKED + uint32_t(side), 0);
		build_side(board, side, looks);
	}
}

void clear_looks(Model3 &board)
{
	if (board.ram.size() < RAM_END) return;
	for (uint32_t a = ENTRIES; a < ENTRIES + 2 * 16 * ENTRY; a++) put8(board, a, 0);
	for (uint32_t a = HB; a < HB + 256; a++) put8(board, a, 0);
	for (uint32_t a = ENTRIES_STAGE; a < ENTRIES_STAGE + 2 * 16 * ENTRY; a++) put8(board, a, 0);
	for (uint32_t a = HB_STAGE; a < HB_STAGE + 256; a++) put8(board, a, 0);
	put8(board, PICKED, 0), put8(board, PICKED + 1, 0);
}

void build_picks(Model3 &board)
{
	if (board.ram.size() < RAM_END) return;
	for (int side = 0; side < 2; side++) {
		const uint8_t p = ram8(board, PICKED + uint32_t(side));
		if (!p) continue;
		put8(board, PICKED + uint32_t(side), 0);
		if (p > fighter_look::FIGHTERS) continue;
		// the fighter's look as its pick took it (its entry: write_looks' fields back), the others none
		const int f = p - 1;
		const uint32_t e = ENTRIES + uint32_t(side * 16 + f) * ENTRY;
		Look looks[fighter_look::FIGHTERS];
		if (ram8(board, e + E_FLAGS) & 1) {
			Look &l = looks[f];
			auto field = [&](uint32_t k) { const uint8_t v = ram8(board, e + k); return v == 0xFF ? fighter_look::OWN : int8_t(v); };
			auto colour = [&](uint32_t k) { const uint16_t v = uint16_t(ram8(board, e + k) << 8 | ram8(board, e + k + 1)); return v & 0x8000 ? fighter_look::from555(v & 0x7FFF) : 0u; };
			l.moves = field(E_MOVES), l.outfit = field(E_OUTFIT), l.voice = field(E_VOICE);
			l.head = field(E_HEAD), l.upper = field(E_UPPER), l.lower = field(E_LOWER);
			l.clothes = colour(E_CLOTHES), l.skin = colour(E_SKIN), l.hair = colour(E_HAIR);
		}
		build_side(board, side, looks);
	}
}

// ---- the colours ----

namespace {

enum Group : uint8_t { G_NONE, G_BODY, G_HEAD, G_HAIR, G_EYES, G_HAIR4, G_CLOTH, G_SKIN };   // (G_HAIR4: hair in 4-bit RGBA texels; G_CLOTH: no skin; G_SKIN: all skin)
struct Rect { uint16_t x, y, w, h; uint8_t group; };

// The hair, by each costume's own textures (the owner, 19 Nov: a hair colour makes every fighter's hair that colour, black,
// white or blond, and never takes hair for skin). A head's textures hold its face and its hair together (the face, the
// back of the head, its side), so which texel is which is learnt per costume from places that are surely one or the
// other, picked by eye on every costume's textures (logical x, y in the first band; the second outfit's the first's
// unless listed): 'A' a texture wholly hair (recoloured as hair whatever its colour, and a hair sample), 'h' a hair
// sample, 's' a skin sample, 'M' a place of the head's the lists don't name (drawn by models the game draws straight
// from the ROM: Akira's hair), 'N' a place of the head's left as it is (Kage's hood and mask, Wolf's face paint, Lau's
// collar, Pai's second outfit's ornaments), 'E' an eye's texture (its skin only), 'C' a cloth texture with no skin in it
// (Aoi's kimono: its flowers' warm pinks are her pale skin's colours), 'K' a texture wholly skin (Aoi's fingers: pink, hue
// 335-360, with a near-white nail, none of it skin by colour: her nails stayed pale under a skin colour), 'R' a texture wholly hair in 4-bit RGBA texels (Akira's first outfit's
// spikes, drawn straight from the ROM: Revision D's; Team Battle's Akira has 16-bit hair there). The rest of the head's textures: each texel by how near its colour is to
// the hair's and the skin's samples, then smoothed over its neighbours (one costume's hair is another's skin colour)
struct HairPlace { char kind; uint16_t x, y, w, h; };
struct HairPlaces { int costume; std::vector<HairPlace> v; };
const HairPlaces HAIR_PLACES[] = {
	{ 0, { { 'E', 768, 192, 64, 64 }, { 'R', 640, 128, 128, 64 }, { 'M', 256, 0, 128, 256 }, { 'h', 272, 32, 96, 96 }, { 'A', 776, 8, 112, 112 }, { 'h', 528, 16, 48, 64 }, { 's', 416, 128, 64, 48 }, { 's', 420, 40, 56, 24 }, { 's', 280, 200, 64, 40 } } },
	{ 1, { { 'E', 896, 128, 64, 64 }, { 'A', 768, 0, 128, 256 }, { 'h', 584, 8, 48, 96 }, { 'A', 896, 0, 64, 128 }, { 'h', 400, 48, 96, 64 }, { 'h', 272, 8, 96, 16 }, { 's', 272, 140, 96, 48 } } },
	{ 2, { { 'E', 768, 128, 64, 64 }, { 'A', 768, 0, 128, 128 }, { 'h', 528, 16, 96, 48 }, { 'h', 420, 40, 56, 64 }, { 'A', 960, 0, 64, 256 }, { 'A', 1152, 0, 128, 256 }, { 'A', 896, 128, 64, 128 }, { 'h', 400, 32, 96, 64 }, { 's', 272, 170, 96, 48 }, { 's', 400, 160, 96, 64 } } },
	{ 3, { { 'E', 960, 0, 64, 64 }, { 'h', 272, 0, 96, 24 }, { 's', 272, 110, 96, 48 }, { 'N', 384, 0, 384, 256 }, { 'N', 832, 0, 192, 256 } } },
	{ 4, { { 'E', 576, 192, 64, 64 }, { 'A', 832, 0, 64, 64 }, { 'h', 392, 16, 48, 48 }, { 'N', 512, 0, 256, 128 }, { 'A', 512, 128, 128, 64 }, { 's', 270, 100, 32, 32 }, { 's', 346, 100, 32, 32 }, { 's', 296, 200, 64, 32 } } },
	{ 5, { { 'E', 1216, 192, 64, 64 }, { 'h', 272, 16, 96, 96 }, { 'A', 768, 0, 128, 128 }, { 's', 272, 150, 96, 64 }, { 's', 400, 100, 24, 24 } } },
	{ 6, { { 'E', 768, 128, 64, 64 }, { 'A', 768, 0, 256, 128 }, { 'h', 400, 16, 96, 64 }, { 's', 264, 100, 32, 40 }, { 's', 350, 100, 32, 40 }, { 's', 400, 170, 96, 64 } } },
	{ 7, { { 'E', 1152, 192, 64, 64 }, { 'h', 400, 16, 96, 96 }, { 'h', 576, 24, 48, 40 }, { 'A', 776, 16, 112, 88 }, { 'h', 432, 16, 32, 24 }, { 'h', 590, 24, 40, 24 }, { 's', 272, 140, 96, 48 }, { 's', 400, 170, 96, 64 }, { 'N', 256, 56, 128, 60 } } },
	{ 20, { { 'E', 768, 192, 64, 64 }, { 'h', 400, 16, 96, 96 }, { 'h', 576, 24, 48, 40 }, { 'A', 776, 16, 112, 88 }, { 'h', 432, 16, 32, 24 }, { 'h', 590, 24, 40, 24 }, { 's', 272, 140, 96, 48 }, { 's', 400, 170, 96, 64 }, { 'N', 256, 56, 128, 60 } } },
	{ 18, { { 'h', 272, 16, 96, 96 }, { 'A', 768, 0, 128, 128 }, { 's', 272, 150, 96, 64 }, { 's', 400, 100, 24, 24 } } },
	{ 8, { { 'E', 768, 192, 64, 64 }, { 'A', 768, 0, 128, 128 }, { 'A', 640, 128, 128, 128 }, { 'h', 528, 96, 96, 128 }, { 's', 272, 8, 96, 40 }, { 's', 656, 16, 96, 96 } } },
	{ 10, { { 'E', 640, 0, 64, 64 }, { 'E', 640, 192, 64, 64 }, { 'A', 384, 0, 64, 128 }, { 'h', 400, 136, 96, 64 }, { 'h', 272, 8, 96, 24 }, { 's', 272, 100, 96, 64 }, { 's', 656, 140, 40, 80 } } },
	{ 11, { { 'E', 1216, 128, 64, 64 }, { 'K', 576, 512, 64, 64 }, { 'C', 0, 512, 256, 256 }, { 'C', 256, 512, 256, 256 }, { 'C', 1792, 0, 256, 256 }, { 'C', 640, 640, 128, 128 }, { 'C', 640, 512, 64, 128 }, { 'M', 384, 128, 128, 128 }, { 'A', 512, 0, 256, 128 }, { 'A', 512, 128, 256, 128 }, { 'A', 256, 128, 128, 128 }, { 'A', 768, 128, 128, 128 }, { 'A', 1024, 0, 128, 256 }, { 'h', 784, 16, 96, 40 }, { 's', 272, 8, 64, 32 }, { 's', 272, 96, 48, 24 }, { 's', 392, 140, 48, 48 } } },
	{ 12, { { 'E', 1216, 128, 64, 64 }, { 'h', 528, 16, 96, 96 }, { 'h', 656, 16, 96, 96 }, { 's', 336, 140, 64, 48 }, { 's', 300, 200, 96, 40 } } },
	{ 16, { { 'E', 384, 128, 64, 64 }, { 'h', 400, 16, 48, 96 }, { 'h', 528, 16, 160, 48 }, { 'A', 896, 0, 128, 192 }, { 's', 272, 140, 96, 48 }, { 's', 784, 180, 64, 48 } } },
	{ 19, { { 'E', 768, 128, 64, 64 }, { 'A', 768, 0, 256, 128 }, { 'h', 400, 16, 96, 64 }, { 's', 264, 100, 32, 40 }, { 's', 350, 100, 32, 40 }, { 's', 400, 170, 96, 64 }, { 'N', 768, 192, 256, 64 }, { 'N', 896, 128, 128, 64 } } },
};
const std::vector<HairPlace> &hair_places(int c)
{
	static const std::vector<HairPlace> none;
	for (const HairPlaces &h : HAIR_PLACES) if (h.costume == c) return h.v;
	for (const HairPlaces &h : HAIR_PLACES) if (h.costume == c % 13) return h.v;
	return none;
}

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
		i += 7 + uint32_t(count - SHARED[h[0] & 0xF]) * 4;
	}
}

// A costume's texture places by group (from its record and load lists in the ROM), the hair's first, the body's last
// (where they share a place the body's wins)
const std::vector<Rect> &costume_rects(const Model3 &b, const Sites &s, int c)
{
	static std::mutex lock;   // (the game's board and Customize's preview each on a thread of its own: head_colours' way)
	static std::vector<Rect> cache[2][fighter_look::COSTUMES];
	static bool done[2][fighter_look::COSTUMES];
	const int pi = s.tb ? 1 : 0;
	std::lock_guard<std::mutex> g(lock);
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
	std::vector<uint32_t> eyes;
	for (uint32_t o = 0x2C; o < 0x36; o += 2) eyes.push_back(o & 2 ? b.peek32(rec + o - 2) & 0xFFFF : b.peek32(rec + o) >> 16);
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
	// the hands' pieces (their table by fighter, the second outfit's 0x40 on: the fingers drawn as the hand closes; not
	// in the record: left out, Taka-Arashi's fingers kept their skin under a skin colour)
	if (const uint32_t hl = b.peek32(s.hands_table + 4 * uint32_t(c % 13)))
		for (uint32_t k = 0; k < 32; k++) {
			const uint32_t a = hl + (c >= 13 ? 0x40 : 0) + 2 * k;
			const uint32_t v = b.peek32(a & ~3u) >> (a & 2 ? 0 : 16) & 0xFFFF;
			if (v != 0xFFFF && v && !has(body, v)) body.push_back(v);
		}
	// (the rest of the load lists' pieces: the head's when their textures are in the head's tiles, else the body's
	// (cloth pieces: an apron, a sash); the hair's first, the body's last, so where they share a place the body's wins)
	std::vector<Rect> heads;
	for (uint32_t id : head) model_rects(b, id, G_HEAD, heads);
	// (the head's teeth, its one 32 x 128 texture, as they are; its eyes apart: not hair)
	heads.erase(std::remove_if(heads.begin(), heads.end(), [](const Rect &r) { return r.w == 32 && r.h == 128; }), heads.end());
	for (uint32_t id : eyes) model_rects(b, id, G_EYES, heads);
	const uint16_t rowbit = c >= 13 ? 256 : 0;
	for (const HairPlace &p : hair_places(c)) if (p.kind == 'M') heads.push_back({ p.x, uint16_t(p.y | rowbit), p.w, p.h, G_HEAD });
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
			// (on the head's tiles: hair, eyes or a band, each texel by its colour as the head's own: Lau's and Jacky's
			// eyes are such pieces)
			for (Rect &r : m) { r.group = hair ? G_HEAD : G_BODY; (hair ? out : rest).push_back(r); }
		}
	out.insert(out.end(), heads.begin(), heads.end());
	out.insert(out.end(), rest.begin(), rest.end());
	// (the body's pieces textured from the head's textures, Taka-Arashi's neck from his face's: those places the head's, so
	// the hair drawn there takes the hair's colour; with the body's winning there it kept its own, the owner's Blanka)
	std::vector<Rect> bodies;
	for (uint32_t id : body) model_rects(b, id, G_BODY, bodies);
	auto on_head = [&](const Rect &r) {   // (its texels the head's own: overlapping a head's texture, not merely its tile)
		for (const Rect &h : heads) if (r.x < h.x + h.w && h.x < r.x + r.w && r.y < h.y + h.h && h.y < r.y + r.h) return true;
		return false;
	};
	for (Rect &r : bodies) if (on_head(r)) r.group = G_HEAD;
	out.insert(out.end(), bodies.begin(), bodies.end());
	// (the textures wholly hair last: they win, Sarah's ponytail's in the body's places)
	for (const HairPlace &p : hair_places(c)) if (p.kind == 'A') out.push_back({ p.x, uint16_t(p.y | rowbit), p.w, p.h, G_HAIR });
	for (const HairPlace &p : hair_places(c)) if (p.kind == 'E') out.push_back({ p.x, uint16_t(p.y | rowbit), p.w, p.h, G_EYES });
	for (const HairPlace &p : hair_places(c)) if (p.kind == 'C') out.push_back({ p.x, uint16_t(p.y | rowbit), p.w, p.h, G_CLOTH });
	for (const HairPlace &p : hair_places(c)) if (p.kind == 'K') out.push_back({ p.x, uint16_t(p.y | rowbit), p.w, p.h, G_SKIN });
	if (!s.tb) for (const HairPlace &p : hair_places(c)) if (p.kind == 'R') out.push_back({ p.x, uint16_t(p.y | rowbit), p.w, p.h, G_HAIR4 });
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
// (a fighter's skin as saturated as its face's: Jeffry's dark skin is a deep orange, saturation 0.75-0.88 against the
// others' 0.25-0.6 (their faces' middle), so with the others' bound his arms and chest were taken as clothes (blue under
// a blue clothes colour). The bound by fighter: its face's middle saturation + 0.15, at least 0.72 (Wolf's second
// outfit's orange shirt, 0.75-0.9, stays clothes))
float skin_s_max(int costume) { return costume % 13 == 5 ? 0.95f : 0.72f; }
// (and on the head's tiles, its hue from: Wolf's red hair is hue 5-9, his face's skin 13-21: from 6 his hair's strands
// were taken as skin, green under the owner's Blanka skin; his body's skin, with no hair to tell from, keeps 6: its shadows
// go down to 8)
float skin_h_min(int costume, bool head) { return head && costume % 13 == 7 ? 10.0f : 6.0f; }
bool skin_like(const Rgb &c, int costume, bool head = false)
{
	const Hsv k = hsv(c);
	// (Aoi's skin is near white: saturation 0.05-0.15 where it's lit; her arms kept patches of it under a skin colour)
	// (Kage's second outfit's silver trousers are warm in their highlights, saturation up to ~0.25: green spots under a skin
	// colour; his skin, through the fishnet too, is a deep orange)
	const float s_min = costume % 13 == 11 && k.v >= 0.55f ? 0.05f : costume == 16 ? 0.3f : 0.15f;
	return k.v >= 0.15f && k.s >= s_min && k.s <= skin_s_max(costume) && k.h >= skin_h_min(costume, head) && k.h <= 45;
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
// (the hair's reference shade: its bright strands, the 85th of a hundred, not its mean: hair is mostly shadow between
// strands, so at its mean shade a bright colour came out dark (orange as brown, the owner's Blanka); the others' their mean)
struct Shades
{
	float sum[3] = {};
	int count[3] = {};
	int hair[64] = {};
	void add(int k, float l) { sum[k] += l; count[k]++; if (k == 2) hair[std::clamp(int(l * 64), 0, 63)]++; }
	float ref(int k) const
	{
		if (!count[k]) return -1;
		if (k != 2) return sum[k] / float(count[k]);
		for (int i = 0, seen = 0; i < 64; i++) if ((seen += hair[i]) * 100 >= count[k] * 85) return (float(i) + 0.5f) / 64;
		return sum[k] / float(count[k]);
	}
};
// A costume's head's texels by class (head_colours, from the ROM's tiles: the same for a match and the preview, either
// side, whoever's body wears the head): cls over the first band (2048 x 256 logical) 0 none, 1 skin, 2 hair, 3 not one
// of the costume's places; hist the hair's share of the samples' colours by colour (16 levels a channel: hair's / (hair's
// + skin's), -1 unseen); lo, hi its hair's darkest and brightest (5th and 95th of a hundred, luma)
struct HeadColours { bool ok = false; std::vector<uint8_t> cls; std::vector<float> hist; float lo = 0, hi = 1; };
const HeadColours &head_colours(const Model3 &b, int costume);
int colour_bin(const Rgb &c) { auto q = [](float v) { return std::clamp(int(std::lround(v * 31)), 0, 31) >> 1; }; return q(c.r) << 8 | q(c.g) << 4 | q(c.b); }
// (a hair colour on any hair: its shade from its place between the hair's darkest and brightest, so black hair and white
// hair both come out the colour, darker in its shadows and lighter on its strands)
float hair_k(const HeadColours &h, float l) { const float t = std::clamp((l - h.lo) / std::max(0.02f, h.hi - h.lo), 0.0f, 1.0f); return 0.62f + 0.6f * t; }
// (G_HEAD at a logical place lx, ly: its class there; with no place, a colour drawn in no texture, by its colour)
Class class_of(uint8_t group, const Rgb &c, int costume, const HeadColours *hc = nullptr, int lx = -1, int ly = -1)
{
	switch (group) {
	case G_BODY: return skin_like(c, costume) ? K_SKIN : K_CLOTHES;
	case G_EYES: return skin_like(c, costume, true) ? K_SKIN : K_NONE;   // (the eyes' and the lids': their skin only)
	case G_CLOTH: return K_CLOTHES;
	case G_SKIN: return K_SKIN;
	case G_HEAD: {
		if (hc && hc->ok) {
			if (lx >= 0 && lx < 2048 && ly >= 0 && ly < 256) {
				const uint8_t k = hc->cls[size_t(ly) * 2048 + size_t(lx)];
				if (k != 3) return k == 2 ? K_HAIR : k == 1 ? K_SKIN : K_NONE;
			}
			const float p = hc->hist[size_t(colour_bin(c))];
			if (p >= 0) return p >= 0.5f ? K_HAIR : K_SKIN;
		}
		if (skin_like(c, costume, true)) return K_SKIN;
		const Hsv k = hsv(c);
		if (k.v < 0.35f) return K_HAIR;
		if (k.s < 0.15f) return K_NONE;
		return k.h >= 6 && k.h <= 60 ? K_HAIR : K_NONE;
	}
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
	const HeadColours &hc = head_colours(b, costume);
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
				if (maps[size_t(t)][i] != G_BODY && maps[size_t(t)][i] != G_CLOTH) continue;
				const Rgb c = texel_rgb(b.tex_ram[size_t(1024 + tile_y0(t) + i / 256) * 2048 + unsigned(t & 7) * 256 + i % 256]);
				if (maps[size_t(t)][i] == G_BODY && skin_like(c, costume)) continue;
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
		if (getenv("VF3_COLOUR_DEBUG")) { fprintf(stderr, "colours %d: grey %d of %d, bins", costume, grey, total); for (int i = 0; i < 12; i++) fprintf(stderr, " %d", bins[i]); fprintf(stderr, " -> %d\n", dominant); }
		const int dom = dominant == ACHROMATIC ? ACHROMATIC : dominant - 1;
		Shades sh;
		for (int t = 0; t < 16; t++) {
			if (!(expected >> t & 1)) continue;
			for (unsigned i = 0; i < 256 * 256; i++) {
				const uint8_t g = maps[size_t(t)][i];
				if (g == G_NONE || g == G_HAIR4) continue;
				const Rgb c = texel_rgb(b.tex_ram[size_t(1024 + tile_y0(t) + i / 256) * 2048 + unsigned(t & 7) * 256 + i % 256]);
				Class k = class_of(g, c, costume, &hc, int(unsigned(t & 7) * 256 + i % 256), (t >> 3) * 256 + int(i / 256));
				if (k == K_CLOTHES && !main_colour(c, dom)) k = K_NONE;
				if (k == K_NONE) continue;
				sh.add(k, luma(c));
			}
		}
		for (int k = 0; k < 3; k++)
			put16(b, st + 2 + 2 * uint32_t(k), uint16_t(std::clamp(sh.count[k] ? std::lround(sh.ref(k) * 65535) : 32768L, 1L, 65535L)));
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
					if (g == G_HAIR4) {   // (4 bits a channel: the alpha kept)
						if (!want[K_HAIR] || !hc.ok) continue;
						const Rgb c{ float(t >> 12 & 15) / 15, float(t >> 8 & 15) / 15, float(t >> 4 & 15) / 15 };
						const Rgb n = texel_rgb(tint(0, to[K_HAIR], hair_k(hc, luma(c))));
						auto q = [](float v) { return uint16_t(std::lround(std::clamp(v, 0.0f, 1.0f) * 15)); };
						t = uint16_t(q(n.r) << 12 | q(n.g) << 8 | q(n.b) << 4 | (t & 15));
						continue;
					}
					const Rgb c = texel_rgb(t);
					Class k = class_of(g, c, costume, &hc, int(tx0 + (xx << i)), int(ty0 >> 9) * 256 + int(yy << i));
					if (k == K_CLOTHES && !main_colour(c, dom)) k = K_NONE;
					if (k == K_NONE || !want[k]) continue;
					t = tint(t, to[k], k == K_HAIR && hc.ok ? hair_k(hc, luma(c)) : luma(c) / refs[k]);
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

namespace { bool reload_side(Model3 &b, const Sites &s, int c, unsigned row); }
// (the preview's: the colours of the side's block's model copies' polygons drawn in a colour put in the polygon RAM
// where its loads put the models, as the round's start loads them: the look's skin and hair on them without playing
// the round's start again; its state was saved with the look worn but no colours)
void place_block_models(Model3 &b, int side)
{
	const Sites *s = sites_for(b.profile);
	if (!s || side < 0 || side > 1 || b.ram.size() < RAM_END) return;
	const uint32_t obj = ram32(b, 0x102108 + 4 * uint32_t(side));
	if (obj < 0x100000 || obj >= 0x200000) return;
	const int c = ram8(b, obj + 0x70);
	if (c >= fighter_look::COSTUMES) return;
	const uint32_t blk = b.peek32(HB + uint32_t(side) * 128 + 4 * uint32_t(c));
	if (blk < HEAP || blk >= HEAP_END) return;
	const uint32_t ovr = b.peek32(blk + 16);
	for (uint32_t n = 0; n < 512 && ovr >= HEAP && ovr + 12 * n + 12 <= HEAP_END; n++) {
		const uint16_t id = uint16_t(b.peek32(ovr + 12 * n) >> 16);
		if (id == 0xFFFF) break;
		const uint32_t size = b.peek32(ovr + 12 * n + 4), at_heap = b.peek32(ovr + 12 * n + 8);
		if (size != b.peek32(0xFFA10000 + 8 * uint32_t(id)) || at_heap < HEAP || at_heap + 4 * size > HEAP_END) continue;
		const uint32_t node = b.peek32(0x1E0A54 + 4 * uint32_t(id));
		if (!node || node >= b.cull_lo.size() - 8) continue;
		const uint32_t w5 = b.cull_lo[node + 5];
		uint32_t at = 0;
		if ((w5 >> 24) & 1) at = w5 & 0xFFFFFF;
		else if (const uint32_t ch = w5 & 0xFFFFFF; ch && ch < b.cull_lo.size() - 8 && ((b.cull_lo[ch + 5] >> 24) & 1)) at = b.cull_lo[ch + 5] & 0xFFFFFF;
		const uint32_t lo = side ? 0x1A800 : 0x800, hi = side ? 0x3BC00 : 0x1A800;
		if (at < lo || at + size > hi) continue;
		// (the polygons drawn in a colour: their colour words alone; the rest as loaded, its texture row as the game
		// set it)
		static const int SHARED[16] = { 0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4 };
		for (uint32_t i = 0; i + 7 <= size;) {
			uint32_t h[7];
			for (uint32_t k = 0; k < 7; k++) h[k] = __builtin_bswap32(ram32(b, at_heap + 4 * (i + k)));
			if (h[6] == 0 || b.poly_ram[at + i] != h[0] || b.poly_ram[at + i + 6] != h[6]) { if (getenv("VF3_POLY_DEBUG")) fprintf(stderr, "place %X at %X: stops at %u (%08X %08X)\n", id, at, i, b.poly_ram[at + i], h[0]); break; }
			if (getenv("VF3_POLY_DEBUG") && !(h[6] & 0x400) && (h[1] & 2)) fprintf(stderr, "place %X at %X: %08X -> %08X\n", id, at, b.poly_ram[at + i + 4], h[4]);
			if (!(h[6] & 0x400) && (h[1] & 2) && b.poly_ram[at + i + 4] != h[4]) { b.poly_ram[at + i + 4] = h[4]; b.poly_changed(at + i + 4); }
			i += 7 + uint32_t(((h[0] & 0x40) ? 4 : 3) - SHARED[h[0] & 0xF]) * 4;
		}
	}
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
	// the costume's tiles loaded again from the ROM, as the game loads them at a round's start (each recoloured as it
	// comes in, every level, then the borrowed parts' textures put in at the last): what a match shows, exactly
	if (reload_side(b, *s, c, row)) return;
	for (unsigned t = 0; t < 16; t++) {   // (else each of the row's tiles as if uploaded: the last of the costume's completes the set)
		const unsigned x = (t & 7) * 256, y = (t >> 3) * 512 + row * 256;
		const TexLevel l{ x, 1024 + y, 256, 256, 0 };
		recolour_upload(b, 1, x, y, &l, 1);
	}
}

// ---- heads ----

namespace {

// A word as the CPU reads it from the ROM: the CROM's, or for the program's own tables (below 8 MB) the program in the
// CROM the boot copies to RAM (never RAM itself: a board not booted yet, or another machine's, has it the same)
uint32_t rd32(const Model3 &b, uint32_t a)
{
	if (a < 0x800000) {
		const size_t at = b.profile->program_at + (a & ~3u);
		return at + 4 <= b.crom.size() && a < b.profile->program_size ? *reinterpret_cast<const uint32_t *>(&b.crom[at]) : 0;
	}
	return b.peek32(a);
}
uint16_t rom16(const Model3 &b, uint32_t a) { return uint16_t(rd32(b, a & ~3u) >> (a & 2 ? 0 : 16)); }
uint8_t rom8(const Model3 &b, uint32_t a) { return uint8_t(rd32(b, a & ~3u) >> (24 - 8 * (a & 3))); }

std::vector<uint16_t> rom_list(const Model3 &b, uint32_t table, int c)
{
	std::vector<uint16_t> v;
	const uint32_t p = b.peek32(table + 4 * uint32_t(c));
	if (!p) return v;
	for (uint32_t k = 0; k < 600; k++) {
		const uint16_t id = rom16(b, p + 2 * k);
		if (id == 0xFFFF) break;
		v.push_back(id);
	}
	return v;
}

// A model's words as the CPU reads them from the ROM (the loader's copy: size and place from the model table)
bool rom_model(const Model3 &b, uint16_t id, std::vector<uint32_t> &w)
{
	const uint32_t n = b.peek32(0xFFA10000 + 8 * uint32_t(id)), off = b.peek32(0xFFA10004 + 8 * uint32_t(id));
	const size_t at = 0x1000000 + size_t(off) * 4;
	w.clear();
	if (!n || n > 0x40000 || at + size_t(n) * 4 > b.banked.size()) return false;
	w.resize(n);
	memcpy(w.data(), &b.banked[at], size_t(n) * 4);
	return true;
}
uint32_t model_size(const Model3 &b, uint16_t id) { return b.peek32(0xFFA10000 + 8 * uint32_t(id)); }

// Each textured polygon's header words 4 and 5 (the texture's place) in a model's words (the CPU's order): f(h4, h5)
// (An id's words can hold several models one after another, each ended by its last polygon's flag: Aoi's head assembly
// has her side locks in its second, fourth and sixth (138 ids of the ROM's 3,594 do). Every walk here goes through all of
// them to the id's size (each id's last model ends exactly there): walking only the first left the others' texture places
// out of the plans, so a borrowed head's texels went over a body's places its later models draw (Wolf's buckle showing
// Sarah's eye), and a head's later models kept their places (Aoi's side locks drawing the body's cloth))
template <class F> void each_texture(std::vector<uint32_t> &w, F f)
{
	static const int SHARED[16] = { 0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4 };
	const size_t n = w.size();
	for (size_t i = 0; i + 7 <= n;) {
		uint32_t h[7];
		for (int k = 0; k < 7; k++) h[k] = __builtin_bswap32(w[i + size_t(k)]);
		if (h[6] == 0) break;
		if ((h[6] & 0x400) && (h[4] >> 6 & 1)) {
			uint32_t h4 = h[4], h5 = h[5];
			f(h4, h5, h[3]);
			w[i + 4] = __builtin_bswap32(h4);
			w[i + 5] = __builtin_bswap32(h5);
		}
		const int count = (h[0] & 0x40) ? 4 : 3;
		i += 7 + size_t(count - SHARED[h[0] & 0xF]) * 4;
	}
}
unsigned tex_x(uint32_t h4, uint32_t h5) { return (32 * (((h4 & 0x1F) << 1) | ((h5 >> 7) & 1))) & 2047; }
unsigned tex_y(uint32_t h5) { return (32 * (h5 & 0x1F)) & 1023; }
unsigned tex_w(uint32_t h3) { const unsigned sx = h3 >> 3 & 7; return 32u << (sx < 6 ? sx : 0); }
unsigned tex_h(uint32_t h3) { const unsigned sy = h3 & 7; return 32u << (sy < 6 ? sy : 0); }
unsigned logical_y(unsigned y);
// Each textured polygon's texture (its place x, logical y, and size) and the part of it the polygon draws (texels u0,
// v0 to u1, v1 inclusive, a texel more each way for the filter): f(x, y, tw, th, u0, v0, u1, v1). A polygon whose
// coordinates leave its texture (repeated or mirrored) draws all of it. Many textures are a corner of a 256 x 256
// sheet named whole: by what's drawn, a body's kept parts leave more room and a donor's need less
template <class F> void each_cover(const std::vector<uint32_t> &w, F f)
{
	const size_t n = w.size();
	uint16_t prev[4][2] = {};
	for (size_t i = 0; i + 7 <= n;) {
		uint32_t h[7];
		for (int k = 0; k < 7; k++) h[k] = __builtin_bswap32(w[i + size_t(k)]);
		if (h[6] == 0) break;
		const int count = (h[0] & 0x40) ? 4 : 3;
		uint16_t uv[4][2] = {};
		int j = 0;
		for (int k = 0; k < 4; k++) if (h[0] & (1u << k)) { uv[j][0] = prev[k][0], uv[j][1] = prev[k][1]; j++; }
		size_t d = i + 7;
		bool whole = false;
		for (; j < count; j++, d += 4) {
			if (d + 4 > n) { whole = true; break; }
			const uint32_t t = __builtin_bswap32(w[d + 3]);
			uv[j][0] = uint16_t(t >> 16), uv[j][1] = uint16_t(t);
		}
		if ((h[6] & 0x400) && (h[4] >> 6 & 1)) {
			const unsigned tw = tex_w(h[3]), th = tex_h(h[3]);
			const float sc = (h[1] & 0x40) ? 1.0f : 1.0f / 8.0f;
			float lo[2] = { 1e9f, 1e9f }, hi[2] = { -1e9f, -1e9f };
			for (int k = 0; k < count; k++)
				for (int c = 0; c < 2; c++) lo[c] = std::min(lo[c], uv[k][c] * sc), hi[c] = std::max(hi[c], uv[k][c] * sc);
			// (coordinates past the texture's size repeat it, or mirror it: a polygon within one repeat draws that part)
			const float size[2] = { float(tw), float(th) };
			const bool mirror[2] = { (h[2] & 2) != 0, (h[2] & 1) != 0 };
			unsigned a[2] = { 0, 0 }, z[2] = { tw - 1, th - 1 };
			for (int c = 0; c < 2 && !whole; c++) {
				const float k = std::floor(lo[c] / size[c]);
				float l = lo[c] - k * size[c], r = hi[c] - k * size[c];
				if (r > size[c]) { whole = true; break; }
				if (mirror[c] && (long(k) & 1)) { const float t = l; l = size[c] - r, r = size[c] - t; }
				a[c] = unsigned(std::max(0.f, std::floor(l) - 1));
				z[c] = std::min(unsigned(size[c]) - 1, unsigned(std::ceil(r)) + 1);
			}
			if (whole) a[0] = a[1] = 0, z[0] = tw - 1, z[1] = th - 1;
			const unsigned u0 = a[0], v0 = a[1], u1 = z[0], v1 = z[1];
			f(tex_x(h[4], h[5]), logical_y(tex_y(h[5])), tw, th, u0, v0, u1, v1);
		}
		memcpy(prev, uv, sizeof prev);
		i = d;
	}
}

// Each polygon of a model's words: f(i, h, uvw, count), where its header starts, its header (7 words, the CPU's order) and for each of its vertices
// the word holding its texture coordinates (u high, v low; a vertex shared with the polygon before, that one's word;
// SIZE_MAX past the words' end)
template <class F> void each_poly(const std::vector<uint32_t> &w, F f)
{
	const size_t n = w.size();
	size_t prev[4] = { SIZE_MAX, SIZE_MAX, SIZE_MAX, SIZE_MAX };
	for (size_t i = 0; i + 7 <= n;) {
		uint32_t h[7];
		for (int k = 0; k < 7; k++) h[k] = __builtin_bswap32(w[i + size_t(k)]);
		if (h[6] == 0) break;
		const int count = (h[0] & 0x40) ? 4 : 3;
		size_t uvw[4] = { SIZE_MAX, SIZE_MAX, SIZE_MAX, SIZE_MAX };
		int j = 0;
		for (int k = 0; k < 4 && j < 4; k++) if (h[0] & (1u << k)) uvw[j++] = prev[k];
		size_t d = i + 7;
		for (; j < count; j++, d += 4) uvw[j] = d + 4 <= n ? d + 3 : SIZE_MAX;
		f(i, static_cast<const uint32_t *>(h), static_cast<const size_t *>(uvw), count);
		memcpy(prev, uvw, sizeof prev);
		i = d;
	}
}

// Each costume's pieces on its head bone that its own code draws (hair and ribbons on chains, earrings; list B's),
// from a survey of each as player 1 at five moments (tools/vf3study models), each widened to its run of ids in list B:
// emptied when another head is on it
const std::vector<uint16_t> HEAD_CHAINS[26] = {
	{ 0x10C8, 0x10C9, 0x10CA, 0x10CB },
	{ 0x14C, 0x14D, 0x14E, 0x14F, 0x150, 0x151, 0x152, 0x153, 0x154, 0x155, 0x156, 0x157, 0x158, 0x159, 0x15A, 0x15B, 0x15C, 0x15D, 0x15E, 0x15F, 0x160, 0x161, 0x162, 0x163, 0x164, 0xD63, 0xD64, 0xD65, 0xD66, 0xD67, 0xD68 },
	{ 0x466, 0x467, 0x468, 0x469, 0x46A, 0x46B, 0x4DF, 0x4E0, 0x4E1, 0x4E2, 0x4E3, 0xB76, 0x1490, 0x177D, 0x177E, 0x177F, 0x1780, 0x1781, 0x1782, 0x1783, 0x1784, 0x1785, 0x1786, 0x1787, 0x1788, 0x18D0, 0x18D1, 0x18D2, 0x18D3, 0x18D4, 0x18D5, 0x1B4C, 0x1B4D, 0x1B4E, 0x1B4F, 0x1B50, 0x1B51 },
	{ 0x1789, 0x178A, 0x178B, 0x178C },
	{  },
	{ 0x61, 0x14A, 0x14B, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x6B, 0x6C },   // (Jeffry: his dreads, two textured (0x14A, 0x14B) and their black segments 0x61-0x6C, untextured: left out, they showed in pieces round a borrowed head)
	{ 0x122, 0x123, 0x149 },
	{ 0x400, 0x401, 0x402 },   // (Wolf: his ponytail; 0x1044, his belt, was in the survey's run: emptied, his waist pinched, the owner picture 29)
	{ 0x4B6, 0xE67, 0xE68, 0xE69, 0xE6A, 0xE6B, 0xE6C, 0xE6D, 0xE6E, 0xE6F, 0xE70, 0xE71, 0xE72, 0xE73, 0xE74, 0xE75, 0xE76, 0xE77, 0xE78, 0xE79, 0xE7A, 0xE7B, 0xE7C, 0xE7D, 0xE7E },
	{  },
	{  },
	{ 0x34A, 0x34B, 0x34C, 0x34D, 0x34E, 0x34F, 0x350, 0x351, 0x352, 0x353, 0x354, 0x355, 0x356, 0x357, 0x358, 0x359, 0x35A, 0x35B, 0x35C, 0x35D, 0xF0E, 0xF0F },
	{  },
	{ 0x1C53, 0x1C54, 0x1C55, 0x1C56 },
	{ 0x2F7, 0x2F8, 0x2F9, 0x2FA, 0x2FB, 0x2FC, 0x2FD, 0x2FE, 0x2FF, 0x300, 0x301, 0x302, 0x303, 0x304, 0x305, 0x306, 0x307, 0x308, 0x309, 0x30A, 0x30B, 0x30C, 0x30D, 0x30E, 0x30F, 0xD69, 0xD6A, 0xD6B, 0xD6C, 0xD6D, 0xD6E },
	{ 0xB73, 0xB74, 0xB75, 0xCF6, 0xCF7, 0xCF8, 0xCF9, 0xCFA, 0xCFB, 0xCFC, 0xCFD, 0xCFE, 0xCFF, 0xD00, 0xD01, 0xD02, 0xD03, 0xD04, 0x145C, 0x145D, 0x145E, 0x145F, 0x1460, 0x1461, 0x1557, 0x1558, 0x1559, 0x155A, 0x155B, 0x155C, 0x155D },
	{ 0xC6A, 0xC6B, 0xC6C, 0xC6D, 0xC6E, 0xC6F, 0x10CC },   // (Kage 2P: his side hair and his mask, list B's, drawn by his code (found by hiding each of his models in turn); 0x2E0, his chest, was here: emptied, it left his torso open under another head)
	{  },
	{ 0x12A2 },
	{ 0x16D0, 0x16D1, 0x16D2 },
	{ 0x1041, 0x1042, 0x1043 },   // (Wolf 2P: 0x1340, his jacket's fringe, was emptied too: out)
	{ 0x61C, 0xE7F, 0xE80, 0xE81, 0xE82, 0xE83, 0xE84, 0xE85, 0xE86, 0xE87, 0xE88, 0xE89, 0xE8A, 0xE8B, 0xE8C, 0xE8D, 0xE8E, 0xE8F, 0xE90, 0xE91, 0xE92, 0xE93, 0xE94, 0xE95, 0xE96, 0x17BE, 0x17C3, 0x17C4 },
	{  },
	{ 0x1106, 0x1107 },
	{ 0xB65, 0xB66, 0xB67, 0xB68, 0xB69, 0xB6A, 0xB6B, 0xB6C, 0xB6D, 0xB6E, 0xB6F, 0xB70, 0xC80, 0x1476, 0x1477 },
	{  },
};
// and the ones under its head's own nodes (its assembly's): loaded with the head when it goes on another body
const std::vector<uint16_t> HEAD_EXTRA[26] = {
	{  },
	{  },
	{  },
	{  },
	{  },
	{  },
	{  },
	{  },
	{ 0x369 },   // (0x25A, his gourd: out, as Shun 2P's)
	{  },
	{  },
	{  },
	{ 0x4AB },   // (0x859, his belt, drawn by his code at his waist, was here: under another head it went with his head, his belt gone)
	{  },
	{  },
	{  },
	{  },
	{  },
	{ 0x12A1 },
	{ 0x16CF },
	{ 0x133F },
	{  },   // (Shun 2P: 0x628, 0x6BB, his gourd and its cord, were here, as 0x25A for his first outfit: his code draws them at his hip, so under another head a stage model came in their place, a stray line)
	{  },
	{  },
	{  },
	{  },   // (Taka-Arashi 2P: 0x1365, his waist's piece drawn by his code, was here: left out under another head, his code drew a stage model in its place, huge planes)
};

// A costume's head: list A's mesh to face (the mesh, the eyes, the face, Kage's and Lau's assembly), and the part list's
// head assembly (list B's, most of them)
struct Head
{
	bool ok = false;
	std::vector<uint16_t> seg;   // list A's, in order
	uint16_t assembly = 0xFFFF;
	bool assembly_in_b = false;
	std::vector<uint16_t> extra;   // (list B's pieces under its assembly's nodes: HEAD_EXTRA)
	std::vector<uint16_t> eyes_a, eyes_b;   // (the eyes' tables' models not in seg, from list A or B: Taka-Arashi's before his mesh)
	std::vector<uint16_t> faces;            // (the record's other faces, the expressions: list B's or none's, drawn as the face changes)
	uint32_t rec = 0;
};
Head head_of(const Model3 &b, const Sites &s, int c)
{
	Head h;
	if (c < 0 || c >= fighter_look::COSTUMES) return h;
	h.rec = b.peek32(s.costume_table + 4 * uint32_t(c));
	const uint16_t mesh = uint16_t(b.peek32(h.rec + 0x20) & 0xFFFF), face = rom16(b, h.rec + 0x2C);
	if (mesh == 0xFFFF || face == 0xFFFF) return h;   // (Dural: all her parts in list A, no head of its own)
	h.assembly = uint16_t(b.peek32(b.peek32(h.rec) + 4 * 3) & 0xFFFF);
	const std::vector<uint16_t> A = rom_list(b, s.list_a, c), B = rom_list(b, s.list_b, c);
	size_t i0 = A.size(), i1 = A.size();
	for (size_t i = 0; i < A.size(); i++) {
		if (A[i] == mesh && i0 == A.size()) i0 = i;
		if (A[i] == face) i1 = i;
	}
	if (i0 >= A.size() || i1 >= A.size() || i1 < i0) return h;
	h.seg.assign(A.begin() + long(i0), A.begin() + long(i1) + 1);
	h.assembly_in_b = std::find(B.begin(), B.end(), h.assembly) != B.end();
	for (uint16_t id : HEAD_EXTRA[c]) if (std::find(B.begin(), B.end(), id) != B.end()) h.extra.push_back(id);
	for (uint32_t t : s.eye_tables) {
		const uint16_t id = rom16(b, t + 2 * uint32_t(c));
		if (!id || id == 0xFFFF || std::find(h.seg.begin(), h.seg.end(), id) != h.seg.end()) continue;
		if (std::find(A.begin(), A.end(), id) != A.end()) { if (std::find(h.eyes_a.begin(), h.eyes_a.end(), id) == h.eyes_a.end()) h.eyes_a.push_back(id); }
		else if (std::find(B.begin(), B.end(), id) != B.end()) { if (std::find(h.eyes_b.begin(), h.eyes_b.end(), id) == h.eyes_b.end()) h.eyes_b.push_back(id); }
	}
	for (uint32_t o = 0x2C; o < 0x36; o += 2) {
		const uint16_t id = rom16(b, h.rec + o);
		if (!id || id == 0xFFFF || std::find(h.seg.begin(), h.seg.end(), id) != h.seg.end()) continue;
		if (std::find(h.faces.begin(), h.faces.end(), id) == h.faces.end()) h.faces.push_back(id);
	}
	if (!h.assembly_in_b && std::find(h.seg.begin(), h.seg.end(), h.assembly) == h.seg.end()) return h;
	h.ok = true;
	return h;
}
std::vector<uint16_t> head_models(const Head &h)
{
	std::vector<uint16_t> v = h.seg;
	if (h.assembly_in_b) v.push_back(h.assembly);
	v.insert(v.end(), h.extra.begin(), h.extra.end());
	v.insert(v.end(), h.eyes_a.begin(), h.eyes_a.end());
	v.insert(v.end(), h.eyes_b.begin(), h.eyes_b.end());
	v.insert(v.end(), h.faces.begin(), h.faces.end());
	return v;
}

unsigned logical_y(unsigned y) { return (y & 255) | ((y >> 9) & 1) << 8; }

// A costume's pieces its own code draws by its head (list A's, outside the head's run: Kage's hood band and tails, Lau's
// queue, Jeffry's headband tails; and the joints' list's four extra pieces): those whose textures are all in the places
// the head's are in. Under another's head they're emptied (the body's code draws them still); a head can't take them
// along (another body's code doesn't draw them)
std::vector<uint16_t> head_pieces(const Model3 &b, const Sites &s, int c)
{
	std::vector<uint16_t> v;
	const Head h = head_of(b, s, c);
	if (!h.ok) return v;
	auto places = [&](uint16_t id) {
		std::vector<uint32_t> w;
		uint32_t m = 0;
		if (!rom_model(b, id, w)) return m;
		each_texture(w, [&](uint32_t &h4, uint32_t &h5, uint32_t h3) {
			const unsigned x = tex_x(h4, h5), y = logical_y(tex_y(h5)), tw = tex_w(h3), th = tex_h(h3);
			for (unsigned yy = y >> 8; yy <= (y + th - 1) >> 8 && yy < 2; yy++)
				for (unsigned xx = x >> 8; xx <= (x + tw - 1) >> 8 && xx < 8; xx++) m |= 1u << (yy * 8 + xx);
		});
		return m;
	};
	uint32_t head = 0;
	for (uint16_t id : h.seg) head |= places(id);
	const uint32_t rec = b.peek32(s.costume_table + 4 * uint32_t(c)), parts = b.peek32(rec), joints = b.peek32(rec + 0x24);
	std::vector<uint16_t> skip(h.seg);
	for (uint32_t k = 0; k < 19; k++) skip.push_back(uint16_t(b.peek32(parts + 4 * k)));
	for (uint32_t k = 0; k < 20 && joints; k++) skip.push_back(uint16_t(b.peek32(joints + 4 * k)));
	for (uint16_t id : h.eyes_a) skip.push_back(id);
	for (uint16_t id : rom_list(b, s.list_a, c)) {
		if (std::find(skip.begin(), skip.end(), id) != skip.end()) continue;
		const uint32_t m = places(id);
		if (m && !(m & ~head)) v.push_back(id);
	}
	return v;
}

// (Off: emptying Kage's mask polygons from his chest left holes in his suit below the neck (the owner, picture 28): they are
// the collar too. Kept off till they can be given a texture of their own instead)
constexpr bool EMPTY_CHEST_HEAD_POLYS = false;
// (On: those polygons drawn in the chest's own cloth instead, retexture_polys)
constexpr bool RETEXTURE_CHEST_HEAD_POLYS = true;

// A model's polygons textured from the given places (bit p: logical place p) given the texture of its largest polygon
// textured from elsewhere (Kage's chest: his mask and collar, from his head set, then drawn in his suit's cloth), so
// the model stays closed; false (nothing done) when none is, or when no other polygon is textured
bool retexture_polys(std::vector<uint32_t> &w, uint32_t places)
{
	static const int SHARED[16] = { 0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4 };
	auto each = [&](auto f) {
		for (size_t i = 0; i + 7 <= w.size();) {
			const uint32_t h0 = __builtin_bswap32(w[i]), h1 = __builtin_bswap32(w[i + 1]), h6 = __builtin_bswap32(w[i + 6]);
			if (h6 == 0) break;
			f(i);
			const int count = (h0 & 0x40) ? 4 : 3;
			if (h1 & 4) break;   // (the chest's first model only: its later ones are cloth drawn from the head set too, Lau's vest)
			i += 7 + size_t(count - SHARED[h0 & 0xF]) * 4;
		}
	};
	auto in_places = [&](size_t i, bool &textured) {
		const uint32_t h3 = __builtin_bswap32(w[i + 3]), h4 = __builtin_bswap32(w[i + 4]), h5 = __builtin_bswap32(w[i + 5]), h6 = __builtin_bswap32(w[i + 6]);
		textured = (h6 & 0x400) && (h4 >> 6 & 1);
		if (!textured) return false;
		const unsigned x = tex_x(h4, h5), y = logical_y(tex_y(h5)), tw = tex_w(h3), th = tex_h(h3);
		for (unsigned yy = y >> 8; yy <= (y + th - 1) >> 8; yy++)
			for (unsigned xx = x >> 8; xx <= (x + tw - 1) >> 8; xx++)
				if (yy > 1 || xx > 7 || !(places >> (yy * 8 + xx) & 1)) return false;
		return true;
	};
	size_t donor = SIZE_MAX;
	unsigned best = 0;
	std::vector<size_t> mine;
	each([&](size_t i) {
		bool textured = false;
		if (in_places(i, textured)) { mine.push_back(i); return; }
		if (!textured) return;
		const uint32_t h3 = __builtin_bswap32(w[i + 3]);
		const unsigned area = tex_w(h3) * tex_h(h3);
		if (area > best) best = area, donor = i;
	});
	if (mine.empty() || donor == SIZE_MAX) return false;
	const uint32_t d2 = __builtin_bswap32(w[donor + 2]), d3 = __builtin_bswap32(w[donor + 3]), d4 = __builtin_bswap32(w[donor + 4]);
	const uint32_t d5 = __builtin_bswap32(w[donor + 5]), d6 = __builtin_bswap32(w[donor + 6]);
	for (size_t i : mine) {
		uint32_t h2 = __builtin_bswap32(w[i + 2]), h3 = __builtin_bswap32(w[i + 3]), h4 = __builtin_bswap32(w[i + 4]);
		uint32_t h5 = __builtin_bswap32(w[i + 5]), h6 = __builtin_bswap32(w[i + 6]);
		h2 = (h2 & ~3u) | (d2 & 3u);                       // (mirror)
		h3 = (h3 & ~0xFFu) | (d3 & 0xFFu);                 // (size, smooth)
		h4 = (h4 & ~0x5Fu) | (d4 & 0x5Fu);                 // (X, the sheet)
		h5 = (h5 & ~0x9Fu) | (d5 & 0x9Fu);                 // (Y, X's low bit)
		h6 = (h6 & ~0x380u) | (d6 & 0x380u);               // (format)
		w[i + 2] = __builtin_bswap32(h2), w[i + 3] = __builtin_bswap32(h3), w[i + 4] = __builtin_bswap32(h4);
		w[i + 5] = __builtin_bswap32(h5), w[i + 6] = __builtin_bswap32(h6);
	}
	return true;
}

// A model's polygons textured from the given places (bit p: logical place p) emptied, the rest kept; false (nothing
// done) when none is, or when a kept polygon shares a vertex with an emptied one
bool empty_polys(std::vector<uint32_t> &w, uint32_t places)
{
	static const int SHARED[16] = { 0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4 };
	std::vector<std::pair<size_t, int>> cut;   // (a polygon's first fresh vertex, how many)
	bool prev = false, any = false;
	for (size_t i = 0; i + 7 <= w.size();) {
		const uint32_t h0 = __builtin_bswap32(w[i]), h1 = __builtin_bswap32(w[i + 1]), h3 = __builtin_bswap32(w[i + 3]);
		const uint32_t h4 = __builtin_bswap32(w[i + 4]), h5 = __builtin_bswap32(w[i + 5]), h6 = __builtin_bswap32(w[i + 6]);
		if (h6 == 0) break;
		const int count = (h0 & 0x40) ? 4 : 3, shared = SHARED[h0 & 0xF], fresh = count - shared;
		bool mine = false;
		if ((h6 & 0x400) && (h4 >> 6 & 1)) {
			const unsigned x = tex_x(h4, h5), y = logical_y(tex_y(h5)), tw = tex_w(h3), th = tex_h(h3);
			mine = true;
			for (unsigned yy = y >> 8; yy <= (y + th - 1) >> 8; yy++)
				for (unsigned xx = x >> 8; xx <= (x + tw - 1) >> 8; xx++)
					if (yy > 1 || xx > 7 || !(places >> (yy * 8 + xx) & 1)) mine = false;
		}
		if (shared && prev != mine) return false;   // (a strip across the two: left whole)
		if (mine) { cut.push_back({ i + 7, fresh }); any = true; }
		prev = mine;
		if (h1 & 4) break;   // (the first model only, as retexture_polys)
		i += 7 + size_t(fresh) * 4;
	}
	if (!any) return false;
	for (const auto &[at, n] : cut)
		for (int v = 0; v < n; v++)
			for (int k = 0; k < 3; k++) if (at + size_t(v) * 4 + size_t(k) < w.size()) w[at + size_t(v) * 4 + size_t(k)] = 0;
	return true;
}

// The chest's polygons textured from its head set, under another's head: emptied or drawn in the chest's cloth
// The words of an id's first model (the rest: its later models)
size_t first_model_words(const std::vector<uint32_t> &w)
{
	static const int SHARED[16] = { 0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4 };
	for (size_t i = 0; i + 7 <= w.size();) {
		const uint32_t h0 = __builtin_bswap32(w[i]), h1 = __builtin_bswap32(w[i + 1]), h6 = __builtin_bswap32(w[i + 6]);
		if (h6 == 0) return w.size();
		i += 7 + size_t(((h0 & 0x40) ? 4 : 3) - SHARED[h0 & 0xF]) * 4;
		if (h1 & 4) return std::min(i, w.size());
	}
	return w.size();
}
bool chest_head_polys(std::vector<uint32_t> &w, uint32_t head_set)
{
	return EMPTY_CHEST_HEAD_POLYS ? empty_polys(w, head_set) : retexture_polys(w, head_set);
}

// Where a costume's textures are: its "places" (256 x 256 tiles, a side's 12: 0-7 the first band's x 0-7, 8-11 the
// second band's x 0-3; the side's row in each band the game's, by the texture row rule): its head set first (places 1
// to n, raw tiles, 0x4D014), then its body set (LZSS, 0x4CB30). Place 0 is no one's; the places after its body set
// are free too. Texture places here are "logical": x 0-2047, y 0-511 (y 256 on the second band), the row left out.
struct Places { int head_first = 1, head_n = 0, body_first = 0, body_n = 0; };
Places places_of(const Model3 &b, const Sites &s, int c)
{
	Places p;
	auto pbyte = [&](uint32_t a) { return rom8(b, a); };
	p.head_n = pbyte(s.head_tiles + 2 * uint32_t(c) + 1);
	p.body_first = pbyte(s.tex_start + 2 * uint32_t(c)) + 1;
	const uint32_t idx = b.peek32(0xFF901800 + 4 * uint32_t(c));
	while (p.body_n < 12 && b.peek32(0xFF900800 + 4 * (idx + uint32_t(p.body_n))) != 0xFFFFFFFF) p.body_n++;
	return p;
}
int place_at(unsigned lx, unsigned ly) { return ly < 256 ? int(lx >> 8) : (lx < 1024 ? 8 + int(lx >> 8) : -1); }

// A look's parts from other costumes on a body: its head (head_of), its upper body (the chest, the arms and hands: the
// part list's 2, 5-7 and 9-11, the hands' poses (+0x28) and pieces (hands_table), the joints 0-3 and 8-15) and its lower
// body (the hips, legs and feet: 12-18, the joints 4-7 and 16-19); each a costume, or -1 the body's own
struct Donors
{
	int head = -1, upper = -1, lower = -1;
	bool any() const { return head >= 0 || upper >= 0 || lower >= 0; }
	uint32_t mask() const { uint32_t m = 0; for (int c : { head, upper, lower }) if (c >= 0) m |= 1u << c; return m; }
};
const int UPPER_SLOTS[] = { 2, 5, 6, 7, 9, 10, 11 }, LOWER_SLOTS[] = { 12, 13, 14, 15, 16, 17, 18 };
bool upper_joint(int k) { return k < 4 || (k >= 8 && k < 16); }   // (by their textures: the arms' and the chest's)
uint32_t joint_word(const Model3 &b, const Sites &s, int c, int k) { const uint32_t j = b.peek32(b.peek32(s.costume_table + 4 * uint32_t(c)) + 0x24); return j ? b.peek32(j + 4 * uint32_t(k)) : 0xFFFFFFFF; }
uint32_t hands_list(const Model3 &b, const Sites &s, int c) { return b.peek32(s.hands_table + 4 * uint32_t(c % 13)) + (c >= 13 ? 0x40 : 0); }
std::vector<uint16_t> part_models(const Model3 &b, const Sites &s, int c, bool upper)
{
	std::vector<uint16_t> v;
	auto put = [&](uint32_t w) { const uint16_t id = uint16_t(w); if (w != 0xFFFFFFFF && id && id != 0xFFFF && std::find(v.begin(), v.end(), id) == v.end()) v.push_back(id); };
	const uint32_t rec = b.peek32(s.costume_table + 4 * uint32_t(c)), parts = b.peek32(rec);
	for (int slot : upper ? std::vector<int>(std::begin(UPPER_SLOTS), std::end(UPPER_SLOTS)) : std::vector<int>(std::begin(LOWER_SLOTS), std::end(LOWER_SLOTS)))
		put(b.peek32(parts + 4 * uint32_t(slot)));
	if (upper) {
		const uint32_t poses = b.peek32(rec + 0x28), hands = hands_list(b, s, c);
		for (uint32_t k = 2; k < 62; k++) put(rom16(b, poses + 2 * k));
		for (uint32_t k = 0; k < 32; k++) put(rom16(b, hands + 2 * k));
	}
	return v;
}
// The joints (dynamic: their own code bends them between the bones, by the body's ids): the body's joint k drawn with the
// donor's joint k's model (where both have one the same size; else the body's own stays, a seam)
std::vector<std::pair<uint16_t, uint16_t>> joint_swaps(const Model3 &b, const Sites &s, int body, int donor, bool upper)
{
	std::vector<std::pair<uint16_t, uint16_t>> v;
	for (int k = 0; k < 20; k++) {
		if (upper_joint(k) != upper) continue;
		const uint32_t bw = joint_word(b, s, body, k), dw = joint_word(b, s, donor, k);
		const uint16_t bi = uint16_t(bw), di = uint16_t(dw);
		if (bw == 0xFFFFFFFF || dw == 0xFFFFFFFF || bi == 0xFFFF || di == 0xFFFF || model_size(b, bi) != model_size(b, di)) continue;
		v.push_back({ bi, di });
	}
	return v;
}
// The joints' shapes (the owner: "a lot of VF3 combos had broken limb connectors"). A joint (an elbow, a knee, a shoulder) is
// built each frame by its task (Revision D 0x38304, 0x38408) from an entry in the fixed CROM's last 64 KB: a pointer into
// the table at its start (where its vertices sit on the two bones, and its polygons' order), the joint models' ids (two
// or three), the bones it's between, sizes. Each costume has its own entries, its vertices made for its own limbs; with
// a donor's limbs and the donor's joint models under the body's ids (joint_swaps), the body's entry still put the
// vertices where the body's limbs end: a gap or a fold at every knee, elbow and shoulder of another's size. So each of
// the body's entries whose joints are all swapped is replaced (for that side, by a stub at the task's start) by the
// donor's own entry for those joints, its ids made the body's: the donor's joint, shaped as on the donor
struct JointEntry { uint32_t rom; uint32_t w[12]; uint32_t run; };
// An entry's routine. Each costume's joints are a list of tasks in the program (a start, its entry, a third word): the
// start sets r30 to the routine that builds that joint each frame (lis r30; addi r30) and goes on to the build. The
// waist has three routines (Revision D 0x39440 Sarah's, 0x39520 Akira's and Jacky's, 0x39640 Kage's), each reading the
// entry its own way; the shoulders two. With the donor's entry under the body's routine the waist came out a bow tie
// (the owner: "sarah with kage upper body has waist twist. most of them do"). So the donor's routine goes with its entry
uint32_t joint_routine(const Model3 &b, uint32_t entry)
{
	for (uint32_t a = 0x30000; a < 0x48000; a += 4) {
		if (b.peek32(a + 4) != entry) continue;
		const uint32_t start = b.peek32(a);
		if (start < 0x30000 || start >= 0x48000 || (start & 3)) continue;
		const uint32_t hi = b.peek32(start), lo = b.peek32(start + 4);
		if ((hi & 0xFFFF0000u) != 0x3FC00000u || (lo & 0xFFFF0000u) != 0x3BDE0000u) continue;   // (lis r30; addi r30,r30)
		return (hi << 16) + uint32_t(int32_t(int16_t(lo)));
	}
	return 0;
}
// Whether a routine is one the program's joint tasks set (a loaded state's entries: the stub branches to it)
bool is_joint_routine(const Model3 &b, uint32_t run)
{
	if (!run || (run & 3)) return false;
	for (uint32_t a = 0x30000; a < 0x48000; a += 4) {
		const uint32_t start = b.peek32(a);
		if (start < 0x30000 || start >= 0x48000 || (start & 3)) continue;
		const uint32_t hi = b.peek32(start), lo = b.peek32(start + 4);
		if ((hi & 0xFFFF0000u) != 0x3FC00000u || (lo & 0xFFFF0000u) != 0x3BDE0000u) continue;
		if ((hi << 16) + uint32_t(int32_t(int16_t(lo))) == run) return true;
	}
	return false;
}
constexpr uint32_t ENTRIES_FROM = 0xFFFF0100u;   // (Lau's from 0xFFFF4118; the others' from 0xFFFF6A44)
// The waist's fit. Its routines keep the middle of the waist to a ball about the hips (the entry's radius), by the
// fighter (a table by 0x71(r14), read at the routine's start): 1 (Sarah, Pai, Aoi) no point of it further out than the
// radius, 2 (Taka-Arashi) none nearer, 0 as it is. The others' entries have a radius never used (0.03): on Sarah's
// body Kage's waist was drawn in to it, an hourglass pinched to a knot. So where the body's kind isn't the donor's the
// radius is one that leaves the donor's waist as it is
void waist_radius(const Model3 &b, int body, int donor, JointEntry &je)
{
	for (uint32_t a = je.run; a < je.run + 0x60; a += 4) {
		if (b.peek32(a + 8) != lbz(4, 0x71, 14) || (b.peek32(a) & 0xFFFF0000u) != 0x3CA00000u || (b.peek32(a + 4) & 0xFFFF0000u) != 0x38A50000u) continue;   // (lis r5; addi r5,r5)
		const uint32_t tab = (b.peek32(a) << 16) + uint32_t(int32_t(int16_t(b.peek32(a + 4))));
		auto kind = [&](int c) { const uint32_t at = tab + uint32_t(c % 13); return (b.peek32(at & ~3u) >> (24 - 8 * (at & 3))) & 0xFF; };
		const uint32_t kb = kind(body);
		if (kb == kind(donor) || kb == 0 || kb > 2) return;
		const float r = kb == 1 ? 1e9f : 0.f;
		memcpy(&je.w[7], &r, 4);
		return;
	}
}
bool entry_at(const Model3 &b, uint32_t e)
{
	const uint32_t p = b.peek32(e);
	// (its next two pointers the table's next two words: Lau's entries sit below 0xFFFF6000, among the table's own words)
	return p >= 0xFFFF0000u && p < 0xFFFF6000u && !(p & 3) && b.peek32(e + 20) == p + 4 && b.peek32(e + 24) == p + 8;
}
std::vector<JointEntry> joint_entries(const Model3 &b, const Sites &s, int body, int donor, bool upper)
{
	std::vector<JointEntry> v;
	std::vector<std::pair<uint16_t, uint16_t>> sw = joint_swaps(b, s, body, donor, upper);
	if (sw.empty()) return v;
	std::vector<uint16_t> own;   // (every joint id of the body's)
	for (int k = 0; k < 20; k++) { const uint32_t w = joint_word(b, s, body, k); if (w != 0xFFFFFFFF && uint16_t(w) != 0xFFFF) own.push_back(uint16_t(w)); }
	auto to_donor = [&](uint16_t id, bool &ok) -> uint16_t {
		for (const auto &[bi, di] : sw) if (bi == id) return di;
		if (std::find(own.begin(), own.end(), id) != own.end()) ok = false;   // (a joint of the body's not swapped: the entry stays)
		return id;
	};
	auto half = [&](uint32_t e, int k) { const uint32_t w = b.peek32(e + 4 + 4 * uint32_t(k / 2)); return uint16_t(k & 1 ? w : w >> 16); };
	for (uint32_t e = ENTRIES_FROM; e + 48 <= 0xFFFFFFF0u && e >= ENTRIES_FROM; e += 4) {
		if (!entry_at(b, e)) continue;
		const uint16_t id1 = half(e, 1);
		if (std::none_of(sw.begin(), sw.end(), [&](const auto &p) { return p.first == id1; })) continue;
		bool ok = true;
		uint16_t want[4];
		for (int k = 0; k < 4; k++) want[k] = k >= 1 ? to_donor(half(e, k), ok) : half(e, k);
		if (!ok) continue;
		for (uint32_t f = ENTRIES_FROM; f + 48 <= 0xFFFFFFF0u && f >= ENTRIES_FROM; f += 4) {
			if (f == e || !entry_at(b, f)) continue;
			bool same = true;
			for (int k = 1; k < 4 && same; k++) same = half(f, k) == want[k];   // (its ids; the rest its own: its flag, its bones' sizes)
			if (!same) continue;
			JointEntry je{ e, {}, joint_routine(b, f) };
			if (!je.run || !joint_routine(b, e)) break;
			for (int k = 0; k < 12; k++) je.w[k] = b.peek32(f + 4 * uint32_t(k));
			for (int k = 1; k <= 3; k++) {   // (the ids the body's: the donor's models are loaded under them)
				const uint32_t at = 1 + uint32_t(k / 2);
				const uint16_t id = half(e, k);
				je.w[at] = k & 1 ? (je.w[at] & 0xFFFF0000u) | id : (je.w[at] & 0xFFFFu) | uint32_t(id) << 16;
			}
			waist_radius(b, body, donor, je);
			v.push_back(je);
			break;
		}
	}
	return v;
}
// each donor's models (its head's, its upper body's, its lower body's; the joints it lends), and the body's own they
// take the place of
std::vector<std::pair<int, std::vector<uint16_t>>> donor_models(const Model3 &b, const Sites &s, int body, const Donors &d)
{
	std::vector<std::pair<int, std::vector<uint16_t>>> v;
	if (d.head >= 0) v.push_back({ d.head, head_models(head_of(b, s, d.head)) });
	for (int upper : { 1, 0 }) {
		const int D = upper ? d.upper : d.lower;
		if (D < 0) continue;
		std::vector<uint16_t> m = part_models(b, s, D, upper);
		for (const auto &[bi, di] : joint_swaps(b, s, body, D, upper)) m.push_back(di);
		v.push_back({ D, m });
	}
	return v;
}
std::vector<uint16_t> replaced_models(const Model3 &b, const Sites &s, int body, const Donors &d)
{
	std::vector<uint16_t> v;
	if (d.head >= 0) v = head_models(head_of(b, s, body));
	for (int upper : { 1, 0 }) {
		const int D = upper ? d.upper : d.lower;
		if (D < 0) continue;
		for (uint16_t id : part_models(b, s, body, upper)) v.push_back(id);
		for (const auto &[bi, di] : joint_swaps(b, s, body, D, upper)) v.push_back(bi);
	}
	return v;
}

// The donors' textures as islands (overlapping places merged, in 32-texel cells; each donor's own) and where each goes
// on the body: where it is, when the body keeps nothing there and the place is the body's or free; else the first room
// that is (place 0 and other sets' places never)
struct Island
{
	unsigned x, y, w, h, nx, ny;   // (its box and where it goes: texels once planned)
	int donor;
	std::vector<uint8_t> cells;    // (its 32 x 32 cells drawn, in its box, w / 32 x h / 32: islands' boxes may overlap)
	std::vector<uint8_t> named;    // (and those its textures name whole: where a polygon's texture starts)
	bool has(unsigned tx, unsigned ty) const { return tx >= x && tx < x + w && ty >= y && ty < y + h && named[(ty - y) / 32 * (w / 32) + (tx - x) / 32]; }
	// (at half size, when the body has no room for it whole: each way it can (every texture in it starting an even number
	// of cells in and 64 or more across), its texels averaged 2 to 1 and its polygons' sizes and coordinates halved; what
	// it takes where it goes, fw x fh, its cells fcells: its own box and cells when whole)
	unsigned sx = 1, sy = 1, fw = 0, fh = 0;
	bool can_x = false, can_y = false;
	std::vector<uint8_t> fcells;
	bool halved() const { return sx > 1 || sy > 1; }
	bool moved() const { return nx != x || ny != y || halved(); }
};
struct Plan { bool ok = false; std::string why; Why code = WHY_NONE; int who = -1; std::vector<Island> islands; };
// The models of a costume's lists with no copy in the ROM's model table (size 0: the game draws them straight from the
// ROM, their texture places fixed) and the places they draw, by a survey of every costume in a match (vf3study survey,
// random play, both sides): their places can't be read from the table, and a donor's texels put there showed on them
struct RomDrawn { int costume; uint16_t id; std::vector<std::array<uint16_t, 4>> rects; };   // (logical x, y, w, h)
const RomDrawn ROM_DRAWN[] = {
	{ 5, 0x25, { { 1024, 192, 64, 64 }, { 256, 256, 128, 256 } } },
	{ 5, 0x26, { { 1024, 192, 64, 64 }, { 1408, 0, 128, 256 }, { 256, 256, 128, 256 } } },
	{ 6, 0x34, { { 512, 256, 128, 256 }, { 768, 192, 128, 32 } } },
	{ 6, 0x35, { { 640, 256, 128, 256 }, { 768, 192, 128, 32 } } },
	{ 18, 0x37B, { { 128, 256, 64, 256 }, { 1280, 64, 128, 64 }, { 1408, 64, 64, 64 }, { 704, 448, 64, 64 }, { 896, 64, 128, 64 } } },
	{ 18, 0x37C, { { 128, 256, 64, 256 }, { 1280, 64, 128, 64 }, { 1408, 64, 64, 64 }, { 704, 448, 64, 64 }, { 896, 64, 128, 64 } } },
	{ 19, 0x3BE, { { 1280, 128, 128, 64 }, { 1280, 192, 128, 64 }, { 512, 256, 128, 256 } } },
	{ 19, 0x3BF, { { 1280, 128, 128, 64 }, { 1280, 192, 128, 64 }, { 512, 256, 128, 256 } } },
	{ 21, 0x415, { { 1280, 0, 128, 256 }, { 896, 192, 128, 64 } } },
	{ 21, 0x416, { { 1280, 0, 128, 256 }, { 896, 192, 128, 64 } } },
};

// The costumes the game makes shine (Revision D 0x450F8, from its tasks for them each frame: Kage's second outfit's
// trousers, 0x2D4-0x2E4, 0xFF0, 0xFF1, 0x105F, 0x1060; Sarah's first's, Dural's): their shiny models' texture put at one
// place by costume (its x and y bits from 0x126078 and the like, the row's), logical
struct Shine { int costume; unsigned x, y; };
const Shine SHINE[] = { { 2, 0, 256 }, { 9, 256, 0 }, { 16, 0, 256 } };

// The body's own parts a look keeps (the half that isn't a donor's: its part list's models, its hands', its joints'):
// their textures can move too. A body's kept textures lie scattered over its places, and a donor's sheet often needs
// a whole place free: 56 of the 312 mixes of one fighter's chest or legs on another had no room (every other top on
// Pai or Aoi). So where the donors' islands find no room among them, the kept parts' islands make way
std::vector<uint16_t> kept_models(const Model3 &b, const Sites &s, int body, const Donors &d)
{
	std::vector<uint16_t> v;
	if (d.upper < 0 && d.lower < 0) return v;
	std::vector<uint16_t> lists = rom_list(b, s.list_a, body);
	for (uint16_t id : rom_list(b, s.list_b, body)) lists.push_back(id);
	// (but the shiny ones: the game's shine (Revision D 0x450F8, each frame) puts their textures back at the costume's
	// one place, whatever the copy says; Kage's second outfit's trousers came out in a borrowed top's cloth, the owner)
	const auto shine = std::find_if(std::begin(SHINE), std::end(SHINE), [&](const Shine &sh) { return sh.costume == body; });
	auto shiny = [&](uint16_t id) {
		if (shine == std::end(SHINE)) return false;
		std::vector<uint32_t> w;
		bool at = false;
		if (rom_model(b, id, w))
			each_texture(w, [&](uint32_t &h4, uint32_t &h5, uint32_t) { at |= tex_x(h4, h5) == shine->x && logical_y(tex_y(h5)) == shine->y; });
		return at;
	};
	auto put = [&](uint16_t id) {
		if (std::find(lists.begin(), lists.end(), id) != lists.end() && std::find(v.begin(), v.end(), id) == v.end() && model_size(b, id) && !shiny(id)) v.push_back(id);
	};
	for (int upper : { 1, 0 }) {
		if ((upper ? d.upper : d.lower) >= 0) continue;
		for (uint16_t id : part_models(b, s, body, upper)) put(id);
		for (int k = 0; k < 20; k++) {
			const uint32_t w = joint_word(b, s, body, k);
			if (upper_joint(k) == bool(upper) && w != 0xFFFFFFFF && uint16_t(w) != 0xFFFF) put(uint16_t(w));
		}
	}
	// (and the rest of its lists it keeps: its head's models, its hair's and cloth's pieces, the joints a donor doesn't
	// lend. On Jacky his hair's two sheets (C8, 109: 512 x 224 each) held what room a donor's chest needed, fixed)
	const std::vector<uint16_t> gone = replaced_models(b, s, body, d);
	for (uint16_t id : lists) if (std::find(gone.begin(), gone.end(), id) == gone.end()) put(id);
	return v;
}
constexpr int PACK_TRIES = 200;
// (cheapest false: the first plan that fits, for whether one does)
Plan plan_for(const Model3 &b, const Sites &s, int body, const Donors &d, bool cheapest = true)
{
	Plan pl;
	if (d.head >= 0) {
		if (!head_of(b, s, body).ok) { pl.why = "this body has no head of its own to take off"; pl.code = WHY_NO_OWN_HEAD; return pl; }
		if (!head_of(b, s, d.head).ok) { pl.why = "this head isn't one piece"; pl.code = WHY_HEAD_ONE; return pl; }
	}
	for (int c : { d.upper, d.lower })
		if (c >= 0 && (c % 13 == 9 || body % 13 == 9)) { pl.why = "Dural's chrome is one piece"; pl.code = WHY_CHROME; return pl; }
	// (Kage 2P's clothes: the game stamps his shiny models' texture place each frame by the costume wearing them (Revision D
	// 0x450F8, from tasks about 0x44A00-0x44F10: SHINE's), so on another body his shirt drew that body's own cloth and his
	// trousers lost their shins)
	for (int c : { d.upper, d.lower })
		if (c == 16 && body != 16) { pl.why = "Kage 2P's clothes only shine on his own body"; pl.code = WHY_SHINE; pl.who = c; return pl; }
	// the cells: 64 x 16 (2048 x 512 logical); usable: the body's places (its head set's, its body set's) and the free
	// ones; used: every texture of the body's it keeps
	constexpr int CW = 64, CH = 16;
	std::vector<uint8_t> usable(CW * CH, 0), used(CW * CH, 0);
	const Places pb = places_of(b, s, body);
	for (int place = 1; place < 12; place++) {
		const bool body_set = place >= pb.body_first && place < pb.body_first + pb.body_n;
		const bool head_set = place <= pb.head_n;
		if (!body_set && !head_set && place < pb.body_first) continue;   // (another set's)
		const int cx = (place & 7) * 8, cy = place < 8 ? 0 : 8;
		for (int y = cy; y < cy + 8; y++) for (int x = cx; x < cx + 8; x++) usable[size_t(y * CW + x)] = 1;
	}
	const std::vector<uint16_t> gone = replaced_models(b, s, body, d);
	static const bool whole_textures = getenv("VF3_WHOLE_TEXTURES") != nullptr;   // TESTONLY: every texture's whole square, as before
	auto mark = [&](uint16_t id, std::vector<uint8_t> &grid) {
		std::vector<uint32_t> w;
		if (!rom_model(b, id, w)) return;
		each_cover(w, [&](unsigned x, unsigned y, unsigned tw, unsigned th, unsigned u0, unsigned v0, unsigned u1, unsigned v1) {
			if (whole_textures) u0 = v0 = 0, u1 = tw - 1, v1 = th - 1;
			for (unsigned cy = (y + v0) / 32; cy <= (y + v1) / 32 && cy < CH; cy++)
				for (unsigned cx = (x + u0) / 32; cx <= (x + u1) / 32 && cx < CW; cx++) grid[cy * CW + cx] = 1;
		});
	};
	// (under another head: the body's head pieces its code draws are emptied, and its chest's polygons from its head set,
	// so their texels are free)
	std::vector<uint16_t> emptied;
	uint32_t chest = 0xFFFFFFFF, head_set = 0;
	if (d.head >= 0) {
		emptied = HEAD_CHAINS[body];
		for (uint16_t id : head_pieces(b, s, body)) emptied.push_back(id);
		if ((EMPTY_CHEST_HEAD_POLYS || RETEXTURE_CHEST_HEAD_POLYS) && d.upper < 0) {
			chest = b.peek32(b.peek32(b.peek32(s.costume_table + 4 * uint32_t(body))) + 8);
			for (int p = 1; p <= pb.head_n && p < 12; p++) head_set |= 1u << p;
			std::vector<uint32_t> w;
			if (chest == 0xFFFFFFFF || !rom_model(b, uint16_t(chest), w) || !chest_head_polys(w, head_set)) chest = 0xFFFFFFFF;
		}
	}
	if (getenv("VF3_PLAN_DEBUG")) {
		for (int c : { body, d.head }) if (c >= 0) { const Places q = places_of(b, s, c); fprintf(stderr, "plan %d: places %d head 1-%d body %d+%d\n", body, c, q.head_n, q.body_first, q.body_n); }
		fprintf(stderr, "plan %d: donors %d %d %d gone", body, d.head, d.upper, d.lower);
		for (uint16_t id : gone) fprintf(stderr, " %X", id);
		fprintf(stderr, " emptied");
		for (uint16_t id : emptied) fprintf(stderr, " %X", id);
		fprintf(stderr, " chest %X\n", chest);
	}
	static const bool no_own = getenv("VF3_NO_OWN_ISLANDS") != nullptr;   // TESTONLY: the body's kept textures never moved, as before
	std::vector<uint16_t> own = no_own ? std::vector<uint16_t>() : kept_models(b, s, body, d);
	own.erase(std::remove_if(own.begin(), own.end(), [&](uint16_t id) {
		return (chest != 0xFFFFFFFF && id == uint16_t(chest)) || std::find(gone.begin(), gone.end(), id) != gone.end() || std::find(emptied.begin(), emptied.end(), id) != emptied.end();
	}), own.end());
	for (uint32_t list : { s.list_a, s.list_b })
		for (uint16_t id : rom_list(b, list, body)) {
			if (std::find(gone.begin(), gone.end(), id) != gone.end() || std::find(emptied.begin(), emptied.end(), id) != emptied.end()) continue;
			if (std::find(own.begin(), own.end(), id) != own.end()) continue;   // (islands of its own, below)
			if (chest != 0xFFFFFFFF && id == uint16_t(chest)) {
				std::vector<uint32_t> w;
				if (!rom_model(b, id, w)) continue;
				std::vector<uint32_t> later(w.begin() + long(first_model_words(w)), w.end());   // (its later models: kept as they are)
				w.resize(first_model_words(w));
				each_texture(later, [&](uint32_t &h4, uint32_t &h5, uint32_t h3) {
					const unsigned x = tex_x(h4, h5), y = logical_y(tex_y(h5)), tw = tex_w(h3), th = tex_h(h3);
					for (unsigned cy = y / 32; cy < (y + th + 31) / 32 && cy < CH; cy++)
						for (unsigned cx = x / 32; cx < (x + tw + 31) / 32 && cx < CW; cx++) used[cy * CW + cx] = 1;
				});
				each_texture(w, [&](uint32_t &h4, uint32_t &h5, uint32_t h3) {
					const unsigned x = tex_x(h4, h5), y = logical_y(tex_y(h5)), tw = tex_w(h3), th = tex_h(h3);
					bool head = true;
					for (unsigned yy = y >> 8; yy <= (y + th - 1) >> 8; yy++)
						for (unsigned xx = x >> 8; xx <= (x + tw - 1) >> 8; xx++)
							if (yy > 1 || xx > 7 || !(head_set >> (yy * 8 + xx) & 1)) head = false;
					if (head) return;
					for (unsigned cy = y / 32; cy < (y + th + 31) / 32 && cy < CH; cy++)
						for (unsigned cx = x / 32; cx < (x + tw + 31) / 32 && cx < CW; cx++) used[cy * CW + cx] = 1;
				});
				continue;
			}
			mark(id, used);
		}
	// (a head whose assembly the game draws straight from the ROM, Akira's hair and headband: its texels are somewhere
	// in its head set, in no model we can read. Under a borrowed chest his hair's tips came out in the chest's cloth
	// (Lau's green), so while the head stays its whole head set does)
	if (d.head < 0) {
		const Head hb = head_of(b, s, body);
		if (hb.ok && b.peek32(0xFFA10000 + 8 * uint32_t(hb.assembly)) == 0)
			for (int place = 1; place <= pb.head_n && place < 8; place++)
				for (int y = 0; y < 8; y++) for (int x = place * 8; x < place * 8 + 8; x++) used[size_t(y * CW + x)] = 1;
	}
	for (const RomDrawn &r : ROM_DRAWN) {
		if (r.costume != body || std::find(gone.begin(), gone.end(), r.id) != gone.end()) continue;
		for (const auto &q : r.rects)
			for (unsigned cy = q[1] / 32u; cy < (q[1] + q[3] + 31u) / 32u && cy < unsigned(CH); cy++)
				for (unsigned cx = q[0] / 32u; cx < (q[0] + q[2] + 31u) / 32u && cx < unsigned(CW); cx++) used[cy * CW + cx] = 1;
	}
	// each donor's islands: its textures' places, those that overlap joined (each moved whole, so a texture's place stays
	// in one)
	std::vector<std::pair<int, std::vector<uint16_t>>> lenders = donor_models(b, s, body, d);
	if (!own.empty()) lenders.push_back({ body, own });
	std::vector<std::vector<uint32_t>> island_models;   // (each island's models: the donor's costume << 16 | id)
	for (const auto &[donor, models] : lenders) {
		std::vector<std::array<unsigned, 4>> rects;   // (in cells: x0, y0, x1, y1 inclusive)
		std::vector<std::vector<uint16_t>> rect_models;
		std::vector<uint8_t> drawn(CW * CH, 0);       // (the cells its polygons draw)
		std::vector<size_t> rect_island;               // (each rect's island, once made; SIZE_MAX none)
		for (uint16_t id : models) {
			std::vector<uint32_t> w;
			if (!rom_model(b, id, w)) continue;
			each_cover(w, [&](unsigned x, unsigned y, unsigned tw, unsigned th, unsigned u0, unsigned v0, unsigned u1, unsigned v1) {
				const std::array<unsigned, 4> r = { x / 32, y / 32, std::min<unsigned>(CW, (x + tw + 31) / 32) - 1, std::min<unsigned>(CH, (y + th + 31) / 32) - 1 };
				if (r[0] > r[2] || r[1] > r[3]) return;
				const auto at = std::find(rects.begin(), rects.end(), r);
				if (at == rects.end()) rects.push_back(r), rect_models.push_back({ id });
				else if (auto &m = rect_models[size_t(at - rects.begin())]; std::find(m.begin(), m.end(), id) == m.end()) m.push_back(id);
				if (whole_textures) u0 = v0 = 0, u1 = tw - 1, v1 = th - 1;
				for (unsigned cy = (y + v0) / 32; cy <= (y + v1) / 32 && cy < CH; cy++)
					for (unsigned cx = (x + u0) / 32; cx <= (x + u1) / 32 && cx < CW; cx++) drawn[cy * CW + cx] = 1;
			});
		}
		std::vector<size_t> group(rects.size());
		rect_island.assign(rects.size(), SIZE_MAX);
		for (size_t i = 0; i < group.size(); i++) group[i] = i;
		std::function<size_t(size_t)> root = [&](size_t i) { return group[i] == i ? i : group[i] = root(group[i]); };
		for (size_t i = 0; i < rects.size(); i++)
			for (size_t j = i + 1; j < rects.size(); j++) {
				const auto &p = rects[i], &q = rects[j];
				if (p[0] <= q[2] && q[0] <= p[2] && p[1] <= q[3] && q[1] <= p[3]) group[root(i)] = root(j);
			}
		for (size_t g = 0; g < rects.size(); g++) {
			if (root(g) != g) continue;
			Island is{ 9999, 9999, 0, 0, 0, 0, donor, {} };
			unsigned x1 = 0, y1 = 0;
			for (size_t i = 0; i < rects.size(); i++)
				if (root(i) == g) is.x = std::min(is.x, rects[i][0]), is.y = std::min(is.y, rects[i][1]), x1 = std::max(x1, rects[i][2]), y1 = std::max(y1, rects[i][3]);
			is.w = x1 - is.x + 1, is.h = y1 - is.y + 1;
			is.cells.assign(is.w * is.h, 0);
			is.named.assign(is.w * is.h, 0);
			for (size_t i = 0; i < rects.size(); i++)
				if (root(i) == g)
					for (unsigned y = rects[i][1]; y <= rects[i][3]; y++)
						for (unsigned x = rects[i][0]; x <= rects[i][2]; x++) is.named[(y - is.y) * is.w + x - is.x] = 1, is.cells[(y - is.y) * is.w + x - is.x] = drawn[y * CW + x];
			// (the body's own on texels that stay anyway (Akira's head set): left where it is)
			if (donor == body) {
				bool fixed = true;
				for (unsigned y = 0; y < is.h && fixed; y++)
					for (unsigned x = 0; x < is.w && fixed; x++) if (is.cells[y * is.w + x] && !used[(is.y + y) * CW + is.x + x]) fixed = false;
				if (fixed) continue;
			}
			std::vector<uint32_t> ms;
			for (size_t i = 0; i < rects.size(); i++)
				if (root(i) == g) for (uint16_t id : rect_models[i]) if (std::find(ms.begin(), ms.end(), uint32_t(donor) << 16 | id) == ms.end()) ms.push_back(uint32_t(donor) << 16 | id);
			is.fw = is.w, is.fh = is.h, is.fcells = is.cells;
			if (donor != body) {
				is.can_x = is.can_y = true;
				for (size_t i = 0; i < rects.size(); i++)
					if (root(i) == g) {
						if ((rects[i][0] - is.x) % 2 || rects[i][2] - rects[i][0] + 1 < 2) is.can_x = false;
						if ((rects[i][1] - is.y) % 2 || rects[i][3] - rects[i][1] + 1 < 2) is.can_y = false;
					}
			}
			for (size_t i = 0; i < rects.size(); i++) if (root(i) == g) rect_island[i] = pl.islands.size();
			island_models.push_back(ms);
			pl.islands.push_back(is);
		}
		// (half size only where each vertex's coordinates serve polygons of the one island: a vertex shared with another
		// island's polygon, or with one whose coordinates count another way, keeps both whole)
		if (donor != body)
			for (uint16_t id : models) {
				std::vector<uint32_t> w;
				if (!rom_model(b, id, w)) continue;
				std::map<size_t, std::pair<size_t, uint32_t>> users;   // (a vertex's coordinates' word: its island, its polygons' scale bit)
				each_poly(w, [&](size_t, const uint32_t *h, const size_t *uvw, int count) {
					if (!((h[6] & 0x400) && (h[4] >> 6 & 1))) return;
					const unsigned x = tex_x(h[4], h[5]), y = logical_y(tex_y(h[5])), tw = tex_w(h[3]), th = tex_h(h[3]);
					const std::array<unsigned, 4> r = { x / 32, y / 32, std::min<unsigned>(CW, (x + tw + 31) / 32) - 1, std::min<unsigned>(CH, (y + th + 31) / 32) - 1 };
					const auto at = std::find(rects.begin(), rects.end(), r);
					if (at == rects.end()) return;
					const size_t isl = rect_island[size_t(at - rects.begin())];
					if (isl == SIZE_MAX) return;
					const uint32_t whole = h[1] & 0x40;
					for (int k = 0; k < count; k++) {
						if (uvw[k] == SIZE_MAX) { pl.islands[isl].can_x = pl.islands[isl].can_y = false; continue; }
						// (whole-texel coordinates become eighths: no more than 16 bits)
						const uint32_t t = __builtin_bswap32(w[uvw[k]]);
						if (whole && ((t >> 16) >= 8192 || (t & 0xFFFF) >= 8192)) pl.islands[isl].can_x = pl.islands[isl].can_y = false;
						auto [it, fresh] = users.insert({ uvw[k], { isl, whole } });
						if (!fresh && (it->second.first != isl || it->second.second != whole))
							for (size_t o : { isl, it->second.first }) pl.islands[o].can_x = pl.islands[o].can_y = false;
					}
				});
			}
	}
	// place them: as they are if free, else the first room (within a band)
	std::vector<uint8_t> taken(CW * CH, 0);
	auto fits = [&](unsigned x, unsigned y, const Island &is) {
		if (x + is.fw > CW || y + is.fh > CH || (y < 8 && y + is.fh > 8)) return false;
		for (unsigned yy = 0; yy < is.fh; yy++)
			for (unsigned xx = 0; xx < is.fw; xx++) {
				if (!is.fcells[yy * is.fw + xx]) continue;
				const size_t c = (y + yy) * CW + x + xx;
				if (!usable[c] || used[c] || taken[c]) return false;
			}
		return true;
	};
	auto take = [&](unsigned x, unsigned y, const Island &is) {
		for (unsigned yy = 0; yy < is.fh; yy++) for (unsigned xx = 0; xx < is.fw; xx++) if (is.fcells[yy * is.fw + xx]) taken[(y + yy) * CW + x + xx] = 1;
	};
	// (packed largest first, row by row; the same by height or width first, or column by column; a borrowed upper body's
	// textures often only fit so. 133 of the 1,250 single top or legs mixes had the cells free but none of these orders
	// fit them, so then shuffled orders too)
	auto area = [&](size_t i) { return std::count(pl.islands[i].fcells.begin(), pl.islands[i].fcells.end(), 1); };
	// (the body's own islands: at home wherever nothing was put (their cells may be a fixed model's too), else moved)
	auto home_free = [&](const Island &is) {
		for (unsigned yy = 0; yy < is.fh; yy++)
			for (unsigned xx = 0; xx < is.fw; xx++) if (is.fcells[yy * is.fw + xx] && taken[(is.y + yy) * CW + is.x + xx]) return false;
		return true;
	};
	size_t miss = 0;
	uint32_t seq = 0;
	uint64_t best_cost = 0;
	std::vector<std::pair<unsigned, unsigned>> best;
	// (first with the body's own all at home, as they always were; then the donors' first and the body's own making way)
	// (and when none of those fit: every island in turn first fit, the order shuffled by a fixed sequence (the same plan on
	// every machine: online both sides make it), the larger ones still first, at most PACK_TRIES times)
	auto next = [&]() { seq ^= seq << 13; seq ^= seq >> 17; seq ^= seq << 5; return seq; };
	// (of the plans that fit, the one with the fewest model bytes moved: each model with a texture moved is copied into
	// the side's block, which a look of every fighter's shares; one that moves none ends the search)
	auto keep = [&]() {
		std::vector<uint32_t> moved;
		for (size_t i = 0; i < pl.islands.size(); i++)
			if (pl.islands[i].moved())
				for (uint32_t m : island_models[i]) if (std::find(moved.begin(), moved.end(), m) == moved.end()) moved.push_back(m);
		uint64_t cost = 0;
		for (uint32_t m : moved) cost += model_size(b, uint16_t(m));
		if (cost < best_cost) {
			best_cost = cost;
			best.clear();
			for (const Island &is : pl.islands) best.push_back({ is.nx, is.ny });
		}
		return cost == 0 || !cheapest;
	};
	auto pack = [&]() {
		seq = 0x9E3779B9u, best_cost = ~uint64_t(0), best.clear(), miss = 0;
		for (int v = 0; v < 12 + PACK_TRIES; v++) {
			std::vector<size_t> order(pl.islands.size());
			for (size_t i = 0; i < order.size(); i++) order[i] = i;
			const int key = v % 3;
			const bool by_col = v % 6 >= 3, make_way = v >= 6, shuffled = v >= 12;
			if (make_way && own.empty() && !shuffled) continue;
			if (shuffled) {
				std::vector<uint32_t> r(order.size());
				for (uint32_t &x : r) x = next();
				// (by area in bands of a place's quarter, so a whole place's island still goes before the small ones)
				std::stable_sort(order.begin(), order.end(), [&](size_t i, size_t j) {
					const long ai = area(i) / 16, aj = area(j) / 16;
					return ai != aj ? ai > aj : r[i] < r[j];
				});
			} else
				std::stable_sort(order.begin(), order.end(), [&](size_t i, size_t j) {
					const Island &p = pl.islands[i], &q = pl.islands[j];
					if (key == 1 && p.fh != q.fh) return p.fh > q.fh;
					if (key == 2 && p.fw != q.fw) return p.fw > q.fw;
					return area(i) > area(j);
				});
			std::fill(taken.begin(), taken.end(), 0);
			std::vector<bool> placed(pl.islands.size(), false);
			auto first_fit = [&](size_t i) {
				Island &is = pl.islands[i];
				for (unsigned a0 = 0; a0 < unsigned(by_col ? CW : CH) && !placed[i]; a0++)
					for (unsigned a1 = 0; a1 < unsigned(by_col ? CH : CW) && !placed[i]; a1++) {
						const unsigned x = by_col ? a0 : a1, y = by_col ? a1 : a0;
						if (fits(x, y, is)) { is.nx = x, is.ny = y; take(x, y, is); placed[i] = true; }
					}
				return bool(placed[i]);
			};
			auto at_home = [&](size_t i) { Island &is = pl.islands[i]; is.nx = is.x, is.ny = is.y; take(is.x, is.y, is); placed[i] = true; };
			if (shuffled) {
				// (each island first fit; or where it is when that's free, else first fit; or those that stay all first)
				miss = pl.islands.size();
				const int mode = v % 3;
				if (mode == 1) for (size_t i : order) if (fits(pl.islands[i].x, pl.islands[i].y, pl.islands[i])) at_home(i);
				for (size_t i : order) {
					if (placed[i]) continue;
					if (mode && fits(pl.islands[i].x, pl.islands[i].y, pl.islands[i])) at_home(i);
					else if (!first_fit(i)) { miss = i; break; }
				}
				if (miss == pl.islands.size() && keep()) break;
				continue;
			}
			if (!make_way) for (size_t i : order) if (pl.islands[i].donor == body) at_home(i);
			for (size_t i : order) {   // (first those that stay)
				Island &is = pl.islands[i];
				if (is.donor != body && fits(is.x, is.y, is)) at_home(i);
			}
			miss = pl.islands.size();
			for (size_t i : order) {
				if (placed[i] || pl.islands[i].donor == body) continue;
				if (!first_fit(i)) { miss = i; break; }
			}
			if (miss == pl.islands.size() && make_way) {
				for (size_t i : order) if (!placed[i] && home_free(pl.islands[i])) at_home(i);
				for (size_t i : order) if (!placed[i] && !first_fit(i)) { miss = i; break; }
			}
			if (miss == pl.islands.size() && keep()) break;
		}
		if (!best.empty()) {
			for (size_t i = 0; i < pl.islands.size(); i++) pl.islands[i].nx = best[i].first, pl.islands[i].ny = best[i].second;
			miss = pl.islands.size();
		}
		return miss == pl.islands.size();
	};
	// (and when the whole textures find no room: the donors' islands at half size, as few as fit, the ones that save the
	// most cells first: 1, 2, 4 ... of them, then all that can be)
	static const bool half_all = getenv("VF3_HALF_ALL") != nullptr;   // TESTONLY: every island that can, at half size
	if (half_all || !pack()) {
		auto halve = [&](Island &is) {
			is.sx = is.can_x ? 2 : 1, is.sy = is.can_y ? 2 : 1;
			is.fw = (is.w + is.sx - 1) / is.sx, is.fh = (is.h + is.sy - 1) / is.sy;
			is.fcells.assign(is.fw * is.fh, 0);
			for (unsigned y = 0; y < is.h; y++)
				for (unsigned x = 0; x < is.w; x++) if (is.cells[y * is.w + x]) is.fcells[y / is.sy * is.fw + x / is.sx] = 1;
		};
		std::vector<size_t> can;
		std::vector<long> saves(pl.islands.size(), 0);
		for (size_t i = 0; i < pl.islands.size(); i++) {
			Island t = pl.islands[i];
			if (!t.can_x && !t.can_y) continue;
			halve(t);
			saves[i] = std::count(t.cells.begin(), t.cells.end(), 1) - std::count(t.fcells.begin(), t.fcells.end(), 1);
			if (saves[i] > 0) can.push_back(i);
		}
		std::stable_sort(can.begin(), can.end(), [&](size_t i, size_t j) { return saves[i] > saves[j]; });
		for (size_t k = half_all ? can.size() : 1, done = 0; done < can.size(); k *= 2) {
			for (; done < std::min(k, can.size()); done++) halve(pl.islands[can[done]]);
			if (pack()) break;
		}
	}
	if (miss != pl.islands.size()) {
		const Island &is = pl.islands[miss];
		if (getenv("VF3_PLAN_DEBUG")) {
			fprintf(stderr, "plan %d: island %u,%u %ux%u donor %d unplaced\n", body, is.x, is.y, is.w, is.h, is.donor);
			for (int y = 0; y < CH; y++) { for (int x = 0; x < CW; x++) { const size_t c = size_t(y * CW + x); fputc(!usable[c] ? ' ' : taken[c] ? '#' : used[c] ? 'u' : '.', stderr); } fputc('\n', stderr); }
		}
		pl.why = "no room for its textures on this body";
		pl.code = WHY_NO_ROOM;
		return pl;
	}
	for (Island &is : pl.islands) is.x *= 32, is.y *= 32, is.w *= 32, is.h *= 32, is.nx *= 32, is.ny *= 32, is.fw *= 32, is.fh *= 32;
	if (getenv("VF3_PLAN_DEBUG"))
		for (const Island &is : pl.islands) {
			std::string cells;
			for (uint8_t c : is.cells) cells += char('0' + c);
			fprintf(stderr, "plan %d: donor %d island %u,%u %ux%u -> %u,%u /%u,%u cells %s\n", body, is.donor, is.x, is.y, is.w, is.h, is.nx, is.ny, is.sx, is.sy, cells.c_str());
		}
	pl.ok = true;
	return pl;
}

// The frame a costume's skeleton gives its chest (the spine and the neck: bones 1 and 2), against which another's chest
// or hips are too big or too small (the skeleton follows the upper body: its bones 0-9 the upper body's, 10-16 the lower
// body's)
// (square roots, correctly rounded on every machine, where hypot needn't be: what it decides goes in the game's RAM)
double frame_of(const Model3 &b, const Sites &s, int c)
{
	const uint32_t sk = b.peek32(b.peek32(s.costume_table + 4 * uint32_t(c)) + 4);
	auto f = [&](uint32_t i) { const uint32_t v = b.peek32(sk + 4 * i); float x; memcpy(&x, &v, 4); return std::isfinite(x) ? double(x) : 0.0; };
	return std::sqrt(f(3) * f(3) + f(4) * f(4) + f(5) * f(5)) + std::sqrt(f(6) * f(6) + f(7) * f(7) + f(8) * f(8));
}

// A model's words with every vertex at the origin: nothing drawn, the same size (the loads' places as they were)
void empty_model(std::vector<uint32_t> &w)
{
	static const int SHARED[16] = { 0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4 };
	const size_t n = w.size();
	for (size_t i = 0; i + 7 <= n;) {
		const uint32_t h0 = __builtin_bswap32(w[i]), h6 = __builtin_bswap32(w[i + 6]);
		if (h6 == 0) break;
		const int count = (h0 & 0x40) ? 4 : 3, fresh = count - SHARED[h0 & 0xF];
		for (int v = 0; v < fresh; v++)
			for (int k = 0; k < 3; k++) if (i + 7 + size_t(v) * 4 + size_t(k) < n) w[i + 7 + size_t(v) * 4 + size_t(k)] = 0;
		i += 7 + size_t(fresh) * 4;
	}
}

// A model's vertices made k times as far from its origin (its bone's): X, Y and Z the high 24 bits of their words (17.7),
// the low byte (a normal's or a shade) kept
void scale_model(std::vector<uint32_t> &w, float k)
{
	static const int SHARED[16] = { 0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4 };
	const size_t n = w.size();
	for (size_t i = 0; i + 7 <= n;) {
		const uint32_t h0 = __builtin_bswap32(w[i]), h6 = __builtin_bswap32(w[i + 6]);
		if (h6 == 0) break;
		const int count = (h0 & 0x40) ? 4 : 3, fresh = count - SHARED[h0 & 0xF];
		for (int v = 0; v < fresh; v++)
			for (int c = 0; c < 3; c++) {
				const size_t at = i + 7 + size_t(v) * 4 + size_t(c);
				if (at >= n) continue;
				const uint32_t x = __builtin_bswap32(w[at]);
				const int32_t p = int32_t(x) >> 8;
				const int32_t q = std::clamp(int32_t(std::lround(p * k)), -(1 << 23), (1 << 23) - 1);
				w[at] = __builtin_bswap32((uint32_t(q) << 8) | (x & 0xFF));
			}
		i += 7 + size_t(fresh) * 4;
	}
}

// The texture loader's tile k of a set (a costume), unpacked as the game unpacks it (Revision D 0x4C9A8: LZSS, a
// 4,096-byte ring from 0xFEE), its texels as the texture FIFO has them (the words byte-reversed, as 0x4CCE0 does)
bool rom_tile(const Model3 &b, const Sites &s, int set, int k, std::vector<uint32_t> &fifo)
{
	auto pbyte = [&](uint32_t a) { return rom8(b, a); };   // (the program's tables, from the ROM)
	const unsigned v = pbyte(s.tex_bank + uint32_t(set)) & 7;
	const unsigned bank = ((v << 1) | (v >> 2)) & 7;   // (0x18B4's: the 3 bits turned left)
	const uint8_t *base = b.banked.data() + size_t(bank) * 0x800000;
	if (size_t(bank + 1) * 0x800000 > b.banked.size()) return false;
	auto bw = [&](uint32_t a) { return *reinterpret_cast<const uint32_t *>(&base[a & 0x7FFFFC]); };
	auto bb = [&](uint32_t a) { return base[(a & 0x7FFFFF) ^ 3]; };
	const uint32_t idx = b.peek32(0xFF901800 + 4 * uint32_t(set));
	const uint32_t p = b.peek32(0xFF900800 + 4 * (idx + uint32_t(k)));
	if (p == 0xFFFFFFFF || (p >> 23) != 0x1FE) return false;
	if (bw(p) != 2) return false;   // (fighters' tiles: packed)
	uint32_t n = bw(p + 4);
	if (n > 0x2AAB0) return false;
	std::vector<uint8_t> out;
	out.reserve(0x2AAB0);
	uint8_t ring[4096] = {};
	unsigned r = 0xFEE, flags = 0;
	uint32_t in = p + 0x10;
	auto next = [&](uint8_t &c) { if (!n) return false; n--; c = bb(in++); return true; };
	for (;;) {
		flags >>= 1;
		if (!(flags & 0x100)) { uint8_t c; if (!next(c)) break; flags = c | 0xFF00; }
		if (flags & 1) {
			uint8_t c; if (!next(c)) break;
			out.push_back(c); ring[r] = c; r = (r + 1) & 0xFFF;
		} else {
			uint8_t lo, hi; if (!next(lo) || !next(hi)) break;
			const unsigned off = lo | (hi & 0xF0) << 4, len = (hi & 0xF) + 2;
			for (unsigned j = 0; j <= len; j++) { const uint8_t c = ring[(off + j) & 0xFFF]; out.push_back(c); ring[r] = c; r = (r + 1) & 0xFFF; }
		}
	}
	// (the first 4 bytes are where the place goes; the texels from 4 on, each word byte-reversed, then the DMA's swap)
	const size_t words = (out.size() > 4 ? out.size() - 4 : 0) / 4;
	fifo.assign(words, 0);
	for (size_t i = 0; i < words; i++) {
		const uint8_t *q = &out[4 + 4 * i];
		fifo[i] = uint32_t(q[0]) << 24 | uint32_t(q[1]) << 16 | uint32_t(q[2]) << 8 | q[3];
	}
	return words >= 256 * 256 / 2;
}

// A costume's place (1-11) as its texels, from the ROM (its head set's raw tiles, its body set's packed ones), in the order
// the texture upload puts them (model3.cpp's 8 x 8 blocks)
bool place_texels(const Model3 &b, const Sites &s, int c, int place, std::vector<uint16_t> &out)
{
	static const uint8_t DEC[64] = { 1, 0, 5, 4, 9, 8, 13, 12, 3, 2, 7, 6, 11, 10, 15, 14, 17, 16, 21, 20, 25, 24, 29, 28,
		19, 18, 23, 22, 27, 26, 31, 30, 33, 32, 37, 36, 41, 40, 45, 44, 35, 34, 39, 38, 43, 42, 47, 46, 49, 48, 53, 52,
		57, 56, 61, 60, 51, 50, 55, 54, 59, 58, 63, 62 };
	const Places p = places_of(b, s, c);
	std::vector<uint32_t> fifo;
	if (place >= 1 && place <= p.head_n) {
		const unsigned v = rom8(b, s.head_bank + uint32_t(c)) & 7, bank = ((v << 1) | (v >> 2)) & 7;
		const size_t at = size_t(bank) * 0x800000 + size_t(rom8(b, s.head_tiles + 2 * uint32_t(c)) + place - 1) * 0x20018 + 0x14 + 4;
		if (at + 0x20000 > b.banked.size()) return false;
		fifo.resize(0x8000);
		for (size_t i = 0; i < fifo.size(); i++) fifo[i] = __builtin_bswap32(*reinterpret_cast<const uint32_t *>(&b.banked[at + 4 * i]));
	} else if (place >= p.body_first && place < p.body_first + p.body_n) {
		if (!rom_tile(b, s, c, place - p.body_first, fifo) || fifo.size() < 0x8000) return false;
	} else return false;
	const uint16_t *d = reinterpret_cast<const uint16_t *>(fifo.data());
	out.resize(256 * 256);
	for (unsigned y = 0; y < 256; y++)
		for (unsigned x = 0; x < 256; x++) out[y * 256 + x] = d[((y >> 3) * 32 + (x >> 3)) * 64 + DEC[(y & 7) * 8 + (x & 7)]];
	return true;
}

// (the sums of a w x h grid over each cell's (2r+1)^2 neighbours)
std::vector<float> box_sum(const std::vector<float> &v, int w, int h, int r)
{
	std::vector<double> I(size_t(w + 1) * size_t(h + 1), 0);
	for (int y = 0; y < h; y++) {
		double row = 0;
		for (int x = 0; x < w; x++) { row += v[size_t(y) * size_t(w) + size_t(x)]; I[size_t(y + 1) * size_t(w + 1) + size_t(x + 1)] = I[size_t(y) * size_t(w + 1) + size_t(x + 1)] + row; }
	}
	std::vector<float> o(v.size());
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++) {
			const int x0 = std::max(0, x - r), x1 = std::min(w, x + r + 1), y0 = std::max(0, y - r), y1 = std::min(h, y + r + 1);
			auto at = [&](int xx, int yy) { return I[size_t(yy) * size_t(w + 1) + size_t(xx)]; };
			o[size_t(y) * size_t(w) + size_t(x)] = float(at(x1, y1) - at(x0, y1) - at(x1, y0) + at(x0, y0));
		}
	return o;
}

const HeadColours &head_colours(const Model3 &b, int costume)
{
	static std::mutex lock;
	static HeadColours cache[2][fighter_look::COSTUMES];
	static bool done[2][fighter_look::COSTUMES];
	static const HeadColours none;
	const Sites *s = sites_for(b.profile);
	if (!s || costume < 0 || costume >= fighter_look::COSTUMES) return none;
	const int pi = s->tb ? 1 : 0;
	std::lock_guard<std::mutex> g(lock);
	HeadColours &h = cache[pi][costume];
	if (done[pi][costume]) return h;
	done[pi][costume] = true;
	const std::vector<HairPlace> &places = hair_places(costume);
	if (places.empty()) return h;
	// the first band's texels of the costume's places (the rest unknown)
	constexpr int W = 2048, H = 256;
	std::vector<uint16_t> tex(size_t(W) * H, 0);
	std::vector<uint8_t> have(size_t(W) * H, 0);
	for (int place = 1; place < 8; place++) {
		std::vector<uint16_t> t;
		if (!place_texels(b, *s, costume, place, t)) continue;
		for (unsigned y = 0; y < 256; y++)
			for (unsigned x = 0; x < 256; x++) tex[size_t(y) * W + unsigned(place) * 256 + x] = t[y * 256 + x], have[size_t(y) * W + unsigned(place) * 256 + x] = 1;
	}
	// the samples' colours (16 levels a channel), each spread over its neighbours, as shares of their kind
	std::vector<float> hist[2] = { std::vector<float>(4096, 0), std::vector<float>(4096, 0) };   // (skin, hair)
	std::vector<float> lumas;
	for (const HairPlace &p : places) {
		if (p.kind != 'A' && p.kind != 'h' && p.kind != 's') continue;
		for (unsigned y = p.y; y < unsigned(p.y + p.h) && y < unsigned(H); y++)
			for (unsigned x = p.x; x < unsigned(p.x + p.w) && x < unsigned(W); x++) {
				if (!have[size_t(y) * W + x]) continue;
				const Rgb c = texel_rgb(tex[size_t(y) * W + x]);
				hist[p.kind == 's' ? 0 : 1][size_t(colour_bin(c))] += 1;
				if (p.kind != 's') lumas.push_back(luma(c));
			}
	}
	if (lumas.size() < 256) return h;
	std::vector<float> sm[2];
	for (int k = 0; k < 2; k++) {
		sm[k].assign(4096, 0);
		double total = 0;
		for (int r = 0; r < 16; r++)
			for (int gg = 0; gg < 16; gg++)
				for (int bb = 0; bb < 16; bb++) {
					float v = 0;
					for (int dr = -1; dr <= 1; dr++)
						for (int dg = -1; dg <= 1; dg++)
							for (int db = -1; db <= 1; db++) {
								const int R = r + dr, G = gg + dg, B = bb + db;
								if (R >= 0 && R < 16 && G >= 0 && G < 16 && B >= 0 && B < 16) v += hist[k][size_t(R << 8 | G << 4 | B)];
							}
					sm[k][size_t(r << 8 | gg << 4 | bb)] = v, total += v;
				}
		if (total > 0) for (float &v : sm[k]) v = float(v / total);
	}
	h.hist.assign(4096, -1);
	for (size_t i = 0; i < 4096; i++) if (sm[0][i] + sm[1][i] > 2e-5f) h.hist[i] = sm[1][i] / (sm[0][i] + sm[1][i]);
	std::sort(lumas.begin(), lumas.end());
	h.lo = lumas[lumas.size() * 5 / 100], h.hi = lumas[lumas.size() * 95 / 100];
	// each texel: the hair's share of its colour, averaged over its neighbours whose colours were seen (13 x 13); where
	// that's unsure (0.2-0.8), the share of hair among its wider neighbours (33 x 33); a colour neither near the hair's nor
	// the skin's (lips, paint) left as it is
	std::vector<float> wv(size_t(W) * H, 0), pw(size_t(W) * H, 0), hw(size_t(W) * H, 0);
	std::vector<uint8_t> near(size_t(W) * H, 0);
	for (size_t i = 0; i < wv.size(); i++) {
		if (!have[i]) continue;
		const size_t bin = size_t(colour_bin(texel_rgb(tex[i])));
		near[i] = sm[0][bin] + sm[1][bin] > 1e-7f;
		if (h.hist[bin] < 0) continue;
		wv[i] = 1, pw[i] = h.hist[bin], hw[i] = h.hist[bin] > 0.5f ? 1.0f : 0.0f;
	}
	const std::vector<float> sw = box_sum(wv, W, H, 6), sp = box_sum(pw, W, H, 6), sw2 = box_sum(wv, W, H, 16), sh2 = box_sum(hw, W, H, 16);
	h.cls.assign(size_t(W) * H, 3);
	for (size_t i = 0; i < h.cls.size(); i++) {
		if (!have[i]) continue;
		if (sw[i] <= 0 || !near[i]) { h.cls[i] = 0; continue; }
		float q = sp[i] / sw[i];
		if (q > 0.2f && q < 0.8f && sw2[i] > 0) q = sh2[i] / sw2[i];
		const bool amid_skin = sw2[i] > 0 && sh2[i] / sw2[i] < 0.35f;
		h.cls[i] = q >= 0.5f || pw[i] >= 0.95f ? (amid_skin ? 4 : 2) : 1;
		if (costume % 13 == 0 && amid_skin && h.cls[i] == 1 && luma(texel_rgb(tex[i])) < 0.3f) h.cls[i] = 4;   // (Akira's near-black brows: not his samples' colour, but hair)   // (4: hair's colours amid the skin: brows, a moustache)
	}
	// those strokes amid the skin (brows, a moustache, but also lash lines and nostrils in a dark hair's colour): hair where
	// they read as hair, their shade near the hair's own (Lau's brows and moustache), else left as they are (Sarah's dark
	// brows under her blond hair, the owner: brows follow the hair only if they read as hair); bits under 24 texels never
	{
		const float mid = lumas[lumas.size() / 2];
		std::vector<int> comp;
		for (size_t i0 = 0; i0 < h.cls.size(); i0++) {
			if (h.cls[i0] != 4) continue;
			comp.clear();
			comp.push_back(int(i0));
			h.cls[i0] = 5;
			double ls = 0;
			for (size_t k = 0; k < comp.size(); k++) {
				const int i = comp[k], x = i % W, y = i / W;
				ls += luma(texel_rgb(tex[size_t(i)]));
				for (int dy = -1; dy <= 1; dy++)
					for (int dx = -1; dx <= 1; dx++) {
						const int X = x + dx, Y = y + dy;
						if (X < 0 || X >= W || Y < 0 || Y >= H) continue;
						const size_t j = size_t(Y) * W + size_t(X);
						if (h.cls[j] == 4) { h.cls[j] = 5; comp.push_back(int(j)); }
					}
			}
			// (Akira's black brows under his black hair read as hair, the owner, though his hair's samples are lighter: his own
			// hair is drawn straight from the ROM, the samples its lit strands)
			const bool hair = comp.size() >= 24 && (costume % 13 == 0 || std::fabs(float(ls / double(comp.size())) - mid) <= 0.12f);
			for (int i : comp) h.cls[size_t(i)] = hair ? 2 : 0;
		}
	}
	for (const HairPlace &p : places)
		if (p.kind == 'N')
			for (unsigned y = p.y; y < unsigned(p.y + p.h) && y < unsigned(H); y++)
				for (unsigned x = p.x; x < unsigned(p.x + p.w) && x < unsigned(W); x++) h.cls[size_t(y) * W + x] = 0;
	h.ok = true;
	if (getenv("VF3_COLOUR_DEBUG")) fprintf(stderr, "head colours %d: %zu hair samples, luma %.2f-%.2f\n", costume, lumas.size(), h.lo, h.hi);
	return h;
}

// (tests: a costume's head classes and texels, the first band, 2048 x 256: a byte of class then the texel's two)
bool head_classes_dump_(const Model3 &b, int costume, const char *path)
{
	const HeadColours &h = head_colours(b, costume);
	const Sites *s = sites_for(b.profile);
	if (!h.ok || !s) return false;
	FILE *f = fopen(path, "wb");
	if (!f) return false;
	std::vector<uint16_t> row(2048 * 256, 0);
	for (int place = 1; place < 8; place++) {
		std::vector<uint16_t> t;
		if (!place_texels(b, *s, costume, place, t)) continue;
		for (unsigned y = 0; y < 256; y++) for (unsigned x = 0; x < 256; x++) row[y * 2048 + unsigned(place) * 256 + x] = t[y * 256 + x];
	}
	fwrite(h.cls.data(), 1, h.cls.size(), f);
	fwrite(row.data(), 2, row.size(), f);
	fclose(f);
	return true;
}

// The side's looks in RAM: per costume (the fighter's two outfits) a block: the head's costume, the record, the lists,
// the models, the donors' mask, the upper body's and the lower body's costumes; then the record's lists and skeleton
uint32_t heap_at(int side, int buf) { return HEAP + uint32_t(side * 2 + buf) * BUF_SIZE; }
constexpr uint32_t AREA_WORDS = 0x1A000;
constexpr uint32_t LIST_WORDS = 0xEC00;   // (a load list's room in the game's buffer: 0xA0000 up to the nodes' queue at 0xDB000)   // (a side's polygon RAM: player 1's from 0x800, player 2's from 0x1A800)

void ram_put32(Model3 &b, uint32_t a, uint32_t v)
{
	*reinterpret_cast<uint32_t *>(&b.ram[a]) = v;
	if (b.custom_ram.size() == RAM_END - CUSTOM_LO) *reinterpret_cast<uint32_t *>(&b.custom_ram[a - CUSTOM_LO]) = v;
}

// A model's words with its textures' places where the plan puts its donor's islands, in the body's row (a costume's
// models name their own: the first outfit's row 0, the second's row 1; the game moves a side's whole row when it must)
void retarget(std::vector<uint32_t> &w, const Plan &pl, int body, int donor)
{
	const unsigned rowbit = body >= 13 ? 256 : 0;
	auto island_of = [&](unsigned x, unsigned y) -> const Island * {
		for (const Island &is : pl.islands) if (is.donor == donor && is.has(x, y)) return &is;
		return nullptr;
	};
	// (an island at half size: its polygons' texture sizes halved, their coordinates too (each vertex's once; whole-texel
	// ones made eighths, so none is rounded to a whole texel))
	if (std::any_of(pl.islands.begin(), pl.islands.end(), [&](const Island &is) { return is.donor == donor && is.halved(); })) {
		std::vector<uint8_t> done(w.size(), 0);
		each_poly(w, [&](size_t i, const uint32_t *h, const size_t *uvw, int count) {
			if (!((h[6] & 0x400) && (h[4] >> 6 & 1))) return;
			const Island *is = island_of(tex_x(h[4], h[5]), logical_y(tex_y(h[5])));
			if (!is || !is->halved()) return;
			const bool whole = h[1] & 0x40;
			for (int k = 0; k < count; k++) {
				if (uvw[k] == SIZE_MAX || done[uvw[k]]) continue;
				done[uvw[k]] = 1;
				const uint32_t t = __builtin_bswap32(w[uvw[k]]);
				uint32_t u = t >> 16, v = t & 0xFFFF;
				if (whole) u *= 8, v *= 8;
				u = (u + is->sx / 2) / is->sx, v = (v + is->sy / 2) / is->sy;
				w[uvw[k]] = __builtin_bswap32((u & 0xFFFF) << 16 | (v & 0xFFFF));
			}
			uint32_t h3 = h[3];
			if (is->sx > 1) h3 = (h3 & ~0x38u) | (((h3 >> 3 & 7) - 1) << 3);
			if (is->sy > 1) h3 = (h3 & ~0x7u) | ((h3 & 7) - 1);
			w[i + 1] = __builtin_bswap32(h[1] & ~0x40u);
			w[i + 3] = __builtin_bswap32(h3);
		});
	}
	each_texture(w, [&](uint32_t &h4, uint32_t &h5, uint32_t) {
		const unsigned x = tex_x(h4, h5), ym = tex_y(h5), y = logical_y(ym);
		const Island *is = island_of(x, y);
		if (!is || !is->moved()) return;
		const unsigned nx = (x - is->x) / is->sx + is->nx, ny = (y - is->y) / is->sy + is->ny;
		const unsigned my = (ny & 255) | rowbit | (ny >> 8) << 9;
		const unsigned X6 = nx / 32, Y5 = (my / 32) & 0x1F;
		h4 = (h4 & ~0x1Fu) | (X6 >> 1);
		h5 = (h5 & ~0x9Fu) | ((X6 & 1) << 7) | Y5;
	});
}

std::string fighter_name(int c)
{
	std::string n = fighter_look::VF3_CAST[c % 13].name;
	for (size_t i = 1; i < n.size(); i++) if (n[i - 1] != '-') n[i] = char(tolower(n[i]));
	return n;
}

// A body with a look's parts: what the game reads (the load lists, the record's part list, skeleton, joints, hands'
// poses and +0x38 list) and the plan for the donors' textures; or why it can't be
struct Composed
{
	std::string why;
	Why code = WHY_NONE;   // (and the fighter it names, a costume: -1 none)
	int who = -1;
	Plan plan;
	float scale[2] = { 1, 1 };   // (the lower donor's parts and bones, the upper's: made the other's size)
	std::vector<uint16_t> a, bl;
	uint32_t parts[19], skeleton[51], x38[26];
	uint16_t poses[62];
	Head hb, hd;
};
Composed compose(const Model3 &b, const Sites &s, int B, const Donors &d, bool cheapest = true)
{
	Composed cm;
	if (B < 0 || B >= fighter_look::COSTUMES) { cm.why = "not a costume"; cm.code = WHY_COSTUME; return cm; }
	for (int c : { d.head, d.upper, d.lower })
		if (c >= fighter_look::COSTUMES || c == B) { cm.why = "not a costume"; cm.code = WHY_COSTUME; return cm; }
	static const char *allow_env = getenv("VF3_ALLOW");   // TESTONLY: rules left out (f frame, j joints-drawn, b belt, h hips piece, k knee)
	auto allow = [&](char c) { return allow_env && strchr(allow_env, c); };
	// the sizes: the chest's frame against the hips' (the skeleton follows the upper body). Frames against Akira's:
	// Taka-Arashi 1.42, Jeffry 1.08, Wolf 1.06, Sarah and Dural 0.88, Pai and Lion 0.86, Shun 0.83, Aoi 0.82. A third
	// apart is too far as they are (Taka-Arashi's parts on anyone but Jeffry: giant legs, a flat chest as wide as the
	// ring's fence); Jeffry's against the smallest plays as it should (fights watched). Past that the donor's parts and
	// bones are made the other's size (scale_model on the block's copies; the skeleton below): Taka-Arashi's legs on
	// Akira at Akira's size
	if (d.upper >= 0 || d.lower >= 0) {
		const int U = d.upper >= 0 ? d.upper : B, L = d.lower >= 0 ? d.lower : B;
		const double fu = frame_of(b, s, U), fl = std::max(0.01, frame_of(b, s, L)), r = fu / fl;
		if ((r > 1.32 || r < 1 / 1.32) && !allow('f')) {
			const double k = d.upper >= 0 ? fl / fu : r;   // (the scale a whole 4096th: the same on every machine)
			cm.scale[d.upper >= 0 ? 1 : 0] = float(std::round(k * 4096) / 4096);
		}
	}
	// (no rule for a body's chest and arms, or its legs, that its own code moves: Jeffry's and Wolf's chests, Lau's
	// shoes, Kage's second outfit's trousers, list A's. Every such mix, both outfits, played through a fight as it
	// should: the own code moves its parts by their place in the body, whoever's they are)
	// legs (or arms) drawn by the joints, or none (Pai's and Jeffry's shins, Shun's second outfit's: empty models, the
	// joints stretched down them; Aoi's hakama: no legs): another's joints don't bend so, so not swapped. But for
	// Jeffry's legs on another and another's legs on Jeffry or Pai: those play as they should (fights watched: Pai's
	// legs on another came apart at the shins, the feet left on the floor; Aoi's had none). Not Jeffry's on Pai's second
	// outfit, whose trousers are joints of their own: his shoes were left on the floor (a fight, once half size made room).
	// And legs with every joint the body has, and no other, the same size: all of them swapped, each built by the donor's
	// own entry (joint_entries), so the donor's legs as on the donor (Shun's second outfit's on 14 bodies, whole: fights
	// watched)
	auto joints_match = [&](int D) {
		for (int k = 0; k < 20; k++) {
			if (upper_joint(k)) continue;
			const uint32_t bw = joint_word(b, s, B, k), dw = joint_word(b, s, D, k);
			const bool bh = bw != 0xFFFFFFFF && uint16_t(bw) != 0xFFFF, dh = dw != 0xFFFFFFFF && uint16_t(dw) != 0xFFFF;
			// (one the body has and the donor hasn't would stay the body's: 16-19 its shins, mostly, drawn from places the
			// donor's textures now hold: Pai's legs on Wolf, Kage, Lion came out with orange shins. Aoi's hakama has none)
			if (bh != dh || (bh && model_size(b, uint16_t(bw)) != model_size(b, uint16_t(dw)))) return false;
		}
		return true;
	};
	for (int upper : { 1, 0 }) {
		const int D = upper ? d.upper : d.lower;
		if (D < 0 || allow('j')) continue;
		// (not Pai's: orange shins on Lau's second outfit even so; nor Jeffry's, his own rule just below)
		const bool all_swapped = !upper && D % 13 != 6 && D % 13 != 5 && joints_match(D);
		for (int c : { B, D }) {
			if (!upper && (all_swapped || (c == D && D % 13 == 5 && B != 19 && B != 21) || (c == B && (B % 13 == 5 || B % 13 == 6)))) continue;
			const uint32_t parts = b.peek32(b.peek32(s.costume_table + 4 * uint32_t(c)));
			for (int slot : upper ? std::vector<int>{ 5, 6, 9, 10 } : std::vector<int>{ 13, 14, 16, 17 }) {
				const uint32_t w = b.peek32(parts + 4 * uint32_t(slot));
				if (w == 0xFFFFFFFF || uint16_t(w) == 0xFFFF || model_size(b, uint16_t(w)) == 0) {
					cm.why = fighter_name(c) + (c >= 13 ? " 2P" : "") + (upper ? "'s arms are drawn by their joints" : "'s legs are drawn by their joints");
					cm.code = upper ? WHY_JOINTS_ARMS : WHY_JOINTS_LEGS, cm.who = c;
					return cm;
				}
			}
		}
	}
	// a head whose assembly the game draws straight from the ROM (Akira's: his hair and headband, no copy in RAM, so their
	// texture places can't move) can't go on another body: its hair took whatever was in his places there (a face on the
	// back of Jacky's head, the owner)
	if (d.head >= 0) {
		const Head hd = head_of(b, s, d.head);
		if (hd.ok && b.peek32(0xFFA10000 + 8 * uint32_t(hd.assembly)) == 0) {
			cm.why = fighter_name(d.head) + "'s hair is drawn straight from the ROM: it can't go on another body";
			cm.code = WHY_HAIR_ROM, cm.who = d.head % 13;
			return cm;
		}
	}
	// Taka-Arashi's belt and apron are drawn by his own code on his hips and chest: another's chest or legs under them
	// came out in pieces (the owner: broken combos with the larger fighters)
	// (another's top, made his size, goes under them as it should: fights watched, the scale's)
	if (d.lower >= 0 && B % 13 == 12 && !allow('b')) { cm.why = fighter_name(B) + "'s belt and apron stay on: another's body won't go under them"; cm.code = WHY_BELT_APRON, cm.who = B % 13; return cm; }
	// Shun's own piece at his hips (drawn by his code between his hips and legs) hangs out as a long stick under another's
	// legs (Akira's, Wolf's, Taka-Arashi's: seen in matches)
	// (his second outfit has none: others' legs on it played as they should, fights watched; Jeffry's left his shoes on
	// the floor, as on Pai's second outfit: the joints rule above)
	if (d.lower >= 0 && B == 8 && !allow('h')) { cm.why = fighter_name(B) + "'s own piece at the hips won't follow another's legs"; cm.code = WHY_HIPS_PIECE, cm.who = B % 13; return cm; }
	// a donor's legs with joints the body hasn't (Shun has no joints between the hips and knees but the four the knees'):
	// those connectors had no entries of the body's to be built by, and one hung from the hips as a long stick (another's
	// chest with joints Shun hasn't comes out whole: their connectors just aren't drawn)
	if (d.lower >= 0)
		for (int k = 0; k < 20; k++) {
			if (upper_joint(k)) continue;
			const uint32_t bw = joint_word(b, s, B, k), dw = joint_word(b, s, d.lower, k);
			const bool bh = bw != 0xFFFFFFFF && uint16_t(bw) != 0xFFFF, dh = dw != 0xFFFFFFFF && uint16_t(dw) != 0xFFFF;
			if (dh && !bh) { cm.why = fighter_name(d.lower) + (d.lower >= 13 ? " 2P" : "") + "'s legs have joints this body hasn't"; cm.code = WHY_LEG_JOINTS, cm.who = d.lower; return cm; }
		}
	if (static const bool jd = getenv("VF3_JOINT_DEBUG") != nullptr; jd) {   // TESTONLY: each joint, the body's and the donor's, and the entries that build them
		for (int k = 0; k < 20; k++) {
			const int D = upper_joint(k) ? d.upper : d.lower;
			const uint32_t bw = joint_word(b, s, B, k), dw = D >= 0 ? joint_word(b, s, D, k) : 0xFFFFFFFF;
			fprintf(stderr, "JOINT %2d %s body %08x (%u) donor %08x (%u)\n", k, upper_joint(k) ? "U" : "L", bw, bw != 0xFFFFFFFF ? unsigned(model_size(b, uint16_t(bw))) : 0, dw, dw != 0xFFFFFFFF ? unsigned(model_size(b, uint16_t(dw))) : 0);
		}
		for (uint32_t e = ENTRIES_FROM; e + 48 <= 0xFFFFFFF0u && e >= ENTRIES_FROM; e += 4) {
			if (!entry_at(b, e)) continue;
			bool mine = false;
			for (int c : { B, d.upper, d.lower })
				for (int k = 0; c >= 0 && k < 20; k++) { const uint32_t w = joint_word(b, s, c, k); if (w != 0xFFFFFFFF && uint16_t(w) != 0xFFFF && uint16_t(b.peek32(e + 4)) == uint16_t(w)) mine = true; }
			if (!mine) continue;
			fprintf(stderr, "ENTRY %08x:", e);
			for (int k = 0; k < 12; k++) fprintf(stderr, " %08x", b.peek32(e + 4 * uint32_t(k)));
			fprintf(stderr, "\n");
		}
		for (int c = 0; c < fighter_look::COSTUMES; c++) {
			fprintf(stderr, "COSTUME %2d joints", c);
			for (int k = 0; k < 20; k++) {
				const uint32_t w = joint_word(b, s, c, k);
				uint32_t at = 0; int n = 0;
				for (uint32_t e = 0xFFFF0000u; e + 48 <= 0xFFFFFFF0u && e >= 0xFFFF0000u; e += 2)
					for (int h = 0; h < 3; h++) if (w != 0xFFFFFFFF && uint16_t(w) != 0xFFFF && rom16(b, e + 6 + 2 * uint32_t(h)) == uint16_t(w) && (b.peek32(e) >> 16) == 0xFFFF) { if (!at) at = e; n++; }
				fprintf(stderr, " %04x@%04x%s", uint16_t(w), at & 0xFFFF, "",0 ? "" : "");
			}
			fprintf(stderr, "\n");
		}
		for (int upper : { 1, 0 })
			if (const int D = upper ? d.upper : d.lower; D >= 0)
				for (const JointEntry &je : joint_entries(b, s, B, D, upper)) fprintf(stderr, "REPLACED %08x (%s) routine %05x, the body's %05x\n", je.rom, upper ? "upper" : "lower", je.run, joint_routine(b, je.rom));
	}
	cm.plan = plan_for(b, s, B, d, cheapest);
	if (!cm.plan.ok) { cm.why = cm.plan.why; cm.code = cm.plan.code; cm.who = cm.plan.who; return cm; }
	const uint32_t brec = b.peek32(s.costume_table + 4 * uint32_t(B));
	const std::vector<uint16_t> A = rom_list(b, s.list_a, B), Bl = rom_list(b, s.list_b, B);
	// the head: the donor's mesh to face in the body's place (its eyes after when they aren't in it), its assembly and
	// the pieces under it in list B
	std::vector<uint16_t> &a2 = cm.a, &b2 = cm.bl;
	if (d.head >= 0) {
		const Head &hb = cm.hb = head_of(b, s, B), &hd = cm.hd = head_of(b, s, d.head);
		for (uint16_t id : A) {
			if (id == hb.seg.front()) {
				for (uint16_t x : hd.seg) a2.push_back(x);
				for (uint16_t x : hd.eyes_a) if (std::find(A.begin(), A.end(), x) == A.end()) a2.push_back(x);
			}
			if (std::find(hb.seg.begin(), hb.seg.end(), id) == hb.seg.end()) a2.push_back(id);
		}
		for (uint16_t id : Bl) {
			if (hb.assembly_in_b && id == hb.assembly) { if (hd.assembly_in_b) b2.push_back(hd.assembly); continue; }
			if (std::find(hb.extra.begin(), hb.extra.end(), id) != hb.extra.end()) continue;   // (under its own assembly: gone with it)
			b2.push_back(id);
		}
		// (the expressions' faces: the body's out, the head's in, as its lists had them)
		auto has = [](const std::vector<uint16_t> &l, uint16_t id) { return std::find(l.begin(), l.end(), id) != l.end(); };
		b2.erase(std::remove_if(b2.begin(), b2.end(), [&](uint16_t id) { return has(hb.faces, id); }), b2.end());
		a2.erase(std::remove_if(a2.begin(), a2.end(), [&](uint16_t id) { return has(hb.faces, id) && !has(hd.seg, id); }), a2.end());
		const std::vector<uint16_t> DA = rom_list(b, s.list_a, d.head), DB = rom_list(b, s.list_b, d.head);
		for (uint16_t id : hd.faces) {
			if (has(DB, id) && !has(b2, id)) b2.push_back(id);
			else if (has(DA, id) && !has(a2, id)) a2.push_back(id);
		}
		if (!hb.assembly_in_b && hd.assembly_in_b) b2.push_back(hd.assembly);
		for (uint16_t id : hd.extra) b2.push_back(id);
		for (uint16_t id : hd.eyes_b) if (std::find(b2.begin(), b2.end(), id) == b2.end()) b2.push_back(id);
	} else a2 = A, b2 = Bl;
	// the record's lists, the body's; then the donors' parts
	const uint32_t bparts = b.peek32(brec);
	for (uint32_t k = 0; k < 19; k++) cm.parts[k] = b.peek32(bparts + 4 * k);
	if (d.head >= 0) cm.parts[3] = b.peek32(b.peek32(cm.hd.rec) + 4 * 3);
	const uint32_t bsk = b.peek32(brec + 4);
	for (uint32_t k = 0; k < 51; k++) cm.skeleton[k] = b.peek32(bsk + 4 * k);
	const uint32_t bposes = b.peek32(brec + 0x28), bx38 = b.peek32(brec + 0x38);
	for (uint32_t k = 0; k < 62; k++) cm.poses[k] = rom16(b, bposes + 2 * k);
	for (uint32_t k = 0; k < 26; k++) cm.x38[k] = bx38 ? b.peek32(bx38 + 4 * k) : 0;
	for (int upper : { 1, 0 }) {
		const int D = upper ? d.upper : d.lower;
		if (D < 0) continue;
		const uint32_t drec = b.peek32(s.costume_table + 4 * uint32_t(D)), dparts = b.peek32(drec), dsk = b.peek32(drec + 4);
		for (int slot : upper ? std::vector<int>(std::begin(UPPER_SLOTS), std::end(UPPER_SLOTS)) : std::vector<int>(std::begin(LOWER_SLOTS), std::end(LOWER_SLOTS)))
			cm.parts[slot] = b.peek32(dparts + 4 * uint32_t(slot));
		for (uint32_t k = upper ? 0 : 30; k < (upper ? 30u : 51u); k++) {
			cm.skeleton[k] = b.peek32(dsk + 4 * k);
			if (cm.scale[upper] != 1) { float x; memcpy(&x, &cm.skeleton[k], 4); x *= cm.scale[upper]; memcpy(&cm.skeleton[k], &x, 4); }
		}
		if (upper) for (uint32_t k = 2; k < 62; k++) cm.poses[k] = rom16(b, b.peek32(drec + 0x28) + 2 * k);
		// list B: the body's parts out, the donor's in
		std::vector<uint16_t> mine = part_models(b, s, B, upper), theirs = part_models(b, s, D, upper);
		b2.erase(std::remove_if(b2.begin(), b2.end(), [&](uint16_t id) { return std::find(mine.begin(), mine.end(), id) != mine.end(); }), b2.end());
		for (uint16_t id : theirs)
			if (std::find(a2.begin(), a2.end(), id) == a2.end() && std::find(b2.begin(), b2.end(), id) == b2.end()) b2.push_back(id);
	}
	if (d.lower >= 0 && bx38) cm.x38[0] = cm.parts[18];   // (the left foot's, as the ROM's)
	// the side's polygon RAM: every model of both lists
	uint32_t words = 0;
	for (const auto *l : { &a2, &b2 }) for (uint16_t id : *l) words += model_size(b, id);
	if (words > AREA_WORDS) { cm.why = "too big for this body's room"; cm.code = WHY_TOO_BIG; return cm; }
	// each list's models go through the game's load buffer (0xA0000) before the polygon RAM, and the nodes' writes are
	// queued right after it (0xDB000): a list over 0xEC00 words writes over them, and its models' nodes point anywhere
	// (huge stray planes and no hair: Aoi's head on Sarah's second outfit, list B 0xEE99). The head's assembly goes in
	// list A then, when that's what it takes
	auto list_words = [&](const std::vector<uint16_t> &l) { uint32_t n = 0; for (uint16_t id : l) n += model_size(b, id); return n; };
	if (list_words(b2) > LIST_WORDS && d.head >= 0) {
		const auto it = std::find(b2.begin(), b2.end(), cm.hd.assembly);
		if (it != b2.end()) { b2.erase(it); a2.push_back(cm.hd.assembly); }
	}
	if (list_words(a2) > LIST_WORDS || list_words(b2) > LIST_WORDS) { cm.why = "too big for this body's room"; cm.code = WHY_TOO_BIG; return cm; }
	// Akira's legs (either outfit's) on Sarah's first outfit: the preview's deeper stance opens a gap at the knee (the
	// donor's joint-bend list closes it in a fight's stance only); Sarah's second outfit has no room for them anyway
	if (B == 2 && (d.lower == 0 || d.lower == 13) && !allow('k')) { cm.why = "leaves a gap at the knee on this body"; cm.code = WHY_KNEE_GAP; return cm; }
	return cm;
}

// A look's parts for a body: each the look's unless it is the body's own; then, if they won't all go, the most of them
// that will (the head kept first, then the upper body)
Donors donors_for(const Model3 &b, const Sites &s, int B, const Look &l)
{
	Donors d;
	auto ok = [](int8_t c) { return c >= 0 && c < fighter_look::COSTUMES; };
	if (ok(l.head) && l.head != B) d.head = l.head;
	if (ok(l.upper) && l.upper != B) d.upper = l.upper;
	if (ok(l.lower) && l.lower != B) d.lower = l.lower;
	if (!d.any()) return d;
	const Donors tries[] = { d, { d.head, d.upper, -1 }, { d.head, -1, d.lower }, { d.head, -1, -1 }, { -1, d.upper, d.lower }, { -1, d.upper, -1 }, { -1, -1, d.lower } };
	for (const Donors &t : tries)
		if (t.any() && compose(b, s, B, t, false).why.empty()) return t;
	return {};
}

} // namespace

Refusal parts_refusal_of(const Model3 &b, int body, int head, int upper, int lower)
{
	const Sites *s = sites_for(b.profile);
	if (!s) return { "not this program", WHY_PROGRAM, -1 };
	Donors d;
	d.head = head == body ? -1 : head, d.upper = upper == body ? -1 : upper, d.lower = lower == body ? -1 : lower;
	if (!d.any()) return {};
	const Composed cm = compose(b, *s, body, d, false);
	return { cm.why, cm.why.empty() ? WHY_NONE : cm.code == WHY_NONE ? WHY_OTHER : cm.code, cm.code == WHY_NONE ? -1 : cm.who };
}
std::string parts_refusal(const Model3 &b, int body, int head, int upper, int lower) { return parts_refusal_of(b, body, head, upper, lower).why; }
std::string head_refusal(const Model3 &b, int body, int head) { return parts_refusal(b, body, head, -1, -1); }
// (tests: a costume's head pieces, each with its first texture's place: "id x,y wxh"; or the models given)
std::vector<std::string> rect_groups(const Model3 &b, int c)
{
	std::vector<std::string> v;
	const Sites *s = sites_for(b.profile);
	if (!s || c < 0 || c >= fighter_look::COSTUMES) return v;
	for (const Rect &r : costume_rects(b, *s, c)) v.push_back(std::to_string(r.x) + " " + std::to_string(r.y) + " " + std::to_string(r.w) + " " + std::to_string(r.h) + " " + std::to_string(r.group));
	return v;
}
std::vector<uint16_t> load_lists(const Model3 &b, int c)
{
	std::vector<uint16_t> v;
	const Sites *s = sites_for(b.profile);
	if (!s || c < 0 || c >= fighter_look::COSTUMES) return v;
	for (uint32_t list : { s->list_a, s->list_b }) for (uint16_t id : rom_list(b, list, c)) v.push_back(id);
	return v;
}
std::vector<std::string> head_pieces_list(const Model3 &b, int c, const std::vector<uint16_t> *ids)
{
	std::vector<std::string> out;
	const Sites *s = sites_for(b.profile);
	if (!s || (!ids && (c < 0 || c >= fighter_look::COSTUMES))) return out;
	for (uint16_t id : ids ? *ids : head_pieces(b, *s, c)) {
		std::vector<uint32_t> w;
		char t[96];
		std::string tex;
		if (rom_model(b, id, w))
			each_texture(w, [&](uint32_t &h4, uint32_t &h5, uint32_t h3) {
				snprintf(t, sizeof t, " %u,%u,%ux%u", tex_x(h4, h5), logical_y(tex_y(h5)), tex_w(h3), tex_h(h3));
				if (tex.find(t) == std::string::npos) tex += t;
			});
		snprintf(t, sizeof t, "%04X", id);
		out.push_back(t + tex);
	}
	return out;
}

namespace {
// One side's looks' parts into RAM (from scratch: its blocks, lists, records and models, the HB pointers)
// The polygons a model draws in a colour, not a texture (Taka-Arashi's fingers, a hairline): the skin's and the hair's
// turned to the look's, by the textures' class rule (by the model's group: the head's models or the body's), each shaded
// against the costume's own commonest polygon colour of its class (that one becomes the look's colour exactly, as a
// texel of the class's mean brightness does). In the models' copies the block's loads and dynamic copies take, so the
// game draws them so from the round's start (game state, the same on both sides of a match); false: none changed
struct PolyTint { bool want[3] = {}; Rgb to[3]; float ref[3] = { 1, 1, 1 }; const HeadColours *hc = nullptr; };   // (hc: the head's costume's)
template <class F> void each_colour_poly(std::vector<uint32_t> &w, F f)
{
	static const int SHARED[16] = { 0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4 };
	for (size_t i = 0; i + 7 <= w.size();) {
		const uint32_t h0 = __builtin_bswap32(w[i]), h1 = __builtin_bswap32(w[i + 1]), h6 = __builtin_bswap32(w[i + 6]);
		if (h6 == 0) break;
		if (!(h6 & 0x400) && (h1 & 2)) f(w[i + 4]);
		i += 7 + size_t(((h0 & 0x40) ? 4 : 3) - SHARED[h0 & 0xF]) * 4;
	}
}
Rgb word_rgb(uint32_t v) { return { float(v >> 24) / 255, float(v >> 16 & 255) / 255, float(v >> 8 & 255) / 255 }; }
// (the shading references: per class, the luma of the commonest untextured colour of that class in the models)
void poly_refs(const Model3 &b, const std::vector<std::pair<uint16_t, uint8_t>> &ids, int costume, PolyTint &t)
{
	std::map<uint32_t, int> seen[3];
	for (const auto &[id, g] : ids) {
		std::vector<uint32_t> w;
		if (!rom_model(b, id, w)) continue;
		each_colour_poly(w, [&](uint32_t &word) {
			const uint32_t v = __builtin_bswap32(word) & 0xFFFFFF00u;
			const Class k = class_of(g, word_rgb(v), costume, t.hc);
			if (k != K_NONE) seen[k][v]++;
		});
	}
	for (int k : { K_CLOTHES, K_SKIN, K_HAIR }) {
		int best = 0;
		for (const auto &[v, n] : seen[k]) if (n > best) best = n, t.ref[k] = std::max(0.05f, luma(word_rgb(v)));
	}
}
bool tint_polys(std::vector<uint32_t> &w, uint8_t g, int costume, const PolyTint &t)
{
	bool any = false;
	each_colour_poly(w, [&](uint32_t &word) {
		const uint32_t h4 = __builtin_bswap32(word);
		const Rgb col = word_rgb(h4);
		const Class k = class_of(g, col, costume, t.hc);
		if (k == K_NONE || !t.want[k]) return;
		const float sh = k == K_HAIR && t.hc && t.hc->ok ? hair_k(*t.hc, luma(col)) : luma(col) / t.ref[k];
		const uint16_t q = tint(uint16_t(std::lround(col.r * 31) << 10 | std::lround(col.g * 31) << 5 | std::lround(col.b * 31)), t.to[k], sh);
		const Rgb n = texel_rgb(q);
		const uint32_t v = uint32_t(std::lround(n.r * 255)) << 24 | uint32_t(std::lround(n.g * 255)) << 16 | uint32_t(std::lround(n.b * 255)) << 8 | (h4 & 0xFF);
		if (v != h4) { word = __builtin_bswap32(v); any = true; }
	});
	return any;
}

void write_parts(Model3 &board, const Sites &s, int side, int buf, const Look (&looks)[fighter_look::FIGHTERS])
{
	for (uint32_t c = 0; c < 32; c++) ram_put32(board, HB + uint32_t(side) * 128 + 4 * c, 0);
	uint32_t heap = heap_at(side, buf), heap_end = heap + BUF_HEAP;
	uint32_t mod = heap_end, mod_end = heap + BUF_SIZE;
	auto put_be = [&](uint32_t a, uint32_t v) { ram_put32(board, a, v); };
	auto put_h = [&](uint32_t a, uint16_t v) { put8(board, a, uint8_t(v >> 8)); put8(board, a + 1, uint8_t(v)); };
	struct Copy { uint16_t id; uint32_t size, at; };
	for (int f = 0; f < fighter_look::FIGHTERS; f++) {
		for (int p = 0; p < 2; p++) {
			const int B = f + 13 * p;
			const Donors d = donors_for(board, s, B, looks[f]);
			// (a look's skin or hair colour: the models' polygons drawn in a colour turned too, in the block's copies)
			PolyTint pt;
			pt.want[K_SKIN] = looks[f].skin, pt.want[K_HAIR] = looks[f].hair, pt.want[K_CLOTHES] = looks[f].clothes;
			if (pt.want[K_CLOTHES]) pt.to[K_CLOTHES] = texel_rgb(fighter_look::to555(looks[f].clothes));
			if (pt.want[K_SKIN]) pt.to[K_SKIN] = texel_rgb(fighter_look::to555(looks[f].skin));
			if (pt.want[K_HAIR]) pt.to[K_HAIR] = texel_rgb(fighter_look::to555(looks[f].hair));
			pt.hc = &head_colours(board, d.head >= 0 ? d.head : B);
			std::vector<std::pair<uint16_t, uint8_t>> pids;   // (the models drawn: id, group)
			if (pt.want[K_SKIN] || pt.want[K_HAIR] || pt.want[K_CLOTHES]) {
				{   // (the head's own models as the head's group; the pieces under its nodes (HEAD_EXTRA: Taka-Arashi's belt) the body's)
					const Head hh = head_of(board, s, d.head >= 0 ? d.head : B);
					for (uint16_t id : head_models(hh)) if (std::find(hh.extra.begin(), hh.extra.end(), id) == hh.extra.end()) pids.push_back({ id, G_HEAD });
				}
				auto add = [&](uint16_t id) { if (std::none_of(pids.begin(), pids.end(), [&](const auto &p) { return p.first == id; })) pids.push_back({ id, G_BODY }); };
				for (int c : { B, d.upper, d.lower }) if (c >= 0) for (uint32_t list : { s.list_a, s.list_b }) for (uint16_t id : rom_list(board, list, c)) add(id);
				poly_refs(board, pids, B, pt);
				bool any = false;
				for (const auto &[id, g] : pids) { std::vector<uint32_t> w; if (rom_model(board, id, w) && tint_polys(w, g, B, pt)) { any = true; break; } }
				if (!any) pt.want[K_SKIN] = pt.want[K_HAIR] = pt.want[K_CLOTHES] = false;
			}
			const bool tinted = pt.want[K_SKIN] || pt.want[K_HAIR] || pt.want[K_CLOTHES];
			if (!d.any() && !tinted) continue;
			const Composed cm = compose(board, s, B, d);
			if (!cm.why.empty()) continue;
			// the donors' models whose texture places move (the others load from the ROM as they are)
			// (and the joints the donors lend: under the body's ids, always)
			std::vector<Copy> all;
			bool fits = true;
			auto copy = [&](uint16_t as, uint16_t id, int donor, bool always, float k = 1) {
				std::vector<uint32_t> w;
				if (!rom_model(board, id, w) || std::any_of(all.begin(), all.end(), [&](const Copy &c) { return c.id == as; })) return;
				const std::vector<uint32_t> was = w;
				retarget(w, cm.plan, B, donor);
				if (k != 1) scale_model(w, k);
				if (tinted) {
					const auto it = std::find_if(pids.begin(), pids.end(), [&](const auto &p) { return p.first == id; });
					if (it != pids.end()) tint_polys(w, it->second, B, pt);
				}
				if (w == was && !always) return;
				if (mod + 4 * uint32_t(w.size()) > mod_end) { fits = false; return; }
				for (size_t k = 0; k < w.size(); k++) ram_put32(board, mod + 4 * uint32_t(k), w[k]);
				all.push_back({ as, uint32_t(w.size()), mod });
				mod += 4 * uint32_t(w.size());
			};
			if (d.head >= 0) for (uint16_t id : head_models(head_of(board, s, d.head))) copy(id, id, d.head, false);
			for (int upper : { 1, 0 }) {
				const int D = upper ? d.upper : d.lower;
				if (D < 0) continue;
				for (uint16_t id : part_models(board, s, D, upper)) copy(id, id, D, false, cm.scale[upper]);
				for (const auto &[bi, di] : joint_swaps(board, s, B, D, upper)) copy(bi, di, D, true, cm.scale[upper]);
			}
			// the body's own pieces on its head bone (its code draws them: list B's chains, list A's hood and queue pieces)
			// under another head: emptied
			std::vector<uint16_t> pieces;
			if (d.head >= 0) {
				pieces = HEAD_CHAINS[B];
				for (uint16_t id : head_pieces(board, s, B)) pieces.push_back(id);
			}
			// and the body's chest's polygons textured from its head set (Kage's hood over the mouth, a neck): under another
			// head they'd reach over it
			if ((EMPTY_CHEST_HEAD_POLYS || RETEXTURE_CHEST_HEAD_POLYS) && d.head >= 0 && d.upper < 0) {
				const uint32_t chest = cm.parts[2];
				const Places pb = places_of(board, s, B);
				uint32_t head_set = 0;
				for (int p = 1; p <= pb.head_n && p < 12; p++) head_set |= 1u << (p < 8 ? p : 8 + (p - 8));
				std::vector<uint32_t> w;
				if (chest != 0xFFFFFFFF && uint16_t(chest) != 0xFFFF && head_set && rom_model(board, uint16_t(chest), w) && chest_head_polys(w, head_set) &&
				    mod + 4 * uint32_t(w.size()) <= mod_end && std::none_of(all.begin(), all.end(), [&](const Copy &cp) { return cp.id == uint16_t(chest); })) {
					for (size_t k = 0; k < w.size(); k++) ram_put32(board, mod + 4 * uint32_t(k), w[k]);
					all.push_back({ uint16_t(chest), uint32_t(w.size()), mod });
					mod += 4 * uint32_t(w.size());
				}
			}
			for (uint16_t id : pieces) {
					if (std::find(cm.bl.begin(), cm.bl.end(), id) == cm.bl.end() && std::find(cm.a.begin(), cm.a.end(), id) == cm.a.end()) continue;
					if (std::any_of(all.begin(), all.end(), [&](const Copy &cp) { return cp.id == id; })) continue;
					std::vector<uint32_t> w;
					if (!rom_model(board, id, w) || mod + 4 * uint32_t(w.size()) > mod_end) continue;
					empty_model(w);
					for (size_t k = 0; k < w.size(); k++) ram_put32(board, mod + 4 * uint32_t(k), w[k]);
					all.push_back({ id, uint32_t(w.size()), mod });
					mod += 4 * uint32_t(w.size());
				}
			// (the body's own models with polygons the colours turn: as the ROM's but those; after the emptied pieces, which
			// stay empty)
			if (tinted) for (const auto &[id, g] : pids) copy(id, id, B, false);
			for (uint16_t id : kept_models(board, s, B, d)) copy(id, id, B, false);   // (the body's kept parts whose textures made way)
			if (getenv("VF3_PLAN_DEBUG")) {
				fprintf(stderr, "block %d:", B); for (const Copy &cp : all) fprintf(stderr, " %X", cp.id); fprintf(stderr, "\n");
				fprintf(stderr, "block %d A:", B); for (uint16_t id : cm.a) fprintf(stderr, " %X", id); fprintf(stderr, "\n");
				fprintf(stderr, "block %d B:", B); for (uint16_t id : cm.bl) fprintf(stderr, " %X", id); fprintf(stderr, "\n");
				fprintf(stderr, "block %d parts:", B); for (uint32_t k = 0; k < 19; k++) fprintf(stderr, " %X", cm.parts[k]); fprintf(stderr, "\n");
			}
			if (!fits) continue;
			// the block (8 words), the record (0x40), its part list (19 words), skeleton (51), +0x38 list (26), hands'
			// poses (62 halfwords), lists A and B, the models
			const uint32_t blk = heap, rec = blk + 32, parts = rec + 0x40, skel = parts + 19 * 4;
			const uint32_t x38 = skel + 51 * 4, poses = x38 + 26 * 4, la = poses + 62 * 2, lb = la + 2 * uint32_t(cm.a.size() + 1);
			const uint32_t ovr = (lb + 2 * uint32_t(cm.bl.size() + 1) + 3) & ~3u;
			// (after the copies' list and its end: the joints' entries replaced, each the ROM's entry, ours and ours' routine, 0 its
			// end, then ours: joint_entries)
			std::vector<JointEntry> jes;
			for (int upper : { 1, 0 }) {
				const int D = upper ? d.upper : d.lower;
				if (D < 0) continue;
				for (const JointEntry &je : joint_entries(board, s, B, D, upper)) jes.push_back(je);
			}
			const uint32_t jmap = ovr + 12 * uint32_t(all.size()) + 4, jents = jmap + 12 * uint32_t(jes.size()) + 4;
			const uint32_t end = jents + 48 * uint32_t(jes.size());
			if (end > heap_end) continue;
			put_be(blk, uint32_t(d.head >= 0 ? d.head : B));
			put_be(blk + 4, rec);
			put_be(blk + 8, la);
			put_be(blk + 12, lb);
			put_be(blk + 16, ovr);
			put_be(blk + 20, d.mask());
			put_be(blk + 24, uint32_t(d.upper >= 0 ? d.upper : B));
			put_be(blk + 28, uint32_t(d.lower >= 0 ? d.lower : B));
			// the record: the body's, its lists ours; the head's size bytes and mesh and the faces the head's
			const uint32_t brec = board.peek32(s.costume_table + 4 * uint32_t(B));
			for (uint32_t o = 0; o < 0x3C; o += 4) put_be(rec + o, board.peek32(brec + o));
			put_be(rec, parts);
			for (uint32_t k = 0; k < 19; k++) put_be(parts + 4 * k, cm.parts[k]);
			if (d.upper >= 0 || d.lower >= 0) put_be(rec + 4, skel);
			for (uint32_t k = 0; k < 51; k++) put_be(skel + 4 * k, cm.skeleton[k]);
			// (+0x08: the costume's list of the models its joints' code bends and with what; a borrowed lower body's own, else
			// its knees and hips open a gap as the body's list bends the body's way: Sarah with Akira's trousers, the owner)
			if (d.lower >= 0) put_be(rec + 8, board.peek32(board.peek32(s.costume_table + 4 * uint32_t(d.lower)) + 8));
			if (d.upper >= 0) put_be(rec + 0x28, poses);
			for (uint32_t k = 0; k < 62; k++) put_h(poses + 2 * k, cm.poses[k]);
			if (d.lower >= 0 && board.peek32(brec + 0x38)) put_be(rec + 0x38, x38);
			for (uint32_t k = 0; k < 26; k++) put_be(x38 + 4 * k, cm.x38[k]);
			if (d.head >= 0) {
				put_be(rec + 0x20, board.peek32(cm.hd.rec + 0x20));
				for (uint32_t o = 0x2C; o < 0x36; o += 2) put_h(rec + o, rom16(board, cm.hd.rec + o));
			}
			for (size_t k = 0; k < cm.a.size(); k++) put_h(la + 2 * uint32_t(k), cm.a[k]);
			put_h(la + 2 * uint32_t(cm.a.size()), 0xFFFF);
			for (size_t k = 0; k < cm.bl.size(); k++) put_h(lb + 2 * uint32_t(k), cm.bl[k]);
			put_h(lb + 2 * uint32_t(cm.bl.size()), 0xFFFF);
			for (size_t k = 0; k < all.size(); k++) {
				const Copy &cp = all[k];
				put_be(ovr + 12 * uint32_t(k), uint32_t(cp.id) << 16);
				put_be(ovr + 12 * uint32_t(k) + 4, cp.size);
				put_be(ovr + 12 * uint32_t(k) + 8, cp.at);
			}
			put_be(ovr + 12 * uint32_t(all.size()), 0xFFFF0000u);
			for (size_t k = 0; k < jes.size(); k++) {
				put_be(jmap + 12 * uint32_t(k), jes[k].rom);
				put_be(jmap + 12 * uint32_t(k) + 4, jents + 48 * uint32_t(k));
				put_be(jmap + 12 * uint32_t(k) + 8, jes[k].run);
				for (uint32_t i = 0; i < 12; i++) put_be(jents + 48 * uint32_t(k) + 4 * i, jes[k].w[i]);
			}
			put_be(jmap + 12 * uint32_t(jes.size()), 0);
			heap = end;
			put_be(HB + uint32_t(side) * 128 + 4 * uint32_t(B), blk);
		}
	}
}
} // namespace

namespace {
// head_block's choice, read from RAM as the program makes it: the side's block for the costume (its donors), or none
Donors block_donors(const Model3 &b, const Sites &s, int side, int c)
{
	Donors none;
	if (!(ram8(b, s.playing) >> side & 1)) return none;
	const uint32_t blk = ram32(b, HB + uint32_t(side) * 128 + 4 * uint32_t(c));
	if (!blk || blk < HEAP || blk + 32 > HEAP_END) return none;
	const uint32_t mask = ram32(b, blk + 20);
	const uint32_t other = ram32(b, 0x102108 + 4 * uint32_t(side ^ 1));
	if (other < 0x100000 || other >= 0x200000) return none;
	const int oc = ram8(b, other + 0x70);
	if (oc < 32 && (mask >> oc & 1)) return none;
	if (oc < 32) {
		const uint32_t ob = ram32(b, HB + uint32_t(side ^ 1) * 128 + 4 * uint32_t(oc));
		if (ob && ob >= HEAP && ob + 32 <= HEAP_END && (ram32(b, ob + 20) & mask)) return none;
	}
	Donors d;
	const int h = int(ram32(b, blk)), u = int(ram32(b, blk + 24)), l = int(ram32(b, blk + 28));
	auto get = [&](int v) { return v >= 0 && v < fighter_look::COSTUMES && v != c ? v : -1; };
	d.head = get(h), d.upper = get(u), d.lower = get(l);
	return d;
}


} // namespace

namespace {
// A costume's tiles as the game uploaded them (its head set's, then its body set's, each with its levels), recoloured and
// given the borrowed parts again, in the order the game uploads them: what the round's start does with the look's colours
// (the preview's state is saved with none). Done on the texels the game stored, not uploaded again from the ROM: the head
// set's raw tiles there hold only their first level (the game's upload has all of them, 87,380 texels), so an upload
// from them left every smaller level of the row black (the preview's Akira with black fists, seen from afar)
bool reload_side(Model3 &b, const Sites &s, int c, unsigned row)
{
	if (c < 0 || c >= fighter_look::COSTUMES || row > 1) return false;
	const Places p = places_of(b, s, c);
	if (p.body_n < 1) return false;
	// the game's own uploads of them, when kept (the preview's board keeps them: keep_upload): each uploaded again, so
	// every level is as the round's start makes it, coloured as it comes in (the texels in RAM now have the borrowed
	// head's in them already, which would count in the colours' shades)
	std::vector<const std::vector<uint16_t> *> kept;
	for (int place = 1; place <= p.head_n; place++) kept.push_back(nullptr);
	for (int k = 0; k < p.body_n; k++) kept.push_back(nullptr);
	bool all = true;
	for (size_t i = 0; i < kept.size(); i++) {
		const int place = int(i) < p.head_n ? int(i) + 1 : p.body_first + int(i) - p.head_n;
		const uint32_t h = rd32(b, s.tex_place[row] + 4 * uint32_t(place));
		const auto it = b.custom_uploads.find(uint64_t(c) << 32 | (h & 0xFFFFFF));
		if (it == b.custom_uploads.end()) { all = false; break; }
		kept[i] = &it->second;
	}
	if (all) {
		for (size_t i = 0; i < kept.size(); i++) {
			const int place = int(i) < p.head_n ? int(i) + 1 : p.body_first + int(i) - p.head_n;
			const std::vector<uint16_t> data = *kept[i];   // (a copy: the upload keeps it again)
			b.texture_upload(rd32(b, s.tex_place[row] + 4 * uint32_t(place)), data.data(), data.size());
		}
		return true;
	}
	static const unsigned MX[] = { 0, 1024, 1536, 1792, 1920, 1984, 2016, 2032, 2040, 2044, 2046, 2047 };   // (model3.cpp's levels)
	static const unsigned MY[] = { 0, 512, 768, 896, 960, 992, 1008, 1016, 1020, 1022, 1023 };
	auto again = [&](int place) {
		const uint32_t h = rd32(b, s.tex_place[row] + 4 * uint32_t(place));
		const unsigned x = 32 * (h & 0x3F), y = 32 * ((h >> 7) & 0x1F), page = (h >> 20) & 1;
		TexLevel levels[16];
		int n = 0;
		levels[n++] = { x, y + page * 1024, 256, 256, 0 };
		unsigned w = 256, hh = 256;
		for (int i = 1; w >= 4 && hh >= 4 && i < int(std::size(MY)); i++) {
			w /= 2, hh /= 2;
			levels[n++] = { MX[i] + (x >> i), MY[i] + (y >> i) + page * 1024, w, hh, i };
		}
		recolour_upload(b, page, x, y, levels, n);
		head_upload(b, page, x, y);
	};
	for (int place = 1; place <= p.head_n; place++) again(place);
	for (int k = 0; k < p.body_n; k++) again(p.body_first + k);
	return true;
}
} // namespace

void keep_upload(Model3 &b, uint32_t header, const uint16_t *data, size_t avail)
{
	const Sites *s = sites_for(b.profile);
	if (!s || b.ram.size() < RAM_END || ((header >> 20) & 1) != 1) return;
	const unsigned y0 = 32 * ((header >> 7) & 0x1F), row = (y0 >> 8) & 1;
	const bool versus = ram8(b, s->playing) == 3;
	const uint32_t bits = ram32(b, 0x102088);
	for (int sd = 0; sd < 2; sd++) {
		const uint32_t obj = ram32(b, 0x102108 + 4 * uint32_t(sd));
		if (obj < 0x100000 || obj >= 0x200000) continue;
		const int c = ram8(b, obj + 0x70);
		if (c >= fighter_look::COSTUMES) continue;
		const bool bit = bits >> (31 - c % 13) & 1;
		if ((((s->tb || versus) && bit) ? unsigned(c < 13) : unsigned(c >= 13)) != row) continue;
		const Places p = places_of(b, *s, c);
		for (int place = 1; place < p.body_first + p.body_n && place < 12; place++) {
			if (place > p.head_n && place < p.body_first) continue;
			if ((rd32(b, s->tex_place[row] + 4 * uint32_t(place)) & 0xFFFFFF) != (header & 0xFFFFFF)) continue;
			b.custom_uploads[uint64_t(c) << 32 | (header & 0xFFFFFF)].assign(data, data + avail);
			return;
		}
	}
}

void head_upload(Model3 &b, unsigned page, unsigned x0, unsigned y0)
{
	const Sites *s = sites_for(b.profile);
	if (!s || page != 1 || (x0 & 255) || (y0 & 255) || y0 >= 1024 || b.ram.size() < RAM_END) return;
	const unsigned row = (y0 >> 8) & 1;
	const bool versus = ram8(b, s->playing) == 3;
	const uint32_t bits = ram32(b, 0x102088);
	auto pbyte = [&](uint32_t a) { return rom8(b, a); };   // (the program's tables, from the ROM)
	auto header_of = [&](unsigned r, int place) { return rd32(b, s->tex_place[r] + 4 * uint32_t(place)); };   // (as uploaded)
	auto hx = [](uint32_t h) { return 32 * (h & 0x3F); };
	auto hy = [](uint32_t h) { return 32 * ((h >> 7) & 0x1F); };
	for (int sd = 0; sd < 2; sd++) {
		const uint32_t obj = ram32(b, 0x102108 + 4 * uint32_t(sd));
		if (obj < 0x100000 || obj >= 0x200000) continue;
		const int c = ram8(b, obj + 0x70);
		if (c >= fighter_look::COSTUMES) continue;
		const bool bit = bits >> (31 - c % 13) & 1;
		const unsigned r = ((s->tb || versus) && bit) ? (c < 13) : (c >= 13);
		if (r != row) continue;
		const Donors d = block_donors(b, *s, sd, c);
		if (!d.any()) return;
		// when the costume's last tile is in (each time its textures are loaded), the donors' islands put in
		const Places pb = places_of(b, *s, c);
		const uint32_t last = header_of(row, pb.body_first + pb.body_n - 1);
		if (hx(last) != x0 || hy(last) != y0) return;
		const Plan pl = plan_for(b, *s, c, d);
		if (!pl.ok) return;
		// each source place of a donor's, unpacked to texels: uploaded to place 0 (its texels kept and put back)
		const uint32_t scratch = header_of(row, 0);
		const unsigned sx = hx(scratch), sy = hy(scratch) + 1024;
		std::vector<uint16_t> keep(256 * 256);
		for (unsigned y = 0; y < 256; y++) memcpy(&keep[y * 256], &b.tex_ram[size_t(sy + y) * 2048 + sx], 512);
		std::map<int, std::vector<uint16_t>> src;   // (by donor x 16 + place)
		auto source = [&](int donor, int place) -> const std::vector<uint16_t> & {
			std::vector<uint16_t> &t = src[donor * 16 + place];
			if (!t.empty() || place < 1) return t;
			const Places pd = places_of(b, *s, donor);
			std::vector<uint32_t> fifo;
			if (place <= pd.head_n) {   // (the head set: raw tiles)
				const unsigned v = pbyte(s->head_bank + uint32_t(donor)) & 7, bank = ((v << 1) | (v >> 2)) & 7;
				const size_t at = size_t(bank) * 0x800000 + size_t(pbyte(s->head_tiles + 2 * uint32_t(donor)) + place - 1) * 0x20018 + 0x14 + 4;
				if (at + 0x20000 > b.banked.size()) return t;
				fifo.resize(0x8000);
				for (size_t i = 0; i < fifo.size(); i++) fifo[i] = __builtin_bswap32(*reinterpret_cast<const uint32_t *>(&b.banked[at + 4 * i]));
			} else if (place >= pd.body_first && place < pd.body_first + pd.body_n) {
				if (!rom_tile(b, *s, donor, place - pd.body_first, fifo)) return t;
			} else return t;
			const uint32_t h = (scratch & ~(0xFFu << 24)) | (1u << 24);
			b.custom_uploading = true;
			b.texture_upload(h, reinterpret_cast<const uint16_t *>(fifo.data()), fifo.size() * 2);
			b.custom_uploading = false;
			t.resize(256 * 256);
			for (unsigned y = 0; y < 256; y++) memcpy(&t[y * 256], &b.tex_ram[size_t(sy + y) * 2048 + sx], 512);
			return t;
		};
		for (const Island &is : pl.islands) {
			if (is.donor == c && is.nx == is.x && is.ny == is.y) continue;   // (the body's own, at home: as the game loaded it)
			for (unsigned y = is.y; y < is.y + is.h; y += 32)
				for (unsigned x = is.x; x < is.x + is.w; x += 32) if (is.has(x, y)) source(is.donor, place_at(x, y));
		}
		for (unsigned y = 0; y < 256; y++) memcpy(&b.tex_ram[size_t(sy + y) * 2048 + sx], &keep[y * 256], 512);
		// the look's colours on the borrowed parts too, as on the fighter's own (recolour_upload's rule): each texel by its
		// group in the donor's own places (its skin, its hair; its clothes by its own main colour; the rest, eyes, lips,
		// paint, as they are), shaded against the side's reference shades
		const uint32_t e = ENTRIES + uint32_t(sd * 16 + c % 13) * ENTRY, st = REFS + 16 * uint32_t(sd);
		bool want[3] = {};
		Rgb to[3] = {};
		float refs[3] = { 1, 1, 1 };
		const bool colours = (ram8(b, s->playing) >> sd & 1) && (ram8(b, e + E_FLAGS) & 3) == 3 && ram8(b, st + 12) && ram8(b, st) == c + 1;
		for (int k = 0; k < 3 && colours; k++) {
			const uint32_t a = e + E_CLOTHES + 2 * uint32_t(k);
			const uint16_t v = uint16_t(ram8(b, a) << 8 | ram8(b, a + 1));
			want[k] = v & 0x8000;
			to[k] = texel_rgb(v);
			refs[k] = std::max(0.05f, float(ram8(b, st + 2 + 2 * uint32_t(k)) << 8 | ram8(b, st + 3 + 2 * uint32_t(k))) / 65535);
		}
		std::map<int, std::vector<uint8_t>> groups;   // (a donor's groups over the logical places, 2048 x 512)
		std::map<int, int> doms;                      // (and its clothes' main colour)
		auto group_at = [&](int donor, unsigned lx, unsigned ly) -> uint8_t {
			std::vector<uint8_t> &g = groups[donor];
			if (g.empty()) {
				g.assign(2048 * 512, G_NONE);
				for (const Rect &r : costume_rects(b, *s, donor)) {
					const unsigned y0 = logical_y(r.y);
					for (unsigned y = y0; y < y0 + r.h && y < 512; y++)
						for (unsigned x = r.x; x < unsigned(r.x + r.w) && x < 2048; x++) g[size_t(y) * 2048 + x] = r.group;
				}
			}
			return g[size_t(ly) * 2048 + lx];
		};
		auto texel_at = [&](int donor, unsigned lx, unsigned ly) -> uint16_t {
			const int sp = place_at(lx, ly);
			if (sp < 0) return 0;
			const std::vector<uint16_t> &t = src[donor * 16 + sp];
			return t.empty() ? 0 : t[(ly & 255) * 256 + (lx & 255)];
		};
		auto dom_of = [&](int donor) {
			auto it = doms.find(donor);
			if (it != doms.end()) return it->second;
			int bins[12] = {}, grey = 0, total = 0;
			float hsum[12] = {};
			for (const Island &is : pl.islands) {
				if (is.donor != donor) continue;
				for (unsigned y = 0; y < is.h; y++)
					for (unsigned x = 0; x < is.w; x++) {
						if (!is.cells[y / 32 * (is.w / 32) + x / 32] || (group_at(donor, is.x + x, is.y + y) != G_BODY && group_at(donor, is.x + x, is.y + y) != G_CLOTH)) continue;
						const Rgb col = texel_rgb(texel_at(donor, is.x + x, is.y + y));
						if (skin_like(col, donor)) continue;
						const Hsv k = hsv(col);
						if (k.v < 0.12f) continue;
						total++;
						if (k.s < 0.2f) { grey++; continue; }
						const int bin = int(k.h / 30) % 12;
						bins[bin]++, hsum[bin] += k.h;
					}
			}
			int best = 0;
			for (int i = 1; i < 12; i++) if (bins[i] > bins[best]) best = i;
			return doms[donor] = !total || grey >= bins[best] ? ACHROMATIC : int(std::lround(hsum[best] / float(bins[best])));
		};
		// (and its own reference shades, as the body's are its own: a borrowed head's average skin turns to the look's skin
		// colour as the body's average skin does, whatever their own tones)
		std::map<int, std::array<float, 3>> drefs;
		auto refs_of = [&](int donor) -> const std::array<float, 3> & {
			auto it = drefs.find(donor);
			if (it != drefs.end()) return it->second;
			Shades sh;
			const int dom = dom_of(donor);
			for (const Island &is : pl.islands) {
				if (is.donor != donor) continue;
				for (unsigned y = 0; y < is.h; y++)
					for (unsigned x = 0; x < is.w; x++) {
						if (!is.cells[y / 32 * (is.w / 32) + x / 32]) continue;
						const uint8_t g = group_at(donor, is.x + x, is.y + y);
						if (g == G_NONE) continue;
						const Rgb col = texel_rgb(texel_at(donor, is.x + x, is.y + y));
						Class k = class_of(g, col, donor, &head_colours(b, donor), int(is.x + x), int(is.y + y));
						if (k == K_CLOTHES && !main_colour(col, dom)) k = K_NONE;
						if (k == K_NONE) continue;
						sh.add(k, luma(col));
					}
			}
			std::array<float, 3> r;
			for (int k = 0; k < 3; k++) r[size_t(k)] = sh.count[k] >= 64 ? std::max(0.05f, sh.ref(k)) : refs[k];
			return drefs[donor] = r;
		};
		// the islands into their places (the side's row), then each tile touched its levels below made again
		bool touched[12] = {};
		auto shaded = [&](const Island &is, unsigned lx, unsigned ly) -> uint16_t {   // (a source texel, in the look's colours)
			const int sp = place_at(lx, ly);
			const std::vector<uint16_t> &t = src[is.donor * 16 + sp];
			uint16_t texel = t.empty() ? 0 : t[(ly & 255) * 256 + (lx & 255)];
			if (want[0] || want[1] || want[2]) {
				const uint8_t g = group_at(is.donor, lx, ly);
				if (g != G_NONE) {
					const Rgb col = texel_rgb(texel);
					const HeadColours &dh = head_colours(b, is.donor);
					Class k = class_of(g, col, is.donor, &dh, int(lx), int(ly));
					if (k == K_CLOTHES && !main_colour(col, dom_of(is.donor))) k = K_NONE;
					if (k != K_NONE && want[k]) texel = tint(texel, to[k], k == K_HAIR && dh.ok ? hair_k(dh, luma(col)) : luma(col) / refs_of(is.donor)[size_t(k)]);
				}
			}
			return texel;
		};
		auto put = [&](unsigned nx, unsigned ny, uint16_t texel) {
			const int dp = place_at(nx, ny);
			if (dp < 0) return;
			const unsigned ry = 1024 + (ny & 255) + (ny >> 8) * 512 + row * 256;
			b.tex_ram[size_t(ry) * 2048 + nx] = texel;
			touched[dp] = true;
		};
		for (const Island &is : pl.islands) {
			if (is.donor == c && !is.moved()) continue;   // (the body's own, at home: as the game loaded it)
			if (!is.halved()) {
				for (unsigned y = 0; y < is.h; y++)
					for (unsigned x = 0; x < is.w; x++) {
						if (!is.cells[y / 32 * (is.w / 32) + x / 32]) continue;
						if (place_at(is.x + x, is.y + y) < 0) continue;
						put(is.nx + x, is.ny + y, shaded(is, is.x + x, is.y + y));
					}
				continue;
			}
			// (at half size: each texel the mean of the sx x sy it stands for (transparent when half or more are))
			for (unsigned y = 0; y < is.fh; y++)
				for (unsigned x = 0; x < is.fw; x++) {
					if (!is.fcells[y / 32 * (is.fw / 32) + x / 32]) continue;
					unsigned sr = 0, sg = 0, sb = 0, sa = 0, n = 0;
					for (unsigned dy = 0; dy < is.sy; dy++)
						for (unsigned dx = 0; dx < is.sx; dx++) {
							const unsigned ox = x * is.sx + dx, oy = y * is.sy + dy;
							if (ox >= is.w || oy >= is.h || place_at(is.x + ox, is.y + oy) < 0) continue;
							const uint16_t t = shaded(is, is.x + ox, is.y + oy);
							sr += t >> 10 & 31, sg += t >> 5 & 31, sb += t & 31, sa += t >> 15, n++;
						}
					if (!n) continue;
					put(is.nx + x, is.ny + y, uint16_t((2 * sa >= n ? 0x8000u : 0) | ((sr + n / 2) / n) << 10 | ((sg + n / 2) / n) << 5 | (sb + n / 2) / n));
				}
		}
		for (int place = 0; place < 12; place++) {
			if (!touched[place]) continue;
			const uint32_t h = header_of(row, place);
			const unsigned x = hx(h), y = hy(h);
			b.tex_changed(x, 1024 + y, 256, 256);
			unsigned px = x, py = y, w = 256;
			for (int i = 1; i < 11 && w > 1; i++) {
				const unsigned mx = unsigned(MIP_X[i]) + (x >> i), my = unsigned(MIP_Y[i]) + (y >> i), nw = w / 2;
				for (unsigned yy = 0; yy < nw; yy++)
					for (unsigned xx = 0; xx < nw; xx++) {
						unsigned sr = 0, sg = 0, sb = 0, sa = 0;
						for (unsigned dy = 0; dy < 2; dy++)
							for (unsigned dx = 0; dx < 2; dx++) {
								const uint16_t t = b.tex_ram[size_t(1024 + py + 2 * yy + dy) * 2048 + px + 2 * xx + dx];
								sr += t >> 10 & 31, sg += t >> 5 & 31, sb += t & 31, sa += t >> 15;
							}
						b.tex_ram[size_t(1024 + my + yy) * 2048 + mx + xx] = uint16_t((sa >= 2 ? 0x8000 : 0) | (sr / 4) << 10 | (sg / 4) << 5 | (sb / 4));
					}
				b.tex_changed(mx, 1024 + my, nw, nw);
				px = mx, py = my, w = nw;
			}
		}
		return;
	}
}

// A loaded state's tables (a rollback's, a save's, a watcher's snapshot from another machine): every field the program's
// stubs or this file use as an index, a count or an address within what write_looks and the stubs make; else refused
bool state_sane(const Model3 &b)
{
	const Sites *s = sites_for(b.profile);
	if (!s || b.ram.size() < RAM_END) return true;
	auto r8 = [&](uint32_t a) { return b.ram[a ^ 3]; };
	auto r16 = [&](uint32_t a) { return uint16_t(r8(a) << 8 | r8(a + 1)); };
	auto r32 = [&](uint32_t a) { return *reinterpret_cast<const uint32_t *>(&b.ram[a]); };
	if (!r32(SPHERES)) {   // (a state from before the patches: no tables yet, the board's put back after; no blocks then)
		for (uint32_t k = 0; k < 64; k++) if (r32(HB + 4 * k) || r32(HB_STAGE + 4 * k)) return false;
		return true;
	}
	for (uint32_t c = 0; c < 26; c++) {
		if (r8(BODY + c) >= 13 || r8(VOICE + c) >= 13 || r8(HEADC + c) >= 26) return false;
		const uint32_t sp = r32(SPHERES + 4 * c);
		bool known = false;
		for (uint32_t k = 0; k < 13 && !known; k++) {
			const uint32_t a = s->sphere_table + 4 * k;
			known = sp == (s->sphere_table_crom ? b.peek32(a) : *reinterpret_cast<const uint32_t *>(&b.crom[b.profile->program_at + a]));
		}
		if (!known) return false;
	}
	for (uint32_t c = 0; c < 27; c++)
		if (r32(DEF_A + 4 * c) != b.peek32(s->list_a + 4 * c) || r32(DEF_B + 4 * c) != b.peek32(s->list_b + 4 * c)) return false;
	if (r8(PICKED) > 13 || r8(PICKED + 1) > 13) return false;
	for (uint32_t e0 = 0; e0 < 4 * 16 * ENTRY; e0 += ENTRY) {
		const uint32_t e = (e0 < 2 * 16 * ENTRY ? ENTRIES : ENTRIES_STAGE - 2 * 16 * ENTRY) + e0;
		if (r8(e + E_FLAGS) > 3) return false;
		auto ok = [&](uint32_t k, unsigned n) { const uint8_t v = r8(e + k); return v == 0xFF || v < n; };
		if (!ok(E_MOVES, 13) || !ok(E_OUTFIT, 2) || !ok(E_VOICE, 13) || !ok(E_HEAD, 26) || !ok(E_UPPER, 26) || !ok(E_LOWER, 26)) return false;
	}
	// the head blocks: in the heap, their lists ended within it, their models' copies within the models' room
	auto in_heap = [&](uint32_t a, uint32_t n) { return a >= HEAP && a + n <= HEAP_END && !(a & 1); };
	for (uint32_t k = 0; k < 128; k++) {   // (the blocks taken and the ones staged)
		const uint32_t blk = r32((k < 64 ? HB : HB_STAGE) + 4 * (k & 63));
		if (!blk) continue;
		if ((blk & 3) || !in_heap(blk, 32) || r32(blk) >= 26 || r32(blk + 20) >= 1u << 26 || r32(blk + 24) >= 26 || r32(blk + 28) >= 26) return false;
		const uint32_t rec = r32(blk + 4), la = r32(blk + 8), lb = r32(blk + 12), ovr = r32(blk + 16);
		if ((rec & 3) || !in_heap(rec, 0x3C) || !in_heap(r32(rec), 19 * 4)) return false;
		// (the record's skeleton, joints, hands' poses and +0x38 list: the ROM's, or ours in the heap)
		const uint32_t sizes[4][2] = { { 4, 51 * 4 }, { 0x24, 24 * 4 }, { 0x28, 62 * 2 }, { 0x38, 26 * 4 } };   // (+0x24: the ROM's)
		for (const auto &f : sizes) {
			const uint32_t v = r32(rec + f[0]);
			if (v && v < 0xFF800000u && !in_heap(v, f[1])) return false;
		}
		for (uint32_t list : { la, lb }) {
			uint32_t n = 0;
			while (in_heap(list + 2 * n, 2) && r16(list + 2 * n) != 0xFFFF && n < 600) n++;
			if (!in_heap(list + 2 * n, 2) || n >= 600) return false;
		}
		if ((ovr & 3) || !in_heap(ovr, 12)) return false;
		uint32_t n = 0;
		for (; n < 256 && in_heap(ovr + 12 * n, 12) && r16(ovr + 12 * n) != 0xFFFF; n++) {
			const uint32_t size = r32(ovr + 12 * n + 4), at = r32(ovr + 12 * n + 8);
			if (!size || size > 0x40000 || (at & 3) || at < MODELS || at + 4 * size > MODELS_END) return false;
		}
		if (n >= 256 || !in_heap(ovr + 12 * n, 12)) return false;
		// (and the joints' entries after it, 12 bytes each: the ROM's, ours in the heap, and the routine the stub sets for
		// it, one the program's own joint tasks set; ended within 64)
		const uint32_t jm = ovr + 12 * n + 4;
		uint32_t j = 0;
		for (; j < 64 && in_heap(jm + 12 * j, 4) && r32(jm + 12 * j); j++) {
			const uint32_t rom = r32(jm + 12 * j), ours = r32(jm + 12 * j + 4), run = r32(jm + 12 * j + 8);
			if (rom < ENTRIES_FROM || (rom & 3) || !in_heap(jm + 12 * j, 12) || (ours & 3) || !in_heap(ours, 48) || !is_joint_routine(b, run)) return false;
		}
		if (j >= 64 || !in_heap(jm + 12 * j, 4)) return false;
	}
	return true;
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
		put8(board, HEADC + c, uint8_t(c));        // (the head's costume: its own)
	}
	// the load lists' tables as the ROM has them (27: Taka-Arashi's second record's too)
	for (uint32_t c = 0; c < 27; c++) {
		put32(board, DEF_A + 4 * c, board.peek32(s->list_a + 4 * c));
		put32(board, DEF_B + 4 * c, board.peek32(s->list_b + 4 * c));
	}
}

bool head_classes_dump(const Model3 &b, int costume, const char *path) { return head_classes_dump_(b, costume, path); }

// Models the game draws straight from the ROM (VROM) whose polygons in a flat colour are hair: Akira's first outfit's
// spiky hair (his head's 0x1058 node: near-black 0x191919 polygons, never copied to the polygon RAM, so the hair colour
// can't be put on them as on the others'); the picture's builder asks (SceneBuilder::draw_model), each picture, from the
// look in RAM, so a match, the preview and a loaded state all show it alike. By the model's place and its first word.
// (Team Battle's Akira has textured hair there, which the textures' colours reach: none of its own)
struct RomHair { int costume; uint32_t addr, w0, w6; };   // (and its first polygon's first and seventh words, to be sure)
const RomHair ROM_HAIR[] = { { 0, 0xD221D2, 0x00000400, 0x04808400 }, { 0, 0xD236A6, 0x00053440, 0x00808000 } };
uint32_t rom_model_tint(const Model3 &b, uint32_t addr)
{
	const Sites *s = sites_for(b.profile);
	if (!s || b.ram.size() < RAM_END) return 0;
	for (const RomHair &r : ROM_HAIR) {
		if (r.addr != addr) continue;
		const size_t at = size_t(addr) * 4;
		if (at + 28 > b.vrom.size()) continue;
		const uint32_t *w = reinterpret_cast<const uint32_t *>(&b.vrom[at]);
		if (w[0] != r.w0 || w[6] != r.w6) continue;
		for (int sd = 0; sd < 2; sd++) {
			if (!(ram8(b, s->playing) >> sd & 1)) continue;
			const uint32_t obj = ram32(b, 0x102108 + 4 * uint32_t(sd));
			if (obj < 0x100000 || obj >= 0x200000 || ram8(b, obj + 0x70) != r.costume) continue;
			const uint32_t e = ENTRIES + uint32_t(sd * 16 + r.costume % 13) * ENTRY;
			if ((ram8(b, e + E_FLAGS) & 3) != 3) continue;
			const uint16_t v = uint16_t(ram8(b, e + E_HAIR) << 8 | ram8(b, e + E_HAIR + 1));
			if (v & 0x8000) return 0x80000000u | uint32_t(r.costume) << 16 | (v & 0x7FFF);
		}
	}
	return 0;
}
void rom_tint_colour(const Model3 &b, uint32_t key, uint8_t colour[3])
{
	const HeadColours &h = head_colours(b, int(key >> 16 & 0xFF));
	const Rgb c{ colour[0] / 255.0f, colour[1] / 255.0f, colour[2] / 255.0f };
	const Rgb to = texel_rgb(uint16_t(key & 0x7FFF));
	const uint16_t q = tint(uint16_t(std::lround(c.r * 31) << 10 | std::lround(c.g * 31) << 5 | std::lround(c.b * 31)), to, h.ok ? hair_k(h, luma(c)) : 1.0f);
	const Rgb n = texel_rgb(q);
	colour[0] = uint8_t(std::lround(n.r * 255)), colour[1] = uint8_t(std::lround(n.g * 255)), colour[2] = uint8_t(std::lround(n.b * 255));
}

} // namespace custom
} // namespace m3
