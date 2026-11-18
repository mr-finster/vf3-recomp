// Game > Customize's look (docs/CUSTOMIZE-FAMILY.md in the private repo, VF4 Recomp's Customize in one family): a
// fighter with its outfit, moves, head, body and colours taken from the cast. Its base fighter (whose look it is: worn
// when that fighter's picked) is kept beside it (looks.h's slots, the share code's tag); every field OWN is the base
// fighter's own, so a look all OWN is the fighter as made, and changes nothing. Put in the game by
// src/machine/customize.cpp (Model3::set_customize's patches, the looks' table in RAM: game state).
#pragma once
#include <cstdint>
#include <cstring>

namespace fighter_look {

// ---- the game's cast ----
struct cast_member {
	const char *name;    // as the game spells it ("AKIRA")
	const char *tag;     // share codes' two letters (VF4's where the fighter is the same)
	int8_t number;       // the game's fighter number (player object +0x71), its first costume (+0x70)
	bool moves;          // its moves offered (the playable cast; never Dural's: the boss)
};
struct game_cast {
	const char *game;
	uint16_t code_seed;          // share codes' check seed (VF1 0x1F1, VF2 0x2F2, VF3 0x3F3; VF4 0x2F3)
	int8_t per_costume;          // a costume's number: the fighter's number + per_costume x its outfit
	const cast_member *cast;
	int8_t n;
	int index_of(int number) const
	{
		if (number < 0 || number >= 2 * per_costume) return -1;
		for (int i = 0; i < n; i++) if (cast[i].number == number % per_costume) return i;
		return -1;
	}
};

// VF3 (both programs: Revision D and Team Battle have the same numbers): 0-12, the second outfits 13-25 (the select's
// Start held, player 2's own by default). Dural (9) is the boss: playable with Play as Dural; her moves aren't offered
inline constexpr cast_member VF3_CAST[] = {
	{ "AKIRA", "AK", 0, true }, { "JACKY", "JA", 1, true }, { "SARAH", "SR", 2, true }, { "KAGE", "KA", 3, true },
	{ "LAU", "LA", 4, true }, { "JEFFRY", "JE", 5, true }, { "PAI", "PA", 6, true }, { "WOLF", "WO", 7, true },
	{ "SHUN", "SH", 8, true }, { "DURAL", "DU", 9, false }, { "LION", "LI", 10, true }, { "AOI", "AO", 11, true },
	{ "TAKA-ARASHI", "TA", 12, true } };
inline constexpr game_cast VF3 = { "vf3", 0x3F3, 13, VF3_CAST, int8_t(sizeof VF3_CAST / sizeof VF3_CAST[0]) };
constexpr int FIGHTERS = 13;   // (fighter numbers 0-12)

// ---- the look ----
constexpr int8_t OWN = -1;

constexpr int COSTUMES = 26;   // (a costume: a fighter number + 13 x its outfit)

struct Look {
	int8_t outfit = OWN;   // 0 the first outfit (Type A), 1 the second (Type B); OWN as the select gives it
	int8_t moves = OWN;    // a fighter number (0-12, not Dural): whose whole moveset; OWN the base's
	int8_t voice = OWN;    // a fighter number: whose voice; OWN the body's
	// Parts from another costume (0-25), OWN the base's own: the head (its mesh, face, eyes and hair), the upper body
	// (chest, arms, hands), the lower body (hips, legs, feet)
	int8_t head = OWN, upper = OWN, lower = OWN;
	// Colours (drawn into the fighter's textures as the game uploads them: game state, so both sides of a match and a
	// save state agree): 0 as made, else 0x01RRGGBB on the 15-bit grid (rgb15). The clothes (every textured part's
	// colours but the skin's and the hair's, turned to the colour at their own shading), the skin, the hair
	uint32_t clothes = 0, skin = 0, hair = 0;

	bool operator==(const Look &o) const
	{
		return outfit == o.outfit && moves == o.moves && voice == o.voice && head == o.head && upper == o.upper && lower == o.lower &&
		       clothes == o.clothes && skin == o.skin && hair == o.hair;
	}
	bool operator!=(const Look &o) const { return !(*this == o); }
	bool made() const { return *this == Look{}; }   // the fighter as made: nothing changed
};

// A colour as a look keeps it: 0 none, else 0x01RRGGBB on the 15-bit grid (5 bits a channel, each spread to 8: what a
// share code carries, so a look and its code are the same look)
inline uint32_t rgb15(uint32_t rgb)
{
	auto c = [](uint32_t v) { const uint32_t q = (v * 31 + 127) / 255; return (q << 3) | (q >> 2); };
	return 0x01000000u | c(rgb >> 16 & 255) << 16 | c(rgb >> 8 & 255) << 8 | c(rgb & 255);
}
inline uint16_t to555(uint32_t c) { return uint16_t((c >> 19 & 31) << 10 | (c >> 11 & 31) << 5 | (c >> 3 & 31)); }
inline uint32_t from555(uint16_t v)
{
	auto e = [](uint32_t q) { return (q << 3) | (q >> 2); };
	return 0x01000000u | e(v >> 10 & 31) << 16 | e(v >> 5 & 31) << 8 | e(v & 31);
}

} // namespace fighter_look
