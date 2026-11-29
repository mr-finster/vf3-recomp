// Cheats > Dural's stage (issue #22): on the stage screen between two players (Arcade settings > Stage select:
// Challenger; online, Online > Settings > Stage select), the picking player confirms a stage the way chosen (below)
// and the match is on that stage's Dural version. Done through that player's inputs only, so online it's what the other side plays
// too (the input word is what netplay sends) and the other player needs no cheat.
//
// The game's own rule (the stage screen's routine, Revision D 0x2E220, Team Battle 0x32698; the same RAM in both,
// r13-relative): the cursor's row (0x1020C5, 0-1) and column (0x1020C6; 6 stages in the top row, 7 below, the column
// wrapping) give the stage's number from a table (Revision D 0x70418, Team Battle 0x76CF0, the same 13 bytes: 14 9 12
// 4 1 5 / 2 7 11 8 6 15 13), kept at 0x1020C7. The pick is made when the picker presses a button (Punch, Kick, Guard,
// Escape) or the screen's timer (a word at 0x10200C: 703 down to 0, about 12 s) runs out. Then a byte (0x10637C, 0 at
// power-on, kept between matches) has the timer's seconds left (timer / 64, 10 down to 0) added to it, and:
// - Revision D (0x2E33C-0x2E390): the stage's Dural version (+16) if that byte is then a multiple of 17 and the picker
//   holds Start, except stages 4 (the cave) and 6 (Aoi's river), by their number (cmpwi r4,6 / cmpwi cr1,r4,4);
//   else the plain stage.
// - Team Battle (0x327B4-0x32810): Start not held, the plain stage; held, the Dural version if the byte's a multiple
//   of 17 and the stage isn't 4 or 6, else a third version (+32, the stage as VF3 had it).
// So "Start held till the timer ends" works only while the byte's a multiple of 17 already (as at power-on), and a
// button pressed with Start held works in one second of the timer: the one that makes it 17's multiple (17 - byte % 17,
// when that's 10 or less; else no second can, by inputs).
// The versions themselves (each stage's record: Revision D 0x6E400 + 256 a stage, Team Battle 0x760C0 + 64; its
// backdrop at +0x34): Revision D's 20 and 21 are 4's and 5's records but for their names (DCAVE, DEDOMURA), and look
// the same as them; 22, Aoi's river at night, is there but the routine never picks it. Team Battle gave its plain cave
// and Kage's castle a new sky (a pale one with a skyline, a blue one), and kept VF3's darker cave and sunset as their
// +16 and +32 versions (20 and 36 the same picture, 21 and 37 too). So the cave's Dural look in Team Battle is its VF3
// version, which Start held gives whatever the byte: the cheat holds Start and picks at once there (online too).
//
// The cheat's ways (Cheats > Dural's stage; settings.ini's cheat_dural_stage, issues #22, #36, #50; the owner: every way
// asked for an option), each only the picker's own input word, so online the other side gets the words and needs no
// rule of its own, whichever version it runs:
// - Start + Guard / Punch (7, the default since v0.1.23; matrix199x's in #36, players' ask): Start held and Guard asks
//   for the Dural version; Start held and Punch for the VF3 version every time: the press held back (Start held for
//   them, the rest of their stick and buttons too) till a second of the timer that can't make it Dural's (the arcade's
//   luck taken out; at most about a second); a button alone, or Start with Kick or Escape, the plain stage (Start let
//   go for them before the press goes through, so the arcade's luck can't make it Dural's or VF3's); Start held till
//   the timer's end the game's own. (The stages the screen never offers, the 1 vs 1 opening's daytime Great Wall among
//   them: that one is the Great Wall's VF3 version, 44 (OBANRI), which Start and Punch give; the rest, TEST0, SUBWAY2
//   and TEST1 (0, 3, 10, and their +16, +32), only a write to the game's RAM can give, never inputs.) Before v0.1.23
//   the default was Off, and 1 (Start + any button: Dural's version, Start held till the end VF3's) a way of its own;
//   both are read as this (1, and no key in settings.ini; 2, v0.1.15's Start, too).
// - A button (3 Guard, 4 Punch, 5 Kick, 6 Escape; v0.1.16-v0.1.21's Guard, the button chosen as ac-gamers asked in
//   #50): that button pressed (Start held or not) asks for the Dural version. The other buttons and Start held till the
//   timer's end are the game's own (Start and one of them: Team Battle's VF3 version, or Dural's by the arcade's luck).
// - Off (0): the arcade's own (written as 0 in settings.ini, not left out: no key is the default).
// Asked for the Dural version: Start is held for them from then till the screen ends, the rest of their stick and
// buttons held back, and Guard pressed for them in a second that makes it Dural's. Offline that's at once: the byte
// set so the second now does (a write to the game's RAM; Start and Punch's VF3 version the same way, the byte set so
// the second now doesn't). Never online, where both sides must play the same game: there the press waits for the
// second (up to about 12 s: countdown() says how long, the screen shows it) or, none left, does what the game does
// (and the screen says why). Which stage is picked is the one the game will see when the press reaches it: the stick's
// presses still on their way (online, the input delay's) moved first. Aoi's river (both programs) and Revision D's
// cave it leaves to the game (the press goes through: with Start, Team Battle's VF3 version, Revision D's plain one),
// and the toast says the stage screen never gives their Dural version (issue #36); Team Battle's cave gets its VF3
// version, its Dural look, at once.
#pragma once
#include "../machine/model3.h"
#include <algorithm>
#include <cstdint>

