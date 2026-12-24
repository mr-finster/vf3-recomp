// Practice mode (Main menu > Practice): a versus against a dummy that never ends (both energies kept full, the clock
// held, the rounds won kept at none, a ring out back to the round's start), with each hit's damage and both players'
// inputs on screen. The game's own pieces do the fight (the select, its stages); this is what practice adds: the
// dummy's inputs, the damage read off the energies before they're refilled, the inputs' history, and where the game
// keeps what it needs (Revision D's work RAM, below). No board's run here: the host feeds it each frame. As VF2
// Recomp's Practice, but for VF3's own program and its fourth button, Escape.
#pragma once
#include "../machine/model3.h"
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

namespace practice {

// The players' inputs, as the game's own byte has them (a fighter's record + 0x1800, below; pressed = 1)
constexpr uint8_t P = 0x01, K = 0x02, G = 0x04, E = 0x08, DOWN = 0x10, UP = 0x20, RIGHT = 0x40, LEFT = 0x80;
inline uint8_t mirror(uint8_t v) { return uint8_t((v & ~(RIGHT | LEFT)) | ((v & RIGHT) ? LEFT : 0) | ((v & LEFT) ? RIGHT : 0)); }   // (left and right swapped)

// The dummy's fighter (Practice's setting 0-12): the select's twelve, row by row as it shows them (its row 0-1 and
// column 0-5), then Dural (12), the select's 13th spot past Kage (row 0, column 6) that Cheats > Dural on the select
// gives: Practice turns her spot on for itself when she's asked for (Model3::set_dural, at its restart)
constexpr int N_FIGHTERS = 13, DURAL = 12;
constexpr const char *FIGHTER_NAME[N_FIGHTERS] = { "Akira", "Pai", "Lau", "Wolf", "Jeffry", "Kage", "Sarah", "Jacky", "Shun", "Lion", "Aoi", "Taka", "Dural" };
inline int fighter_row(int f) { return f == DURAL ? 0 : f / 6; }
inline int fighter_col(int f) { return f == DURAL ? 6 : f % 6; }

// The stage (Practice's setting): 0 the game's own, else stage_choices()[setting - 1]. The stage screen's 13 (its table,
// Revision D 0x70418, Team Battle 0x76CF0) are the fighters' own in the select's order, Dural's last (the program's
// stage names: BUKAN Akira's dojo, YANE Pai's roofs, BANRI Lau's Great Wall, CAVE Wolf's, ISLANDS Jeffry's, EDOMURA
// Kage's, SUBWAY Sarah's, KOUJI Jacky's, IKADA Shun's raft, LIBRARY Lion's, KEIRYU Aoi's river, DOHYOU Taka's, DESERT
// Dural's); each its Dural version too (+16: the names' D versions; not the cave's or the river's, which the stage
// screen never gives, nor Dural's own), and in Team Battle VF3's version (+32, as Revision D had them)
constexpr int N_STAGES_MAX = 13 + 10 + 13;   // (the 13, 10 Dural versions, 13 VF3 versions)
struct StageChoice { uint8_t id; int fighter; int version; };   // (version 0 the stage, 1 Dural's, 2 VF3's)
inline std::vector<StageChoice> stage_choices(const uint8_t (&ids)[13], bool team_battle)
{
	std::vector<StageChoice> v;
	for (int i = 0; i < 13; i++) v.push_back({ ids[i], i, 0 });
	for (int i = 0; i < 12; i++)
		if (ids[i] != 4 && ids[i] != 6) v.push_back({ uint8_t(ids[i] + 16), i, 1 });
	if (team_battle)
		for (int i = 0; i < 13; i++) v.push_back({ uint8_t(ids[i] + 32), i, 2 });
	return v;
}

// The dummy: what player 2 does. Guard is VF's own button: standing it guards highs and mids, crouching (Down) lows
enum Dummy { STAND, CROUCH, GUARD, GUARD_CROUCH, GUARD_RANDOM, CPU_UNUSED, COUNTER, PLAYBACK, N_DUMMY };   // (COUNTER: guards, then counters; PLAYBACK: a recording, on a loop; 5 kept free: VF2's CPU, not offered)

// COUNTER's moves (Practice's Counter): the buttons, and a direction as the dummy faces (f toward the other fighter)
enum Dir { NONE, FWD, BACK, DOWN_, DOWN_FWD, DOWN_BACK, UP_, UP_FWD, UP_BACK, N_DIRS };
struct CounterMove { std::string name; Dir dir; uint8_t buttons; };
constexpr int N_BUTTON_SETS = 7;
constexpr uint8_t BUTTON_SET[N_BUTTON_SETS] = { P, K, P | K, P | G, K | G, P | K | G, E };   // (E: Escape, VF3's dodge)
inline std::string button_name(uint8_t b)
{
	std::string s;
	if (b & P) s += "P";
	if (b & K) s += s.empty() ? "K" : "+K";
	if (b & G) s += s.empty() ? "G" : "+G";
	if (b & E) s += s.empty() ? "E" : "+E";
	return s;
}
// every direction with every button set: 63, the direction's 7 together (none, f, b, d, df, db, u, uf, ub)
inline const std::vector<CounterMove> &counters()
{
	static const std::vector<CounterMove> list = [] {
		static const char *const DIR_NAME[N_DIRS] = { "", "f+", "b+", "d+", "df+", "db+", "u+", "uf+", "ub+" };
		std::vector<CounterMove> v;
		for (int d = 0; d < N_DIRS; d++)
			for (uint8_t b : BUTTON_SET) v.push_back({ std::string(DIR_NAME[d]) + button_name(b), Dir(d), b });
		return v;
	}();
	return list;
}
inline int n_counters() { return int(counters().size()); }
constexpr int COUNTER_DEFAULT = int(DOWN_) * N_BUTTON_SETS;   // (d+P)
constexpr size_t RECORD_MAX = 575;   // (a recording's frames: 10 s at the Model 3's 57.5 Hz)
constexpr int N_SLOTS = 3, SLOT_RANDOM = N_SLOTS;   // (recordings kept; Practice > Recording's choices: one of them, or Random)

// What the dummy needs from the game each frame (Ram::dummy_view)
struct View {
	int phase = 0;        // its record's +0x72: 0 free, 1 a move of its own, 2 and 3 reeling (a hit's or a guard's), 4 down, 5 and 6 getting up
	int impact = 0;       // its record's +0x44 on the frame a strike lands: 15 guarded, 14 a hit, 10 knocked away, 11 hit while down; 0 none
	bool hurt = false;    // it lost energy this frame
	bool facing_right = false;
	bool attacked = false;   // player 1 is in a strike of its own (from its start to its end)
	uint8_t p1 = 0;       // player 1's buttons now (a strike shows as one only a few frames after its press)
	int left = 0;         // its reeling's own countdown, in frames (its record's +0x76: a move's taken from 11 on)
};

struct DummyInput {
	int kind = GUARD;
	uint32_t rng = 0x9e3779b9u;
	bool low = false;           // (GUARD_RANDOM: crouching now)
	std::vector<uint8_t> recs[N_SLOTS];   // (PLAYBACK: the inputs recorded, a frame each; none: it stands)
	uint64_t made[N_SLOTS] = {};   // (each recording's order made, 0 none: Random records over the oldest once all are made)
	uint64_t n_made = 0;
	int slot = 0;               // (PLAYBACK: the recording played, or SLOT_RANDOM: a recorded one picked at random each time round)
	int playing = -1;           // (the recording playing now, -1 none yet)
	size_t at = 0;
	int hold = 0;               // (GUARD_RANDOM: frames left before it may switch)
	int counter = COUNTER_DEFAULT;   // (COUNTER: its move, counters()')
	bool guarded = false, hit = false;   // (COUNTER: a strike guarded and not answered yet; hit or thrown, not over it yet)
	int since = 0;              // (COUNTER: frames since the impact, its countdown set by the third)
	uint8_t p1_last = 0;        // (COUNTER: player 1's buttons a frame ago)
	int coming = 0;             // (COUNTER: frames left of waiting for the strike player 1 pressed)
	bool landed = false;        // (COUNTER: the strike player 1's in is the one guarded, none pressed since)
	int rest = 0;               // (COUNTER: frames left with nothing held after its move)
	int fire = 0;               // (COUNTER: frames left of the move held)
	// The dummy's input for the next frame (pressed = 1). COUNTER's from the game (View): a strike guarded (its impact
	// 15), the move as its reeling's countdown runs out, so it starts the first frame it can. While player 1's next strike
	// is coming (a string) it guards on, where it dropped its guard between two hits and took the second. Hit, guard on
	uint8_t next(const View &v = View())
	{
		switch (kind) {
		case COUNTER: {
			since++;
			const bool pressed = v.p1 & ~p1_last & (P | K);
			p1_last = v.p1;
			if (pressed) coming = 14; else if (coming > 0) coming--;
			if (pressed || !v.attacked) landed = false;
			if (v.impact == 15) landed = true;
			const bool string = (v.attacked && !landed) || coming > 0;   // (the counter let go, if it hasn't started)
			if (string && fire > 0 && v.left > 0 && v.phase != 1) { fire = 0; guarded = true; }
			if (v.impact == 15 && !hit) { guarded = true; since = fire = rest = 0; }
			if (v.hurt) { hit = true; guarded = false; fire = rest = 0; }
			if (hit && v.phase == 0 && v.impact == 0) hit = false;   // (over it)
			if (rest > 0) { rest--; return 0; }   // (after the move: no guard till it's over, else G cancels it)
			if (guarded && !string && since >= 3 && v.left <= 8) { fire = 4; guarded = false; }
			if (fire > 0) {   // (the move, held a few frames)
				if (--fire == 0) rest = 40;
				const CounterMove &c = counters()[size_t(counter) % counters().size()];
				const uint8_t f = v.facing_right ? RIGHT : LEFT, b = v.facing_right ? LEFT : RIGHT;
				const uint8_t vert = c.dir == DOWN_ || c.dir == DOWN_FWD || c.dir == DOWN_BACK ? DOWN : c.dir == UP_ || c.dir == UP_FWD || c.dir == UP_BACK ? UP : 0;
				const uint8_t h = c.dir == FWD || c.dir == DOWN_FWD || c.dir == UP_FWD ? f : c.dir == BACK || c.dir == DOWN_BACK || c.dir == UP_BACK ? b : 0;
				return uint8_t(c.buttons | vert | h);
			}
			return G;
		}
		case CROUCH: return DOWN;
		case GUARD: return G;
		case GUARD_CROUCH: return uint8_t(DOWN | G);
		case GUARD_RANDOM:
			if (--hold <= 0) {   // (a new stance every 0.3 to 1.3 s, either at random)
				rng = rng * 1664525u + 1013904223u;
				low = (rng >> 16) & 1;
				hold = 20 + int((rng >> 8) % 60);
			}
			return uint8_t(G | (low ? DOWN : 0));
		case PLAYBACK: {   // (kept as if facing left: turned round when it faces right, so forward stays forward after a switch of sides)
			if (playing < 0 || at >= recs[playing].size()) { playing = pick(); at = 0; }   // (each time round: Random's pick again)
			if (playing < 0) return 0;
			const uint8_t r = recs[playing][at++];
			return v.facing_right ? mirror(r) : r;
		}
		default: return 0;
		}
	}
	void calm() { guarded = hit = false; fire = rest = 0; }
	void restart() { at = 0; playing = -1; }   // (Playback from a recording's top, Random's pick made again)
	bool any() const { for (const auto &r : recs) if (!r.empty()) return true; return false; }
	// The recording Playback plays next: the one chosen, or Random's pick of those made (-1 none)
	int pick()
	{
		if (slot < N_SLOTS) return recs[slot].empty() ? -1 : slot;
		int have[N_SLOTS], n = 0;
		for (int i = 0; i < N_SLOTS; i++) if (!recs[i].empty()) have[n++] = i;
		if (n == 0) return -1;
		rng = rng * 1664525u + 1013904223u;
		return have[(rng >> 16) % unsigned(n)];
	}
	// The recording Record dummy makes: the one chosen; on Random the first not made yet, or else the oldest
	int record_slot() const
	{
		if (slot < N_SLOTS) return slot;
		int old = 0;
		for (int i = 0; i < N_SLOTS; i++) {
			if (recs[i].empty()) return i;
			if (made[i] < made[old]) old = i;
		}
		return old;
	}
};

// Each hit's damage and a combo's total, read off a fighter's energy each frame before it's refilled. A hit is part
// of the combo before it only while the fighter hasn't been able to act, nor touched the ground lying, since that
// hit: in a hit's stun standing or in the air (its phase 2, 3: launched and juggled; its height, the record's +0x14,
// above the floor all the while) it goes on; once it's free (0), in a move of its own or guarding (1), down (4) or
// getting up (5, 6) it's over, and the next hit (a jab after a gap, a down attack, a hit while rising) starts a new
// one. A hit's own first 2 frames show it free or in a move still (logged: 0, then 1, then the stun), so 0 and 1
// count from the third. Down (4) doesn't end it either: a hit before the fighter starts to rise (a low kick on the
// bounce after a heel kick, a down attack; the game's own air rule often still on) is the combo's, and it lies there
// only some 24 frames before it's up. Getting up (5, 6) ends it. Its phase not known: a gap in time
struct Damage {
	static constexpr int COMBO_GAP = 24, SHOW = 144, SETTLE = 2;   // (frames at 57.5 Hz: 0.4 s between a combo's hits when the phase isn't known; shown 2.5 s after the last; a hit's first frames)
	// The bar put back early (before it's hidden, SHOW after the last hit) only once the fighter's been able to act this
	// long: it filled at once as it could, and a late hit after a knee combo found it full (foops' and Gazuaaa's report)
	static constexpr int REFILL_WAIT = 60;   // (frames, about a second)
	int last = -1;              // (the energy last frame; -1 not known yet)
	int over_for = 0;           // (frames the combo's been over)
	int hit = 0, hits = 0, total = 0, all = 0, best = 0;
	uint64_t at = 0;            // (the frame of the last hit)
	std::string tag;            // (the last hit's rules, Rule::tags: "" none or not known)
	bool any = false;
	bool over = true;           // (the combo over: the fighter free or rising at some frame since the last hit)
	// a frame's energy: a fall is a hit. phase: the fighter's (View::phase; -1 not known)
	void frame(int energy, uint64_t now, int phase = -1)
	{
		if (last >= 0 && energy < last) {
			const int d = last - energy;
			const bool on = phase >= 0 ? !over : now - at <= uint64_t(COMBO_GAP);
			if (any && on) { hits++; total += d; }
			else { hits = 1; total = d; }
			hit = d; at = now; any = true; all += d;
			if (total > best) best = total;
			over = false; over_for = 0;
		} else if (phase >= 5 || ((phase == 0 || phase == 1) && now - at > uint64_t(SETTLE))) over = true;
		if (over) over_for++;
		last = energy;
	}
	void refilled(int energy) { last = energy; }   // (put back full: not a hit)
	// What the energy's to be this frame, of `full` (the note at its use)
	int bar(int e, int full, uint64_t now) const
	{
		const int low = (full * 2 + 4) / 5;
		if (any && !over) return e < low ? low : e;
		return e <= low || over_for >= REFILL_WAIT || !shown(now) ? full : e;
	}
	void reset() { *this = Damage(); }
	bool shown(uint64_t now) const { return any && now - at <= uint64_t(SHOW); }
	std::string text() const
	{
		if (!any) return "";
		if (hits > 1) return std::to_string(hits) + " hits " + std::to_string(total);
		return std::to_string(hit);
	}
	// The overlay's rows, the number first: the last combo's damage, its hits under it (over 1). Labels: the menu
	// language's "Damage" and "Hit Combo" (escaped)
	std::string rml(const std::string &l_damage, const std::string &l_combo) const
	{
		std::string out;
		auto row = [&](int n, const std::string &label) { out += "<div class=\"dr\"><span class=\"dv\">" + std::to_string(n) + "</span><span class=\"dl\">" + label + "</span></div>"; };
		row(total, l_damage);
		if (hits > 1) row(hits, l_combo);
		// (the last hit's rules, smaller and dimmer under the rows; in a combo that hit's own damage before them)
		if (!tag.empty()) out += "<div class=\"dt\">" + (hits > 1 ? "<span class=\"dh\">" + std::to_string(hit) + "</span>" : std::string()) + tag + "</div>";
		return out;
	}
};

// The rules the game's damage routine applied to a hit (Revision D 0x13DA4-0x140C0, Team Battle 0x16028-0x162F8: the
// same sums), from what the routine itself read and wrote: the striker's result flags it set (which counter, which
// of its six situations: the game's own names in its debug print, "air", "down", "tender", "yoke", "syagami",
// "point"), and its other inputs (the move's damage, the count of the combo's hits, the struck fighter in the air,
// the countered move's damage, the striker's last hit's move, its halving timer). The routine:
//   the bonus  a counter (flag 0x4): half the struck fighter's own move's damage; a small one (0x100): an eighth
//   one of    air (0x80000) and down (0x100000): the damage less a quarter; tender (0x20: only the head, chest or
//             waist touched) and yoke (0x20000): plus a quarter; syagami (0x40000: a mid on a croucher): plus an
//             eighth; point (0x40: a counter on the striking hand or foot; Revision D only): half, the bonus too
//   a combo   the struck fighter in the air (its state's 0x08000000): the 4th hit less an eighth, the 5th on less a
//             quarter; from the 2nd, the same move as the striker's last hit: less a quarter again
//   the sum   the damage and the bonus, at most 1.5 times the move's; halved from the 2nd hit while the timer runs
// All in whole numbers, each division rounded down. `damage` is that sum: the host shows the tags only when it is the
// damage the game stored (a check of this mirror on every hit)
struct Rule {
	// (the flags the routine sets, the same in both programs)
	static constexpr uint32_t COUNTER = 0x4, SMALL_COUNTER = 0x100, TENDER = 0x20, POINT = 0x40, YOKE = 0x20000, SYAGAMI = 0x40000, AIR = 0x80000, DOWN_ATTACK = 0x100000;
	struct In {
		int base = 0;            // the striker's move's damage
		uint32_t flags = 0;      // the striker's result flags, after the hit
		int count = 0;           // the combo's hits, this one counted
		bool in_air = false;     // the struck fighter's state's 0x08000000 as the hit landed
		int countered = 0;       // the struck fighter's own move's damage as the hit landed
		bool same_move = false;  // the striker's move is its last hit's
		bool halving = false;    // the striker's halving timer running
	};
	int damage = 0;
	std::string tags;
	// The tags' words, the menu language's (tr::PR_RULE_...: "{n}" the points or the percent; escaped by the host)
	struct Names { std::string counter, small_counter, body, dodge, crouch, air, down, point, combo, repeat, max, half, decimal; };   // (none: the sum only)
	static Rule of(const In &in, const Names &w)
	{
		Rule r;
		auto add = [&](const std::string &tmpl, const std::string &n) {
			if (tmpl.empty()) return;   // (no words given: the sum only)
			std::string t = tmpl;
			if (const size_t at = t.find("{n}"); at != std::string::npos) t.replace(at, 3, n);
			r.tags += (r.tags.empty() ? "" : " \xc2\xb7 ") + t;   // (a middle dot between two)
		};
		const std::string p25 = "25", p12 = "12" + w.decimal + "5", p50 = "50";
		const int b = in.base;
		int d = b, bonus = 0;
		const std::string *counter = nullptr;
		if (in.flags & COUNTER) { bonus = in.countered >> 1; counter = &w.counter; }
		else if (in.flags & SMALL_COUNTER) { bonus = in.countered >> 3; counter = &w.small_counter; }
		// (one of the six, in the routine's order. The game's names: air, down, tender = Body, yoke (よけ, the Escape
		// button's dodge) = Dodge, syagami (しゃがみ) = Crouching, point)
		const std::string *sit = nullptr, *sit_n = &p25;
		if (in.flags & AIR) { d = b - (b >> 2); sit = &w.air; }
		else if (in.flags & DOWN_ATTACK) { d = b - (b >> 2); sit = &w.down; }
		else if (in.flags & TENDER) { d = b + (b >> 2); sit = &w.body; }
		else if (in.flags & YOKE) { d = b + (b >> 2); sit = &w.dodge; }
		else if (in.flags & SYAGAMI) { d = b + (b >> 3); sit = &w.crouch; sit_n = &p12; }
		else if (in.flags & POINT) { d = b >> 1; bonus >>= 1; sit = &w.point; sit_n = &p50; }
		const std::string *combo_n = nullptr;
		bool repeat = false;
		if (in.in_air) {
			if (in.count > 4) { d -= d >> 2; combo_n = &p25; }
			else if (in.count > 3) { d -= d >> 3; combo_n = &p12; }
			if (in.count > 1 && in.same_move) { d -= d >> 2; repeat = true; }
		}
		int sum = d + bonus;
		const int most = b + (b >> 1);
		const bool capped = sum > most;
		if (capped) sum = most;
		const bool half = in.halving && in.count > 1;
		if (counter) add(*counter, std::to_string(sum - d));   // (the points it added, after the cap)
		if (sit) add(*sit, *sit_n);
		if (combo_n) add(w.combo, *combo_n);
		if (repeat) add(w.repeat, p25);
		if (capped) add(w.max, "1" + w.decimal + "5");
		if (half) { sum >>= 1; add(w.half, p50); }
		r.damage = sum;
		return r;
	}
};

// A player's inputs as lines: one a change, its frames held counted on it, the newest first
struct InputLog {
	static constexpr size_t LINES = 13;
	struct line { uint8_t bits; int frames; };
	std::deque<line> lines;
	void frame(uint8_t bits)
	{
		bits &= uint8_t(P | K | G | E | DOWN | UP | RIGHT | LEFT);
		if (!lines.empty() && lines.front().bits == bits) { if (lines.front().frames < 999) lines.front().frames++; return; }
		// (buttons pressed together by hand land a frame or two apart: P then P+K within 2 frames is one P+K line, as
		// fighting games' input displays show it; the direction the same, only buttons added)
		constexpr uint8_t BTN = P | K | G | E;
		if (!lines.empty() && lines.front().frames <= 2 && (bits & ~BTN) == (lines.front().bits & ~BTN) &&
		    (bits & BTN) != (lines.front().bits & BTN) && (bits & lines.front().bits & BTN) == (lines.front().bits & BTN) && (lines.front().bits & BTN)) {
			lines.front().bits = bits; lines.front().frames++; return;
		}
		lines.push_front({ bits, 1 });
		while (lines.size() > LINES) lines.pop_back();
	}
	void reset() { lines.clear(); }
	// a line's direction as an arrow ("" neutral)
	static std::string arrow(uint8_t b)
	{
		const bool u = b & UP, d = b & DOWN, l = b & LEFT, r = b & RIGHT;
		if (u && l) return "\xe2\x86\x96";   // ↖
		if (u && r) return "\xe2\x86\x97";   // ↗
		if (d && l) return "\xe2\x86\x99";   // ↙
		if (d && r) return "\xe2\x86\x98";   // ↘
		if (u) return "\xe2\x86\x91";
		if (d) return "\xe2\x86\x93";
		if (l) return "\xe2\x86\x90";
		if (r) return "\xe2\x86\x92";
		return "";
	}
	// the lines as RML, each: its frames, the direction's arrow (neutral: none), the buttons pressed as badges
	std::string rml() const
	{
		std::string out;
		bool any = false;
		for (const line &l : lines) any |= l.bits != 0;
		if (!any) return out;   // (nothing pressed in it: no lone count of frames)
		for (const line &l : lines) {
			out += "<div class=\"l\"><span class=\"n\">" + std::to_string(l.frames) + "</span><span class=\"a\">" + arrow(l.bits) + "</span><span class=\"pad\">";
			// (the pressed buttons only, as VF's own badges: P blue, K red, G green, E yellow)
			if (l.bits & P) out += "<span class=\"sp\"></span><span class=\"d p\">P</span>";
			if (l.bits & K) out += "<span class=\"sp\"></span><span class=\"d k\">K</span>";
			if (l.bits & G) out += "<span class=\"sp\"></span><span class=\"d g\">G</span>";
			if (l.bits & E) out += "<span class=\"sp\"></span><span class=\"d e\">E</span>";
			out += "</span></div>";
		}
		return out;
	}
};

// Where Revision D (and Team Battle: the same) keeps what practice reads and writes (work RAM, the game's addresses;
// found by RAM diffs, pokes and the program's own code, tools/vf3run and a probe of states saved in a fight). The board's RAM is the PowerPC's
// big-endian words in the host's order: a byte at address a is ram[a ^ 3].
//   0x102008  the game's mode (the profile's): 5 the select, 6 and 7 the VS screen and the fight
//   0x102010  the screen within it: 18 the character select, 22 the VS screen, 25-28 a round's way in, 105 then 106
//             fighting, 29-34 a round over (the KO or ring out, the replay), back to 25 for the next round
//   0x102108, 0x10210C  each fighter's record (player 1's 0x108780, player 2's 0x10A780), the fight's code's r14:
//             +0x00 a word, its 0x40000000 the fighter facing left (the code's own test, 0x109F8, of which way is
//                   forward: Left then, else Right)
//             +0x44 a byte set the frame a strike lands on it: 15 guarded, 14 a hit, 10 knocked away, 11 hit down
//             +0x56 its energy, a halfword (201 full at the arcade's 200)
//             +0x58 a word of its state; +0x1684 its move's flags (0x00800000 a strike); +0x16A2 the move's damage
//             +0x72 a byte, its phase (View::phase)
//             +0x1C88 its energy bar's, a halfword: each frame a quarter of the way to the energy, rounded down, so
//                   going up (a refill; never in the arcade) it stops 3 short: a sliver of red left
//             +0x1800 its input byte (P K G E, then Down Up Right Left)
//   A counter hit (0x13DE8-0x14084): the one hit's state word with 0x40000000 and move flags with 0x00800000 (a
//   strike of its own starting), its damage plus half that strike's damage, at most 1.5 times
//   0x106014  the round's clock, a word in frames (30 s: 1725)
//   0x10601A, 0x10601B  each player's rounds won (the profile's)
//   0x10607C  the stage (its number; written at the select or the VS screen, the fight's on it)
//   0x108044, 0x108045  player 1's row and column at the character select (the profile's), player 2's 0x80 on
//   0x10009F  who's pressed Start into the game: 0x10 player 1, 0x20 player 2 (vf3_netplay.h's joined)
// The addresses are the profile's (m3::PracticeRam): Revision D's above, Team Battle's the same
struct Ram {
	static constexpr int FIGHTING = 106;
	m3::Model3 &b;
	const m3::PracticeRam &a = *b.profile->practice;   // (Practice only where the profile has it: practice_allowed)
	uint8_t u8(uint32_t a) const { return a < b.ram.size() ? b.ram[a ^ 3] : 0; }
	void set8(uint32_t a, uint8_t v) { if (a < b.ram.size()) b.ram[a ^ 3] = v; }
	uint32_t u32(uint32_t a) const { uint32_t v = 0; if (a + 4 <= b.ram.size()) memcpy(&v, &b.ram[a & ~3u], 4); return v; }
	void set32(uint32_t a, uint32_t v) { if (a + 4 <= b.ram.size()) memcpy(&b.ram[a & ~3u], &v, 4); }
	int s16(uint32_t a) const { return int16_t(uint16_t(u8(a) << 8 | u8(a + 1))); }
	void set16(uint32_t a, int v) { set8(a, uint8_t(uint16_t(v) >> 8)); set8(a + 1, uint8_t(v)); }
	int mode() const { return u8(b.profile->mode); }
	int screen() const { return u8(a.screen); }
	uint8_t stage() const { return u8(a.stage); }
	void set_stage(uint8_t id) { set8(a.stage, id); }   // (the stage's number: stage_choices')
	uint32_t clock() const { return u32(a.clock); }
	void set_clock(uint32_t v) { set32(a.clock, v); }
	void no_rounds_won() { set8(b.profile->rounds_p1, 0); set8(b.profile->rounds_p2, 0); }
	bool fighting() const { return mode() == 7 && screen() == FIGHTING; }
	// fighter p's record, 0 if it isn't where a fight keeps them
	uint32_t record(int p) const
	{
		const uint32_t r = u32(a.records + 4 * uint32_t(p));
		return r >= 0x100000 && r + 0x1900 <= b.ram.size() ? r : 0;
	}
	bool energy(int p, int &e) const { const uint32_t r = record(p); if (!r) return false; e = s16(r + a.energy); return e >= -64 && e <= 1000; }
	void set_energy(int p, int e) { if (const uint32_t r = record(p)) set16(r + a.energy, e); }
	// the bar's last few up to the energy (its easing up stops 3 short)
	void settle_bar(int p, int e) { if (const uint32_t r = record(p); r && s16(r + a.bar) < e && s16(r + a.bar) >= e - 3) set16(r + a.bar, e); }
	int phase(int p) const { const uint32_t r = record(p); return r ? u8(r + a.phase) : -1; }
	bool in_air(int p) const { const uint32_t r = record(p); return r && (u8(r + a.state) & 0x08); }   // (the state's 0x08000000, as the damage routine reads it)
	int impact(int p) const { const uint32_t r = record(p); return r ? u8(r + a.impact) : 0; }
	bool facing_right(int p) const { const uint32_t r = record(p); return r && !(u8(r + a.facing) & 0x40); }
	// What the damage routine reads of a hit on fighter p, sampled by the host: `before` as the frame of the hit began
	// (what the routine then read: the struck fighter's state and move, the striker's last hit's move and timer), the
	// rest after it (what the routine wrote: the flags, the count, the damage)
	struct HitBefore { bool ok = false, in_air = false, halving = false; int countered = 0, last_move = 0; };
	HitBefore hit_before(int p) const
	{
		HitBefore h;
		const uint32_t v = record(p), k = record(p ^ 1);
		if (!v || !k) return h;
		h.ok = true;
		h.in_air = u8(v + a.state) & 0x08;
		h.countered = u8(v + a.move_damage);
		h.last_move = uint16_t(s16(k + a.last_move));
		h.halving = uint16_t(s16(k + a.half_timer)) != 0;
		return h;
	}
	// the hit on fighter p this frame gave: the routine's inputs for Rule, and the damage it stored (false: no records)
	bool hit_rule(int p, const HitBefore &before, Rule::In &in, int &stored) const
	{
		const uint32_t v = record(p), k = record(p ^ 1);
		if (!v || !k || !before.ok) return false;
		in.base = u8(k + a.move_damage);
		in.flags = u32(k + a.hit_flags);
		in.count = u8(v + a.hit_count);
		in.in_air = before.in_air;
		in.countered = before.countered;
		in.same_move = uint16_t(s16(k + a.last_move)) == before.last_move;   // (the routine leaves the hit's move there: the same as before, a repeat)
		in.halving = before.halving;
		stored = uint16_t(s16(v + a.hit_damage));
		return true;
	}
	int left(int p) const { const uint32_t r = record(p); return r ? s16(r + a.phase + 4) : 0; }   // (+0x76: its reeling's countdown)
	bool striking(int p) const { const uint32_t r = record(p); return r && (u8(r + a.move_flags + 1) & 0x80); }   // (its move's flags: a strike)
	// player p's place at the character select (row 0-1, column 0-6), false when not at it
	bool select_cursor(int p, int &row, int &col) const
	{
		if (mode() != 5 || screen() != 18) return false;
		const uint32_t o = p ? 0x80u : 0u;
		row = u8(a.select_row + o) & 1; col = u8(a.select_row + 1 + o);
		return col <= 6;
	}
	bool joined(int p) const { return (u8(a.joined) >> (4 + p)) & 1; }
	uint8_t joins() const { return u8(a.joined); }
};

// Counter hit: the dummy's record made a strike's starting (its state word's 0x40000000, its move's flags'
// 0x00800000, the move's damage 255) while player 1's strike is out and the dummy's free, put back as it was after.
// The game's counter (0x13DE8) then adds half the countered move's damage, at most 1.5 times the hit's: with 255 the
// most, every hit's (a max counter; the float is the same whatever the countered move's damage)
struct CounterHit {
	bool set = false;
	uint8_t was[3] = {};
	void frame(Ram &ram, bool on)
	{
		const uint32_t r = ram.record(1);
		const uint32_t st = r + ram.a.state, fl = r + ram.a.move_flags + 1, dm = r + ram.a.move_damage;
		const bool want = on && r && ram.striking(0) && ram.phase(1) == 0;
		if (want && !set) {
			was[0] = ram.u8(st); was[1] = ram.u8(fl); was[2] = ram.u8(dm);
			set = true;
		}
		if (want) {
			ram.set8(st, uint8_t(ram.u8(st) | 0x40));
			ram.set8(fl, uint8_t(ram.u8(fl) | 0x80));
			ram.set8(dm, 0xFF);
		} else if (set) {   // (taken off again once the dummy's free (phase 0): kept pending through a move or a hit it's in)
			if (!r) set = false;
			else if (ram.phase(1) == 0) {
				ram.set8(st, uint8_t((ram.u8(st) & ~0x40) | (was[0] & 0x40)));
				ram.set8(fl, uint8_t((ram.u8(fl) & ~0x80) | (was[1] & 0x80)));
				ram.set8(dm, was[2]);
				set = false;
			}
		}
	}
};

} // namespace practice
