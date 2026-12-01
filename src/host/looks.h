// Game > Customize's saved looks (VF4 Recomp's looks.h, in one family: docs/CUSTOMIZE-FAMILY.md in the private repo):
// profiles (one each for the players at this machine, more to choose from), each with 6 named looks per fighter, one
// of them worn; and share codes, a look as a short code to type or paste. Kept in looks.ini in the data folder. A look
// is fighter_look::Look (src/machine/fighter_look.h): the outfit, moves, voice, parts and colours taken from the cast.
#pragma once
#include "../machine/fighter_look.h"

#include <array>
#include <cstdint>
#include <string>

namespace looks {

using fighter_look::Look;
inline constexpr const fighter_look::game_cast &GAME = fighter_look::VF3;
constexpr int FIGHTERS = GAME.n;   // (by fighter number: Akira 0 ... Taka-Arashi 12, Dural 9 among them)
constexpr int SLOTS = 6;           // looks per fighter in a profile
constexpr int PROFILES = 4;
constexpr size_t MAX_NAME = 12;    // (a look's or a profile's name: online_menu's name letters)

struct Slot
{
	std::string name;   // (empty: unnamed, shown by its number)
	Look look;
	bool operator==(const Slot &o) const { return name == o.name && look == o.look; }
};

struct Profile
{
	std::string name;
	std::array<std::array<Slot, SLOTS>, FIGHTERS> slots{};
	std::array<uint8_t, FIGHTERS> active{};   // (the look each fighter wears: an index into slots)
	// Online: one look a side (VF1's way: the handshake's extra holds one), the one this fighter wears (Customize's
	// Options: Online look); -1 the first fighter, by number, wearing one
	int online = -1;
	uint8_t random_lock = 0;   // (what Random changes: 0 everything, 1 the looks only, 2 the moves only)
	Look &worn(int fighter) { return slots[size_t(fighter)][active[size_t(fighter)]].look; }
	const Look &worn(int fighter) const { return slots[size_t(fighter)][active[size_t(fighter)]].look; }
	int online_fighter() const;   // (the fighter whose look goes online, -1 none: every one as made)
};

struct Book
{
	std::array<Profile, PROFILES> profiles;
	std::array<int, 2> player{0, 1};   // (each player's profile)
	Book();
	// looks.ini; false if there was none (the book as it was: the defaults)
	bool load(const std::string &path);
	bool save(const std::string &path) const;   // (to path.new, flushed, then swapped in over it; false: the old one kept)
	// What player 0 or 1 wears, by fighter (custom::write_looks'); and whether anything's set at all (none: the game's
	// code left as it was)
	// (each look on the outfit it was made on, "as picked" too: made_outfit's, the outfit Customize's preview showed it
	// on, so the match plays what the preview showed whatever the side, Start or the mirror; online, the outfit in the
	// look's online form)
	std::array<Look, FIGHTERS> worn_by(int player) const;
	// The outfit a profile's looks are made on (and shown on): Player 2's (and not Player 1's too) the second, the select's
	// own for player 2; any other profile's the first, player 1's
	int made_outfit(int profile) const { return profile != player[0] && profile == player[1] ? 1 : 0; }
	// A look as it's played: "as picked" the outfit it was made on (a look as made stays as made: no look)
	static Look on_outfit(const Look &l, int outfit) { Look o = l; if (!o.made() && o.outfit == fighter_look::OWN) o.outfit = int8_t(outfit); return o; }
	bool any() const;
};

// The colours' chips (VF4's 16 a row), each on the code's grid (fighter_look::rgb15): the skin's, the clothes', the hair's
const std::array<uint32_t, 16> &skin_chips();
const std::array<uint32_t, 16> &clothes_chips();
const std::array<uint32_t, 16> &hair_chips();

// A look as a share code keeps it, so its code is the same look again: colours on the 15-bit grid, the moves the
// base's own when they're the base's, Dural's moves (never offered) own
Look normalise(int fighter, const Look &l);

// A look as a share code, e.g. "AK-CR92-8324": the base fighter's two letters (fighter_look::VF3's tags), then
// Crockford's base 32 in groups of 4: version 1 (2 bits), the look's fields (as long as they need: the outfit, the head,
// the upper and lower body, the moves, the voice, then the colours: clothes, skin, hair, as chips or their own),
// zeros to the group's end, and a 10-bit check of the fighter and all before it, seeded per game (VF3 0x3F3: a VF1,
// VF2 or VF4 code fails it). 8 letters for the moves or a part, 20 at most. Typed in any case; I and L read as 1, O as
// 0; dashes and spaces ignored. "" for no fighter
std::string share_code(int fighter, const Look &look);
bool read_code(const std::string &code, int &fighter, Look &look);

// Online (Identity::extra, MAX_EXTRA 32): "C" then the base fighter (4 bits) and the look's fields without the check
// (the link's own is enough), at most 19 letters for any look. "" for a look as made (nothing to send); read: false for
// anything not one
std::string online_code(int fighter, const Look &look);
bool read_online_code(const std::string &extra, int &fighter, Look &look);
constexpr size_t MAX_ONLINE = 32;
// The look a player takes online: "C" alone for none (every fighter as made), else online_code's; read back (fighter -1
// for "C"), false for anything else
std::string online_extra(int fighter, const Look &look);
bool read_online_extra(const std::string &extra, int &fighter, Look &look);

} // namespace looks