namespace dural_stage {

// The stage screen's RAM (both programs': the mode byte's profile, 0x102008, says it's one of them)
constexpr uint32_t MODE = 0x102008, SCREEN = 0x102010, TIMER = 0x10200C, COUNTER = 0x10637C, PICKER = 0x106092 /* 1: player 2 */,
                   PICKED = 0x10636A /* the stage picked, 0xFF till then */, ROW = 0x1020C5, COLUMN = 0x1020C6, STAGE = 0x1020C7 /* the cursor's stage */, HELD = 0x100080;
// The stage screen's stages by row and column (the table above)
constexpr uint8_t STAGES[2][7] = { { 14, 9, 12, 4, 1, 5 }, { 2, 7, 11, 8, 6, 15, 13 } };
constexpr int CAVE = 4, AOIS = 6;
// The input word's bits (vf3net::pack's)
enum : uint16_t { PUNCH = 16, KICK = 32, GUARD = 64, ESCAPE = 128, START = 256, COIN = 512 };
constexpr uint16_t BUTTONS = PUNCH | KICK | GUARD | ESCAPE;

// The cheat's ways (settings.ini's numbers; 1, v0.1.22's Start + any button, and 2, v0.1.15's Start, are read as 7)
enum Method { OFF = 0, BUTTON_GUARD = 3, BUTTON_PUNCH = 4, BUTTON_KICK = 5, BUTTON_ESCAPE = 6, START_GUARD_PUNCH = 7 };
constexpr int DEFAULT = START_GUARD_PUNCH;   // (no key in settings.ini)
constexpr int METHODS[] = { OFF, START_GUARD_PUNCH, BUTTON_GUARD, BUTTON_PUNCH, BUTTON_KICK, BUTTON_ESCAPE };   // (the menu's order)
inline int method_of(int v)
{
	if (v == 1 || v == 2) return START_GUARD_PUNCH;
	for (int m : METHODS) if (m == v) return v;
	return DEFAULT;
}
// A button way's button (none for the others)
inline uint16_t method_button(int m)
{
	return m == BUTTON_GUARD ? GUARD : m == BUTTON_PUNCH ? PUNCH : m == BUTTON_KICK ? KICK : m == BUTTON_ESCAPE ? ESCAPE : 0;
}

// A player's switches as that word, and back (test and service untouched)
inline uint16_t word(const m3::Controls &c, int p)
{
	return uint16_t((c.up[p] ? 1 : 0) | (c.down[p] ? 2 : 0) | (c.left[p] ? 4 : 0) | (c.right[p] ? 8 : 0) | (c.punch[p] ? PUNCH : 0) |
	                (c.kick[p] ? KICK : 0) | (c.guard[p] ? GUARD : 0) | (c.escape[p] ? ESCAPE : 0) | (c.start[p] ? START : 0) | (c.coin[p] ? COIN : 0));
}
inline void set(m3::Controls &c, int p, uint16_t b)
{
	c.up[p] = b & 1; c.down[p] = b & 2; c.left[p] = b & 4; c.right[p] = b & 8; c.punch[p] = b & PUNCH; c.kick[p] = b & KICK;
	c.guard[p] = b & GUARD; c.escape[p] = b & ESCAPE; c.start[p] = b & START; c.coin[p] = b & COIN;
}

struct Picker
{
	int trigger = 0;   // the way (Method; 0 off)
	enum Said { nothing, waiting, no_version, not_this_time, vf3_version, picked_stage };

	// The input word the game gets for player p (0, 1) this frame, from the player's own: `lead` frames before it
	// counts (online, the input delay), `may_write` (offline only) to set the byte so the pick is made at once.
	// `said`: what to tell the player (waiting: `wait_s` seconds till the pick; vf3_version: Team Battle's cave;
	// picked_stage, for the log: the stage the game picked, its number (+16 Dural's, +32 VF3's) in `wait_s`)
	uint16_t filter(m3::Model3 &board, int p, uint16_t bits, int lead, bool may_write, Said &said, int &wait_s)
	{
		left[p] = -1;
		const uint16_t out = pick(board, p, bits, lead, may_write, said, wait_s);
		sent[p][at[p]] = out;   // (the words on their way, for picked())
		at[p] = (at[p] + 1) % HISTORY;
		return out;
	}
	// A Dural pick waiting for its second (online): the seconds left till it's made, -1 none (shown on the screen)
	int countdown(int p) const { return left[p]; }

private:
	uint16_t pick(m3::Model3 &board, int p, uint16_t bits, int lead, bool may_write, Said &said, int &wait_s)
	{
		said = nothing;
		wait_s = 0;
		const int method = method_of(trigger);
		const uint16_t pressed = bits & BUTTONS & ~was[p];   // (the buttons pressed now)
		was[p] = bits & BUTTONS;
		auto byte = [&](uint32_t a) { return board.ram.size() > a ? board.ram[a ^ 3] : 0; };
		const bool screen = method && board.profile->mode == MODE && byte(MODE) == 5 && (byte(SCREEN) == 19 || byte(SCREEN) == 20) &&
		                    (byte(PICKER) == 1) == (p == 1);   // (1 player 2, else player 1: the routine's test)
		if (!screen) { armed[p] = now[p] = vf3[p] = plain[p] = logged[p] = false; at_s[p] = -1; return bits; }
		if (byte(PICKED) != 0xFF && !logged[p]) { logged[p] = true; said = picked_stage; wait_s = byte(PICKED); }   // (the stage picked, its version's number)
		if (byte(PICKED) != 0xFF) return !armed[p] ? bits : plain[p] ? uint16_t(bits & ~START) : uint16_t(START);   // (picked: Start held, or let go, till the screen ends)
		const int timer = (byte(TIMER) << 24 | byte(TIMER + 1) << 16 | byte(TIMER + 2) << 8 | byte(TIMER + 3)) - lead;
		auto second = [&] { return (17 - byte(COUNTER) % 17) % 17; };   // (the timer's second that makes it Dural's)
		const bool start_held = byte(HELD + 3) & (0x10 << p);   // (the game has the picker's Start held)
		// (offline, the press made at once: the second the timer's in, unless it's nearly over (then the next), so the
		// press reaches the game well inside it)
		auto second_now = [&] { return timer >= 64 && (timer & 63) < 8 ? (timer >> 6) - 1 : std::max(timer, 0) >> 6; };
		auto inside = [&](int s) { return timer < 64 ? s == 0 : (timer >> 6) == s && (timer & 63) >= 4 && (timer & 63) <= 59; };
		if (!armed[p]) {
			// What this press asks for, by the way chosen
			const bool start = bits & START;
			const bool gp = method == START_GUARD_PUNCH;
			const bool dural = gp ? start && (pressed & GUARD) : (pressed & method_button(method)) != 0;
			const bool vf3_asked = !dural && gp && start && (pressed & PUNCH);
			if (!dural && !vf3_asked) {
				if (gp && start && pressed && byte(SCREEN) == 20) {   // (Start and Kick or Escape: the plain stage, Start let go first)
					armed[p] = plain[p] = true;
					press[p] = pressed;
					return uint16_t(bits & ~(START | BUTTONS));
				}
				return bits;
			}
			const int c = picked(board, p, bits, lead);
			if (vf3_asked) {   // (Start and Punch: the VF3 version, the press kept from the second that would be Dural's)
				armed[p] = vf3[p] = true;
				any_second[p] = c == CAVE || c == AOIS;   // (never Dural's: any second will do)
				if (may_write && !any_second[p]) {   // (offline: the second now made one that isn't)
					at_s[p] = second_now();
					int n = byte(COUNTER);   // (the sum not a multiple of 17, as a byte or not)
					auto dural_at = [&](int b) { return (b + at_s[p]) % 17 == 0 || uint8_t(b + at_s[p]) % 17 == 0; };
					while (dural_at(n)) n = n >= 128 ? n - 1 : n + 1;
					board.ram[COUNTER ^ 3] = uint8_t(n);
				}
			} else {
				if (c == CAVE && board.profile == &m3::VF3_TB) {   // (its VF3 version: Start held is enough)
					armed[p] = now[p] = true;
					said = vf3_version;
					return START;
				}
				if (c == CAVE || c == AOIS) { said = no_version; return bits; }
				if (may_write) {   // (offline: the byte set so the second now makes it Dural's)
					at_s[p] = second_now();
					int n = byte(COUNTER) + (17 - (byte(COUNTER) + at_s[p]) % 17) % 17;
					if (n > 255) n -= 17;
					board.ram[COUNTER ^ 3] = uint8_t(n);
				} else if (second() && timer - 6 < second() * 64) {   // (that second's past, or none is: 11-16; the last, 0, the timer's end makes too)
					said = not_this_time;
					return bits;
				}
				armed[p] = true;
				said = waiting;
				wait_s = at_s[p] >= 0 ? 0 : std::max(0, timer - (second() * 64 + 32)) / 58;
			}
		}
		if (plain[p]) {
			// Start let go, and once the game has it so, the button pressed (nothing else meanwhile)
			const uint16_t base = uint16_t(bits & ~(START | BUTTONS));
			return byte(SCREEN) == 20 && !start_held ? uint16_t(base | press[p]) : base;
		}
		uint16_t out = START;
		if (vf3[p]) {
			if (byte(SCREEN) != 20 || !start_held) return out;
			// Start held, and once the game has it, Punch pressed well inside a second that isn't the Dural one (the
			// last second, 0, if it is: none after it can be other, the timer's end the same); offline, the second set
			const int s = timer >> 6, in = timer & 63;
			if (any_second[p] || (at_s[p] >= 0 ? inside(at_s[p]) || (timer >> 6) < at_s[p] : timer < 64 || (s != second() && in >= 4 && in <= 59))) out |= PUNCH;
			return out;
		}
		// Start held, and once the game has it, Guard pressed in the middle of the second (or as near it as it gets);
		// offline, well inside the second set (Team Battle's cave: at once)
		const bool go = now[p] || (at_s[p] >= 0 ? inside(at_s[p]) || (timer >> 6) < at_s[p] : timer <= second() * 64 + 32);
		if (!go && at_s[p] < 0) left[p] = (std::max(0, timer - (second() * 64 + 32)) * 2 + 114) / 115;   // (seconds left, by the game's 57.5 frames a second, rounded up)
		if (byte(SCREEN) != 20 || !start_held) return out;
		if (go) out |= GUARD;
		return out;
	}

	// The stage the game will pick when this frame's word reaches it, `lead` frames on: the cursor moved by the words
	// sent before it that it hasn't run yet, then this one, as the routine moves it (Revision D 0x2E25C-0x2E324, Team
	// Battle 0x326D4-0x3279C): a new right or left press moves the column (not with a new up or down), wrapping in the
	// row; a new down or up the row, kept to 0-1, and the column on with right or left held
	int picked(m3::Model3 &board, int p, uint16_t bits, int lead) const
	{
		auto byte = [&](uint32_t a) { return board.ram.size() > a ? board.ram[a ^ 3] : 0; };
		int row = byte(ROW), col = byte(COLUMN);
		if (row > 1 || col > row + 5) return byte(STAGE);
		for (int k = std::clamp(lead, 0, int(HISTORY) - 2); k >= 0; k--) {
			const uint16_t w = k ? sent[p][(at[p] + HISTORY - k) % HISTORY] : bits, fresh = w & ~sent[p][(at[p] + HISTORY - k - 1) % HISTORY];
			int dr = 0, dc = 0;
			if ((fresh & 8) && !(fresh & 1)) dc = 1;    // (right)
			if ((fresh & 4) && !(fresh & 2)) dc = -1;   // (left)
			if (fresh & 2) { if (w & 8) dc = 1; dr = 1; }    // (down)
			if (fresh & 1) { if (w & 4) dc = -1; dr = -1; }  // (up)
			row = std::clamp(row + dr, 0, 1);
			col += dc;
			if (col < 0) col = row + 5;
			if (col > row + 5) col = 0;
		}
		return STAGES[row][col];
	}

	static constexpr int HISTORY = 32;
	uint16_t sent[2][HISTORY] = {};   // (each player's last words, as sent: at[p] the next's place)
	int at[2] = {};
	bool armed[2] = {}, now[2] = {};
	bool vf3[2] = {}, any_second[2] = {};   // (Start and Punch's VF3 version asked; the stage never Dural's)
	bool logged[2] = {};                    // (the stage picked, said in the log)
	bool plain[2] = {};                     // (Start and Kick or Escape: the plain stage, Start let go first)
	uint16_t press[2] = {};                 // (that press, held back till then)
	int at_s[2] = { -1, -1 };               // (offline: the second the press is made in, the byte set for it; -1 none)
	int left[2] = { -1, -1 };               // (countdown()'s)
	uint16_t was[2] = {};   // (each player's buttons last frame)
};

} // namespace dural_stage
