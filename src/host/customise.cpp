// Game > Customize's screen (customise.h): VF4 Recomp's customise.cpp as VF1 Recomp ported it, on VF3's looks
// (looks.h). The layout, the look, the controls, the try-on by resting, the profiles and their looks, the options and
// Random are VF4's; the categories are VF3's: the colours (clothes, skin, hair: chips, and a colour of one's own), the
// outfit (the game's own second) and the moves (any fighter's whole moveset, shown by the fighter as the cursor rests).
#include "customise.h"
#include "online.h"
#include "text.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>

namespace customise {

const int ORDER[ORDER_N] = { 0, 6, 4, 7, 5, 3, 2, 1, 8, 10, 11, 12, 9 };   // (the select's: its top row, its bottom row, then Dural)

namespace {

const char *const NAMES[looks::FIGHTERS] = { "Akira Yuki", "Jacky Bryant", "Sarah Bryant", "Kage-Maru", "Lau Chan", "Jeffry McWild", "Pai Chan",
                                              "Wolf Hawkfield", "Shun Di", "Dural", "Lion Rafale", "Aoi Umenokoji", "Taka-Arashi" };
// (short, for a line of moves: "Pai's")
const char *const SHORT[looks::FIGHTERS] = { "Akira", "Jacky", "Sarah", "Kage", "Lau", "Jeffry", "Pai", "Wolf", "Shun", "Dural", "Lion", "Aoi", "Taka-Arashi" };

// The items: the categories, the fighter's arrows, the profile, the fighter's saved looks and their options, then the
// panel's tiles (as many as the most a panel has: the colours' three rows, ROW apart, of the as made dash, 16 chips and
// Custom; a panel shows only its own, the rest have no element), then the stage
constexpr int COLOURS = 3, CHIPS = 16, ROW = CHIPS + 2;   // (a row: 0 as made, 1-16 the chips, 17 Custom)
enum : int { CAT = 0, CATS = 6, PREV = CAT + CATS, NEXT, PROFILE, SLOT, OPTIONS = SLOT + looks::SLOTS,
             TILE, TILES = COLOURS * ROW, STAGE = TILE + TILES, MOVESET, COUNT };   // (MOVESET: the moves' row, < Pai's >)
enum : int { C_HEAD, C_UPPER, C_LOWER, C_COLOURS, C_OUTFIT, C_MOVES };
const tr::text CAT_NAME[CATS] = { tr::CU_HEAD, tr::CU_UPPER, tr::CU_LOWER, tr::CU_COLOURS, tr::CU_OUTFIT, tr::CU_MOVES };
const tr::text ROW_NAME[COLOURS] = { tr::CU_CLOTHES, tr::CU_SKIN, tr::CU_HAIR };
constexpr int OUTFITS = 3;   // (own, Type A, Type B)

int at = 0, cat = C_COLOURS;   // (the fighter, as the select's order; the category shown)
int prof = 0;                  // (the profile whose looks are changed: player 1's as the screen opens)
std::string test_clip;         // (the clipboard of a hidden test run: the user's left alone)
void clip_set(const std::string &t) { if (getenv("VF_HIDDEN")) test_clip = t; else SDL_SetClipboardText(t.c_str()); }
std::string clip_get()
{
	if (getenv("VF_HIDDEN")) return test_clip;
	char *c = SDL_GetClipboardText();
	std::string t = c ? c : "";
	SDL_free(c);
	return t;
}

int wrap(int i, int n) { return ((i % n) + n) % n; }
int fighter() { return ORDER[at]; }
std::string E(const std::string &s) { return menu_escape(s); }
std::string two(int n) { return (n < 10 ? "0" : "") + std::to_string(n); }
std::string hex6(uint32_t c) { char b[8]; snprintf(b, sizeof b, "%06X", unsigned(c) & 0xFFFFFF); return b; }
std::string hint(const char *key, tr::text what) { return "<div class=\"hint\"><div class=\"key\">" + E(key) + "</div><div>" + E(what) + "</div></div>"; }
// custom::parts_refusal_of's reason as the menus' language says it: by its code, the fighter it names put in (a costume:
// " 2P" on the second outfit); one with no words of its own here, its English
std::string refusal_text(const m3::custom::Refusal &r)
{
	using namespace m3::custom;
	static const std::pair<Why, tr::text> said[] = {
		{ WHY_TOO_BIG, tr::CU_WHY_TOO_BIG }, { WHY_KNEE_GAP, tr::CU_WHY_KNEE_GAP }, { WHY_HEAD_ONE, tr::CU_WHY_HEAD_ONE },
		{ WHY_CHROME, tr::CU_WHY_CHROME }, { WHY_NO_ROOM, tr::CU_WHY_NO_ROOM }, { WHY_PROGRAM, tr::CU_WHY_PROGRAM },
		{ WHY_COSTUME, tr::CU_WHY_COSTUME }, { WHY_NO_OWN_HEAD, tr::CU_WHY_NO_OWN_HEAD },
		{ WHY_FRAME_BIG, tr::CU_WHY_FRAME_BIG }, { WHY_FRAME_SMALL, tr::CU_WHY_FRAME_SMALL },
		{ WHY_OWN_CODE_UPPER, tr::CU_WHY_OWN_CODE_UPPER }, { WHY_OWN_CODE_LEGS, tr::CU_WHY_OWN_CODE_LEGS },
		{ WHY_JOINTS_ARMS, tr::CU_WHY_JOINTS_ARMS }, { WHY_JOINTS_LEGS, tr::CU_WHY_JOINTS_LEGS },
		{ WHY_HAIR_ROM, tr::CU_WHY_HAIR_ROM }, { WHY_BELT_APRON, tr::CU_WHY_BELT_APRON },
		{ WHY_HIPS_PIECE, tr::CU_WHY_HIPS_PIECE }, { WHY_LEG_JOINTS, tr::CU_WHY_LEG_JOINTS },
		{ WHY_SHINE, tr::CU_WHY_SHINE },
	};
	const std::string who = r.fighter >= 0 && r.fighter < 26 ? std::string(SHORT[r.fighter % 13]) + (r.fighter >= 13 ? " 2P" : "") : std::string();
	for (const auto &[code, t] : said)
		if (r.code == code) return tr::fill(t, { { "fighter", who } });
	return r.why;
}
std::string possessive(int f) { return tr::fill(tr::CU_MV_ALL_OF, { { "fighter", SHORT[f] } }); }

const std::array<uint32_t, 16> &chips(int row) { return row == 0 ? looks::clothes_chips() : row == 1 ? looks::skin_chips() : looks::hair_chips(); }
uint32_t &colour_of(looks::Look &l, int row) { return row == 0 ? l.clothes : row == 1 ? l.skin : l.hair; }
uint32_t colour_of(const looks::Look &l, int row) { return row == 0 ? l.clothes : row == 1 ? l.skin : l.hair; }
int chip_of(uint32_t c, int row) { for (int i = 0; i < CHIPS; i++) if (chips(row)[size_t(i)] == c) return i; return -1; }
// The heads: the fighter's own, then every costume's but Dural's (her chrome is one piece), the select's order, the
// first outfits then the second ("Akira 2P")
constexpr int HEADS_N = 25;
int head_costume(int t)   // (the list's row t: 0 own, -1)
{
	if (t <= 0 || t >= HEADS_N) return -1;
	const int k = t - 1, f = ORDER[k % 12];
	return f + (k >= 12 ? 13 : 0);
}
int head_row(int costume) { for (int t = 1; t < HEADS_N; t++) if (head_costume(t) == costume) return t; return 0; }
std::string head_name(int t) { const int c = head_costume(t); return c < 0 ? std::string(tr::CU_OWN) : std::string(SHORT[c % 13]) + (c >= 13 ? " 2P" : ""); }
// the parts from other costumes: the head, the upper body (chest, arms, hands), the lower body (hips, legs, feet), each
// a list as the heads' (the fighter's own, then every costume's but Dural's)
bool is_part(int c) { return c == C_HEAD || c == C_UPPER || c == C_LOWER; }
int8_t &part_of(looks::Look &l, int c) { return c == C_UPPER ? l.upper : c == C_LOWER ? l.lower : l.head; }
int8_t part_of(const looks::Look &l, int c) { return c == C_UPPER ? l.upper : c == C_LOWER ? l.lower : l.head; }
bool is_list(int c) { return c == C_OUTFIT || is_part(c); }
int list_size(int c) { return c == C_OUTFIT ? OUTFITS : is_part(c) ? HEADS_N : 0; }   // (the moves: no tiles, their row's MOVESET)

// The moves: the fighter's own, then the others' whole movesets (the select's order: the playable cast, the fighter left
// out; never Dural's)
std::vector<int> movesets(int f)
{
	std::vector<int> v{ -1 };
	for (int i = 0; i < ORDER_N; i++)
		if (ORDER[i] != f && looks::GAME.cast[ORDER[i]].moves) v.push_back(ORDER[i]);
	return v;
}
int moves_index(const looks::Look &l, int f)
{
	const std::vector<int> v = movesets(f);
	const auto it = std::find(v.begin(), v.end(), int(l.moves));
	return it == v.end() ? 0 : int(it - v.begin());
}
// (the picture's demonstration of a moveset, the fighter shown doing it from the round's start: a walk in, punches and
// a kick, a dash punch, a lunge; each fighter's own moves for those inputs)
using Steps = std::vector<Host::DemoStep>;
constexpr uint8_t F = 0x40, B = 0x80, D = 0x10, P = 1, K = 2;
const Steps MOVES_DEMO = { { 0, 20 }, { F, 26 }, { 0, 6 }, { P, 3 }, { 0, 5 }, { P, 3 }, { 0, 5 }, { P, 3 }, { 0, 5 }, { K, 3 }, { 0, 70 },
                           { F, 3 }, { 0, 3 }, { F, 3 }, { F | P, 3 }, { 0, 60 }, { D | F, 4 }, { D | F | P, 3 }, { 0, 60 },
                           { B, 3 }, { 0, 2 }, { F, 3 }, { F | P, 3 }, { 0, 80 }, { B, 40 } };

// The picture's camera round the fighter (customise_preview.h's camera()), VF4's: turned with the right stick, J and
// L or the mouse dragged over the picture, nearer and further with the triggers, I and K or the wheel (past the nearest,
// enlarged: the face, the hands), that close view moved up and down with the stick, U and M or a drag, back with R3 or Home
struct Cam
{
	float yaw = 135, dist = 2.8f, height = 0.5f;   // (height: the point of the picture at the box's middle, 0 its top, 1 its foot)
	void clamp()
	{
		yaw = std::fmod(std::fmod(yaw, 360.0f) + 360.0f, 360.0f);
		dist = std::clamp(dist, 0.6f, 4.2f);
		height = std::clamp(height, 0.0f, 1.0f);
	}
	bool operator!=(const Cam &o) const { return yaw != o.yaw || dist != o.dist || height != o.height; }
};
Cam cam, cam_sent{ -1, -1, -1 };
// Each fighter's eyes over their lowest model (their ankles: where look_preview measures a fighter's span from), in the
// Ready stance, in their own spans (the preview's unit: each fighter's parts' places' height), by fighter number:
// measured in the preview's own pictures (the rows of their eyes against the fighter's middle, MIDDLE over the ankles,
// from PICTURE_AT), then put right by the Head view's (each one's eyes against the line 0.40 down the box)
constexpr float EYES[looks::FIGHTERS] = { 0.761f, 0.716f, 0.693f, 0.750f, 0.767f, 0.687f, 0.756f, 0.750f, 0.903f, 0.739f, 0.739f, 0.835f, 0.700f };
float eyes_over_floor(int f) { return EYES[f >= 0 && f < looks::FIGHTERS ? f : 0]; }
float shown = 0.75f, seen = 0.75f, middle = 0.5f;   // (the host's: the parts of the picture's height the box and the window show; the fighter's middle in it)
// A view of fighter f, VF4's: enlarged z28 times what's seen from 2.8 (dist 2.8 / z28), the point `over` the ankles at
// `down` of the way down the box. The picture's made from PICTURE_AT, where that point's at v (the fighter's middle at
// `middle`; the picture's whole height SPAN_VIEW x the distance / seen spans), enlarged PICTURE_AT / dist; the point at
// the box's middle (the camera's height) is v less the way from the middle to `down`, in the picture shown
Cam view(float yaw, float z28, float over, float down)
{
	Cam c;
	c.yaw = yaw;
	c.dist = 2.8f / z28;
	const float z = std::max(1.0f, PICTURE_AT / c.dist);
	const float v = middle - (over - MIDDLE) * seen / (SPAN_VIEW * std::max(c.dist, PICTURE_AT));
	c.height = std::clamp(v - (down - 0.5f) * shown / z, 0.0f, 1.0f);
	return c;
}
// Each category's own view (VF4's table, CUSTOMIZE-SPEC.md's), the camera moved there quickly (eased, a quarter of a
// second) when the category or the fighter changes: the head close on the face, the eyes at the same place for every
// fighter; the upper body from the head; the lower body the legs and shoes, the floor at the same place; colors and the
// outfit the whole fighter. Each fighter fills the views alike: enlarged by G over their eyes' height, the head's by its
// square root (heads differ less than heights). Moves: the whole fighter from PICTURE_AT, nothing enlarged (the
// demonstration walks in, dashes and lunges). The player's own turning or zoom takes over till the next change; Home
// and R3 go back to the category's view
Cam framing(int c, int f)
{
	const float eyes = eyes_over_floor(f), g = 0.73f / eyes, gh = std::sqrt(g);
	switch (c) {
	case C_HEAD: return view(135, 1.93f * gh, eyes, 0.40f);
	case C_UPPER: return view(135, 1.81f * g, eyes, 0.17f);
	case C_LOWER: return view(115, 1.6f * g, 0, 0.90f);
	case C_MOVES: return view(135, 2.8f / PICTURE_AT, MIDDLE, 0.5f);
	default: return view(135, 1.0f * g, 0, 0.84f);   // (colors, the outfit)
	}
}
Cam cam_goal;
bool easing = false;
bool easing_reset = false;   // (the ease is Reset's, asked for: the player's held keys don't cancel it)
int cam_cat = -1, cam_fighter = -1;   // (the category and fighter whose view was last gone to)
float cam_shown = 0, cam_seen = 0, cam_middle = 0;  // (and the host's measures then: the box's size changed, the view's worked out again)
void ease_to(const Cam &g, bool reset = false) { cam_goal = g; easing = true; easing_reset = reset; }
void steered() { if (!easing_reset) easing = false; }   // (the player's own move)
SDL_FRect cam_box{};
bool dragging = false;
bool held_j = false, held_l = false, held_i = false, held_k = false, held_u = false, held_m = false;
bool held_a = false, held_d = false, held_w = false, held_s = false;   // (W/A/S/D: the same as I/J/K/L)

// Trying on: the tile under the cursor is shown on the fighter once the cursor has rested on it a moment (a sweep across
// the list starts nothing); A keeps it, leaving it goes back to the look kept
constexpr uint64_t SETTLE_NS = 150'000'000;
int hover = -1;
uint64_t hover_since = 0;
looks::Look sent{};
int sent_fighter = -1;
uint64_t cam_last = 0;
bool demo_on = false;

// The outfit a look's played in: its own, else the outfit it's made on (Book::made_outfit: the second for Player 2's
// looks, the first for any other profile's), which the match then plays it on whatever the side (Book::worn_by)
int outfit_played(const Host &h, const looks::Look &l)
{
	if (l.outfit >= 0) return l.outfit;
	return h.book.made_outfit(prof);
}

} // namespace (reopened below)

int fit_parts(const Host &h, int fighter, int outfit, looks::Look &l)
{
	if (!h.parts_refusal || (l.head < 0 && l.upper < 0 && l.lower < 0)) return 0;
	const int body = fighter + 13 * outfit;
	const int8_t hd = l.head, up = l.upper, lo = l.lower;
	const int8_t tries[7][3] = { { hd, up, lo }, { hd, up, -1 }, { hd, -1, lo }, { hd, -1, -1 }, { -1, up, lo }, { -1, up, -1 }, { -1, -1, lo } };
	auto had = [](int8_t a, int8_t b) { return a >= 0 && b < 0 ? 1 : 0; };
	for (const auto &t : tries)
		if (h.parts_refusal(body, t[0], t[1], t[2]).empty()) {
			l.head = t[0], l.upper = t[1], l.lower = t[2];
			return had(hd, l.head) + had(up, l.upper) + had(lo, l.lower);
		}
	l.head = l.upper = l.lower = -1;
	return had(hd, -1) + had(up, -1) + had(lo, -1);
}

int fit_book(const Host &h)
{
	int n = 0;
	for (int pr = 0; pr < looks::PROFILES; pr++)
		for (int f = 0; f < looks::FIGHTERS; f++)
			for (looks::Slot &s : h.book.profiles[size_t(pr)].slots[size_t(f)]) {
				const int k = fit_parts(h, f, s.look.outfit >= 0 ? s.look.outfit : h.book.made_outfit(pr), s.look);
				if (k) s.look = looks::normalise(f, s.look), n += k;
			}
	return n;
}

namespace {

void steer(float dt)
{
	float turn = 0, zoom = 0, rise = 0;
	if (held_j || held_a) turn -= 1;
	if (held_l || held_d) turn += 1;
	if (held_i || held_w) zoom -= 1;
	if (held_k || held_s) zoom += 1;
	if (held_u) rise += 1;
	if (held_m) rise -= 1;
	int n = 0;
	if (SDL_JoystickID *ids = SDL_GetGamepads(&n)) {
		for (int i = 0; i < n; i++)
			if (SDL_Gamepad *g = SDL_GetGamepadFromID(ids[i])) {
				auto axis = [g](SDL_GamepadAxis a) {
					const float v = SDL_GetGamepadAxis(g, a) / 32767.0f;
					return std::fabs(v) < 0.2f ? 0.0f : v;
				};
				turn += axis(SDL_GAMEPAD_AXIS_RIGHTX);
				rise -= axis(SDL_GAMEPAD_AXIS_RIGHTY);
				zoom += axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER) - axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
			}
		SDL_free(ids);
	}
	if (turn != 0 || zoom != 0 || rise != 0) steered();
	cam.yaw -= turn * 120 * dt;
	cam.dist += zoom * 1.6f * dt;
	cam.height -= rise * 0.45f * dt;
	cam.clamp();
}

} // namespace

void test_show(int f, int c)
{
	for (int i = 0; i < ORDER_N; i++) if (ORDER[i] == f) at = i;
	cat = std::clamp(c, 0, CATS - 1);
}

menu_page page(Host &h)
{
	prof = std::clamp(h.book.player[0], 0, looks::PROFILES - 1);
	auto profile = [&h]() -> looks::Profile & { return h.book.profiles[size_t(prof)]; };
	auto look = [profile]() -> looks::Look & { return profile().worn(fighter()); };
	auto slot = [profile]() -> looks::Slot & { looks::Profile &p = profile(); return p.slots[size_t(fighter())][p.active[size_t(fighter())]]; };
	auto exists = [](int c, int t) {
		if (c == C_COLOURS) return t >= 0 && t < TILES;
		return t >= 0 && t < list_size(c);
	};
	auto is_on = [look](int c, int t) {
		const looks::Look &l = look();
		switch (c) {
		case C_COLOURS: {
			const uint32_t v = colour_of(l, t / ROW);
			const int k = t % ROW;
			return k == 0 ? v == 0 : k == ROW - 1 ? v != 0 && chip_of(v, t / ROW) < 0 : v != 0 && chip_of(v, t / ROW) == k - 1;
		}
		case C_OUTFIT: return int(l.outfit) + 1 == t;
		case C_HEAD: case C_UPPER: case C_LOWER: return t == 0 ? part_of(l, c) < 0 : part_of(l, c) == head_costume(t);
		default: return false;
		}
	};
	// a look with one tile of a category on (the moves: turned, never tried on by resting; Custom: typed)
	auto with = [](looks::Look l, int c, int t) {
		switch (c) {
		case C_COLOURS: if (t % ROW < ROW - 1) colour_of(l, t / ROW) = t % ROW ? chips(t / ROW)[size_t(t % ROW - 1)] : 0; break;
		case C_OUTFIT: l.outfit = int8_t(t - 1); break;
		case C_HEAD: case C_UPPER: case C_LOWER: part_of(l, c) = int8_t(head_costume(t)); break;
		default: break;
		}
		return l;
	};
	// a part that doesn't go on this body (its outfit's: as picked the first) with the look's other parts: dimmed, its
	// reason in the bar
	auto guard_why = [&h, look, with](int c, int t) -> std::string {
		if (!is_part(c) || !h.parts_refusal || head_costume(t) < 0) return "";
		const looks::Look l = with(look(), c, t);
		const int body = fighter() + 13 * outfit_played(h, l);
		return refusal_text(h.parts_refusal(body, l.head, l.upper, l.lower));
	};
	// (shown as it's played: "as picked" is the select's own outfit for the player whose looks these are, the first for
	// player 1, the second for player 2 (the select gives player 2 the second unless Start's held): a look on Player 2's
	// looks showed the first outfit, and the match the second; another profile's as player 1's)
	auto send = [&h](const looks::Look &look) {
		looks::Look l = look;
		if (l.outfit < 0) l.outfit = int8_t(outfit_played(h, l));
		if (sent_fighter == fighter() && sent == l) return;
		sent = l, sent_fighter = fighter();
		if (h.show) h.show(fighter(), l);
	};
	// a look's parts as the match wears them: a part saved that won't go on this body with the others (an older
	// version's look, or the outfit changed under it) is taken off as the match's own fallback does (custom::donors_for:
	// the head kept first, then the upper body), so what's marked worn, what's dimmed, the preview and the match agree
	// (the owner: Taka-Arashi with another's chest and legs on the screen, worn by none in the match)
	auto fit = [&h](looks::Look l) { fit_parts(h, fighter(), outfit_played(h, l), l); return l; };
	auto show = [&h, look, send, fit] {
		hover = -1;
		if (const looks::Look f = looks::normalise(fighter(), fit(look())); f != look()) { look() = f; h.changed(); }
		send(look());
	};
	auto put_on = [&h, look, with, send, fit](int c, int t) {
		look() = looks::normalise(fighter(), fit(with(look(), c, t)));
		h.changed();
		send(look());
	};
	auto random = [&h, look, show, profile] {
		static std::mt19937 rng{ std::random_device{}() };
		looks::Look &l = look();
		const int f = fighter();
		const int lock = profile().random_lock;   // (Options: everything, the looks only, the moves only)
		if (lock != 1) {   // (the moves: the fighter's own a third of the time, else any other's)
			const std::vector<int> v = movesets(f);
			l.moves = int8_t(rng() % 3 == 0 ? -1 : v[1 + rng() % (v.size() - 1)]);
		}
		if (lock != 2) {   // (the looks: each the fighter's own a third of the time, else any of the chips, either outfit,
			// any head that goes on this body)
			l.outfit = int8_t(rng() % 3 == 0 ? -1 : int(rng() % 2));
			for (int k = 0; k < COLOURS; k++) colour_of(l, k) = rng() % 3 == 0 ? 0 : chips(k)[rng() % CHIPS];
			// (the head, the upper and the lower body: each the fighter's own a third of the time, else another's that goes on
			// this body with the parts chosen so far)
			l.head = l.upper = l.lower = -1;
			for (int c : { C_HEAD, C_UPPER, C_LOWER }) {
				if (rng() % 3 == 0 || !h.parts_refusal) continue;
				const int body = f + 13 * outfit_played(h, l);
				std::vector<int> fit;
				for (int t = 1; t < HEADS_N; t++) {
					if (head_costume(t) % 13 == f) continue;
					looks::Look k = l;
					part_of(k, c) = int8_t(head_costume(t));
					if (h.parts_refusal(body, k.head, k.upper, k.lower).empty()) fit.push_back(head_costume(t));
				}
				if (!fit.empty()) part_of(l, c) = int8_t(fit[rng() % fit.size()]);
			}
		}
		l = looks::normalise(f, l);
		h.changed();
		show();
	};
	auto slot_name = [profile](int i) {
		const std::string &n = profile().slots[size_t(fighter())][size_t(i)].name;
		return n.empty() ? tr::fill(tr::CU_LOOK_N, { { "n", std::to_string(i + 1) } }) : n;
	};
	// the look options: renamed (typed), copied into the next empty look, cleared, its share code copied, one pasted
	auto rename_look = [&h, slot] {
		h.menu.push(online_menu::text_page(h.menu, tr::CU_NAME_LOOK, tr::CU_NAME_SUB, slot().name, looks::MAX_NAME,
		                                   [&h, slot](const std::string &t, std::string &) { slot().name = t; h.changed(); return true; }));
	};
	auto rename_profile = [&h, profile] {
		h.menu.push(online_menu::text_page(h.menu, tr::CU_NAME_PROFILE, tr::CU_NAME_SUB, profile().name, looks::MAX_NAME,
		                                   [&h, profile](const std::string &t, std::string &problem) {
			                                   if (t.empty()) { problem = tr::NAME_NEEDS; return false; }
			                                   profile().name = t;
			                                   h.changed();
			                                   return true;
		                                   }));
	};
	auto copy_next = [&h, profile, show] {
		looks::Profile &p = profile();
		auto &slots = p.slots[size_t(fighter())];
		const int from = p.active[size_t(fighter())];
		for (int k = 1; k < looks::SLOTS; k++) {
			const int to = (from + k) % looks::SLOTS;
			if (!(slots[size_t(to)] == looks::Slot{})) continue;
			slots[size_t(to)] = slots[size_t(from)];
			p.active[size_t(fighter())] = uint8_t(to);
			h.changed();
			show();
			h.menu.toast(tr::fill(tr::CU_COPIED_TO, { { "n", std::to_string(to + 1) } }), 2);
			return;
		}
		h.menu.toast(tr::CU_LOOKS_FULL, 2);
	};
	auto clear_look = [&h, slot, show] { slot() = looks::Slot{}; h.changed(); show(); };
	auto share = [&h, look] {
		const std::string code = looks::share_code(fighter(), look());
		clip_set(code);
		h.menu.toast(tr::fill(tr::CU_CODE_COPIED, { { "code", code } }), 4);
	};
	auto paste = [&h, profile, show] {
		int f = -1;
		looks::Look l;
		if (!looks::read_code(clip_get(), f, l)) { h.menu.toast(tr::CU_CODE_BAD, 3); return; }
		for (int i = 0; i < ORDER_N; i++) if (ORDER[i] == f) at = i;
		// (a code from a build that took parts this one refuses: those left out, and said)
		const int out = fit_parts(h, f, outfit_played(h, l), l);
		profile().worn(f) = looks::normalise(f, l);
		h.changed();
		show();
		if (out) h.menu.toast(tr::fill(tr::CU_CODE_PASTED_LEFT_OUT, { { "fighter", NAMES[f] }, { "n", std::to_string(out) } }), 5);
		else h.menu.toast(tr::fill(tr::CU_CODE_PASTED, { { "fighter", NAMES[f] } }), 3);
	};
	// (online: one look a side, the profile's online fighter's; shown, stepped through those wearing one, Enter this one's)
	auto online = [&h, profile](int d) {
		looks::Profile &p = profile();
		if (d == 0) { if (!p.worn(fighter()).made()) { p.online = fighter(); h.changed(); } return; }
		int f = p.online_fighter();
		for (int k = 0; k < looks::FIGHTERS; k++) {
			f = wrap(f + d, looks::FIGHTERS);
			if (!p.worn(f).made()) { p.online = f; h.changed(); return; }
		}
	};
	auto options = [&h, rename_look, copy_next, clear_look, share, paste, online, profile] {
		menu_page o{ tr::CU_OPTIONS, "", {} };
		auto then = [&h](std::function<void()> f) { return [&h, f] { h.menu.pop(); f(); }; };
		const tr::text LOCK[3] = { tr::CU_LOCK_ALL, tr::CU_LOCK_LOOKS, tr::CU_LOCK_MOVES };
		o.items.push_back({ tr::CU_RANDOM_LOCK, tr::CU_RANDOM_LOCK_HELP, [profile, LOCK] { return std::string(LOCK[std::min<int>(profile().random_lock, 2)]); },
		                    [&h, profile](int d) { profile().random_lock = uint8_t(wrap(profile().random_lock + d, 3)); h.changed(); },
		                    [&h, profile] { profile().random_lock = uint8_t(wrap(profile().random_lock + 1, 3)); h.changed(); } });
		o.items.push_back({ tr::CU_ONLINE, tr::CU_ONLINE_HELP,
		                    [profile] { const int f = profile().online_fighter(); return f < 0 ? std::string(tr::CU_ONLINE_NONE) : std::string(NAMES[f]); },
		                    [online](int d) { online(d); }, [online] { online(0); } });
		o.items.push_back({ tr::CU_RENAME, tr::CU_RENAME_HELP, {}, {}, then(rename_look) });
		o.items.push_back({ tr::CU_COPY_NEXT, tr::CU_COPY_HELP, {}, {}, then(copy_next) });
		o.items.push_back({ tr::CU_SHARE, tr::CU_SHARE_HELP, {}, {}, then(share) });
		o.items.push_back({ tr::CU_PASTE, tr::CU_PASTE_HELP, {}, {}, then(paste) });
		o.items.push_back({ tr::CU_CLEAR, tr::CU_CLEAR_HELP, {}, {}, then(clear_look) });
		o.items.push_back({ tr::BACK, tr::BACK_HELP, {}, {}, [&h] { h.menu.pop(); } });
		h.menu.push(o);
	};
	// Custom on a colour's row: a colour of the player's own, typed as hex (begun from the one set)
	auto custom = [&h, look, send](int k) {
		std::string from;
		if (const uint32_t c = colour_of(look(), k); c && chip_of(c, k) < 0) from = hex6(c);   // (none of one's own yet: empty, VF4's)
		h.menu.push(online_menu::hex_page(h.menu, tr::CU_CUSTOM_TITLE, tr::CU_CUSTOM_SUB, from,
		                                  [&h, look, send, k](const std::string &t, std::string &problem) {
			                                  if (t.size() != 6) { problem = tr::CU_HEX_SIX; return false; }
			                                  colour_of(look(), k) = fighter_look::rgb15(uint32_t(strtoul(t.c_str(), nullptr, 16) & 0xFFFFFF));
			                                  look() = looks::normalise(fighter(), look());
			                                  h.changed();
			                                  send(look());
			                                  return true;
		                                  }));
	};
	auto step_stage = [&h](int d) {
		if (h.stages.empty()) return;
		const auto it = std::find(h.stages.begin(), h.stages.end(), h.stage);
		const int i = it == h.stages.end() ? 0 : int(it - h.stages.begin());
		h.stage = h.stages[size_t(wrap(i + d, int(h.stages.size())))];
		if (h.stage_changed) h.stage_changed(h.stage);
		h.menu.refresh();
	};
	auto step_fighter = [&h, show](int d) {
		at = wrap(at + d, ORDER_N);
		show();
		h.menu.refresh();
	};
	// X / Delete on a tile: its place back to the fighter's own (the colour's row as made, the outfit, the moves)
	auto remove = [&h, put_on, look, send](int t) {
		if (cat == C_COLOURS) put_on(cat, t / ROW * ROW);
		else if (cat == C_OUTFIT || is_part(cat)) put_on(cat, 0);
		else { look().moves = -1; h.changed(); send(look()); }
	};
	// The moves turned (Left / Right; A a step on): the fighter's own, then another's whole moveset
	auto moves_turn = [&h, look, send](int d) {
		looks::Look &l = look();
		const std::vector<int> v = movesets(fighter());
		l.moves = int8_t(v[size_t(wrap(moves_index(l, fighter()) + (d ? d : 1), int(v.size())))]);
		l = looks::normalise(fighter(), l);
		h.changed();
		send(l);   // (not show(): the cursor stays on the row, so its demonstration goes on, from the start, with these moves)
	};

	menu_page p{ tr::G_CUSTOMISE, "", {} };
	p.items.resize(COUNT);
	for (int c = 0; c < CATS; c++) p.items[CAT + c].activate = [&h, c] { cat = c; h.menu.refresh(); };
	p.items[PREV].activate = [step_fighter] { step_fighter(-1); };
	p.items[NEXT].activate = [step_fighter] { step_fighter(+1); };
	p.items[PROFILE].change = [&h, show](int d) { prof = wrap(prof + d, looks::PROFILES); show(); h.menu.refresh(); };
	p.items[PROFILE].activate = rename_profile;
	for (int k = 0; k < looks::SLOTS; k++)
		p.items[SLOT + k].activate = [&h, profile, show, k] {
			profile().active[size_t(fighter())] = uint8_t(k);
			h.changed();
			show();
			h.menu.refresh();
		};
	p.items[OPTIONS].activate = options;
	p.items[STAGE].change = [step_stage](int d) { step_stage(d); };
	p.items[STAGE].activate = [step_stage] { step_stage(+1); };
	for (int t = 0; t < TILES; t++) {
		p.items[TILE + t].activate = [&h, put_on, custom, guard_why, t] {
			if (const std::string why = guard_why(cat, t); !why.empty()) { h.menu.toast(why, 2); return; }
			if (cat == C_COLOURS && t % ROW == ROW - 1) { custom(t / ROW); return; }
			put_on(cat, t);
			h.menu.refresh();
		};
		p.items[TILE + t].clear = [&h, remove, t] { remove(t); h.menu.refresh(); };
	}
	// the moves' row: Left / Right (and its arrows clicked) turn it, A or a click on it a step on, X / Delete back to the
	// fighter's own (a choice of its own: it was the panel's first tile, whose arrows a click couldn't tell apart)
	p.items[MOVESET].change = [&h, moves_turn](int d) { moves_turn(d); h.menu.refresh(); };
	p.items[MOVESET].activate = [&h, moves_turn] { moves_turn(+1); h.menu.refresh(); };
	p.items[MOVESET].clear = [&h, remove] { remove(0); h.menu.refresh(); };
	p.start = CAT + cat;
	// the panel follows the category selected; from the list, Left comes back to the category shown (not the nearest)
	p.on_select = [&h](int i) {
		static int last = -1;
		const int was = last;
		last = i;
		hover = i >= TILE && i < TILE + TILES ? i - TILE : -1;
		hover_since = h.now ? h.now() : SDL_GetTicksNS();
		if (i >= CAT && i < CAT + CATS && i - CAT != cat) {
			if ((was >= TILE && was < TILE + TILES) || was == MOVESET) { h.menu.select_row(CAT + cat); return; }
			cat = i - CAT;
		}
		h.menu.refresh();
	};
	p.on_event = [&h, random, step_fighter, step_stage, remove, exists, share, paste, profile, moves_turn, look](const SDL_Event &e) {
		{
			const int sel = h.menu.selected();
			const bool on_cat = sel >= CAT && sel < CAT + CATS;
			int across = 0;
			if (e.type == SDL_EVENT_KEY_DOWN && (e.key.key == SDLK_LEFT || e.key.key == SDLK_RIGHT)) across = e.key.key == SDLK_LEFT ? -1 : 1;
			if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && (e.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_LEFT || e.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_RIGHT))
				across = e.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_LEFT ? -1 : 1;
			// (the moves' row: Left / Right turn it; Left at its own, back to the categories. Left always turned it: a key or
			// pad never left the row again but by Esc, each try another moveset put on)
			if (cat == C_MOVES && across && sel == MOVESET) {
				if (across < 0 && moves_index(look(), fighter()) == 0) { h.menu.select_row(CAT + cat); return true; }
				moves_turn(across);
				h.menu.refresh();
				return true;
			}
			// from a category, Right goes into its panel and Left stays
			if (on_cat && across) {
				if (across > 0 && cat == C_MOVES) h.menu.select_row(MOVESET);
				else if (across > 0 && exists(cat, 0)) h.menu.select_row(TILE);
				return true;
			}
			int along = 0;
			if (e.type == SDL_EVENT_KEY_DOWN && (e.key.key == SDLK_UP || e.key.key == SDLK_DOWN)) along = e.key.key == SDLK_UP ? -1 : 1;
			if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && (e.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_UP || e.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_DOWN))
				along = e.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_UP ? -1 : 1;
			// (Left from the panel's first column: back to the category shown, not the nearest thing that way)
			if (across < 0 && sel >= TILE && sel < TILE + TILES) {
				const int t = sel - TILE;
				const bool first = cat == C_COLOURS ? t % ROW == 0 || t % ROW == 11 : true;
				if (first) { h.menu.select_row(CAT + cat); return true; }
			}
			// (the moves: one row, Up and Down stay)
			if (cat == C_MOVES && along && sel == MOVESET) return true;
			// (the looks' row: Up to the profile above it, and Down from the profile back to the look worn)
			if (along < 0 && sel >= SLOT && sel <= OPTIONS) { h.menu.select_row(PROFILE); return true; }
			if (along > 0 && sel == PROFILE) { h.menu.select_row(SLOT + profile().active[size_t(fighter())]); return true; }
			if (on_cat && along) {
				const int next = sel - CAT + along;
				if (next >= 0 && next < CATS) h.menu.select_row(CAT + next);
				else if (next < 0) h.menu.select_row(SLOT + profile().active[size_t(fighter())]);
				return true;
			}
		}
		auto in_box = [&h](float x, float y) {
			SDL_Window *w = h.menu.window();
			int ww = 0, wh = 0, pw = 0, ph = 0;
			if (!w || !SDL_GetWindowSize(w, &ww, &wh) || !SDL_GetWindowSizeInPixels(w, &pw, &ph) || ww <= 0) return false;
			const float sx = x * pw / ww, sy = y * ph / wh;
			return sx >= cam_box.x && sx < cam_box.x + cam_box.w && sy >= cam_box.y && sy < cam_box.y + cam_box.h;
		};
		switch (e.type) {
		case SDL_EVENT_MOUSE_BUTTON_DOWN:
			// (not on a row over the picture, the stage's: a click there is the row's)
			if (e.button.button == SDL_BUTTON_LEFT && in_box(e.button.x, e.button.y) && !h.menu.over_row()) { dragging = true; return true; }
			break;
		case SDL_EVENT_MOUSE_BUTTON_UP:
			if (dragging) { dragging = false; return true; }
			break;
		case SDL_EVENT_MOUSE_MOTION:
			if (dragging) {
				steered();
				cam.yaw -= e.motion.xrel * 0.4f;
				cam.height -= e.motion.yrel * 0.003f;   // (dragged up: the picture goes up with the hand)
				cam.clamp();
				return true;
			}
			break;
		case SDL_EVENT_MOUSE_WHEEL: {
			float mx = 0, my = 0;
			SDL_GetMouseState(&mx, &my);
			if (in_box(mx, my)) { steered(); cam.dist -= e.wheel.y * 0.25f; cam.clamp(); return true; }
			break;
		}
		case SDL_EVENT_KEY_DOWN: case SDL_EVENT_KEY_UP: {
			// (W/A/S/D as VF4's: A and D turn as J and L, W and S zoom as I and K; each its own flag, so letting go of
			// one of a pair still held by the other key keeps the camera moving)
			const SDL_Scancode sc = e.key.scancode;
			bool *k = sc == SDL_SCANCODE_J ? &held_j : sc == SDL_SCANCODE_L ? &held_l
			        : sc == SDL_SCANCODE_I ? &held_i : sc == SDL_SCANCODE_K ? &held_k
			        : sc == SDL_SCANCODE_U ? &held_u : sc == SDL_SCANCODE_M ? &held_m
			        : sc == SDL_SCANCODE_A ? &held_a : sc == SDL_SCANCODE_D ? &held_d
			        : sc == SDL_SCANCODE_W ? &held_w : sc == SDL_SCANCODE_S ? &held_s : nullptr;
			if (k) { *k = e.type == SDL_EVENT_KEY_DOWN; return true; }
			break;
		}
		case SDL_EVENT_WINDOW_FOCUS_LOST:   // (a key let go in another window never comes here: none held now)
			held_j = held_l = held_i = held_k = held_u = held_m = held_a = held_d = held_w = held_s = false;
			dragging = false;
			return false;
		default: break;
		}
		if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
			switch (e.gbutton.button) {
			case SDL_GAMEPAD_BUTTON_RIGHT_STICK: ease_to(framing(cat, fighter()), true); return true;
			case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: step_fighter(-1); return true;
			case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: step_fighter(+1); return true;
			case SDL_GAMEPAD_BUTTON_BACK: step_stage(+1); return true;
			case SDL_GAMEPAD_BUTTON_NORTH: random(); h.menu.refresh(); return true;
			case SDL_GAMEPAD_BUTTON_WEST:
				if (const int sel = h.menu.selected(); (sel >= TILE && sel < TILE + TILES) || sel == MOVESET) { remove(sel == MOVESET ? 0 : sel - TILE); h.menu.refresh(); }
				return true;
			default: return false;
			}
		}
		if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
			switch (e.key.key) {
			case SDLK_Q: case SDLK_PAGEUP: step_fighter(-1); return true;
			case SDLK_E: case SDLK_PAGEDOWN: step_fighter(+1); return true;
			case SDLK_R: random(); h.menu.refresh(); return true;
			case SDLK_C: if (e.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) { share(); return true; } return false;
			case SDLK_V: if (e.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) { paste(); h.menu.refresh(); return true; } return false;
			case SDLK_DELETE:
				if (const int sel = h.menu.selected(); (sel >= TILE && sel < TILE + TILES) || sel == MOVESET) { remove(sel == MOVESET ? 0 : sel - TILE); h.menu.refresh(); return true; }
				return false;
			case SDLK_HOME: ease_to(framing(cat, fighter()), true); return true;
			case SDLK_TAB: step_stage(e.key.mod & SDL_KMOD_SHIFT ? -1 : +1); return true;
			default: return false;
			}
		}
		return false;
	};
	p.picture = [&h, look, with, send, exists, guard_why](SDL_Renderer *r, const SDL_FRect &box) {
		const uint64_t now = h.now ? h.now() : SDL_GetTicksNS();
		// what's tried on, once the cursor has rested (else the kept look, after the same rest)
		if (now - hover_since >= SETTLE_NS) {
			send(hover >= 0 && exists(cat, hover) && cat != C_MOVES && guard_why(cat, hover).empty() ? with(look(), cat, hover) : look());
			// (the moves' row: the moveset shown by the fighter, over and over)
			const bool demo = cat == C_MOVES && h.menu.selected() == MOVESET;
			if (demo != demo_on && h.demo) { h.demo(demo ? MOVES_DEMO : Steps{}); demo_on = demo; }
		}
		const float dt = cam_last && now > cam_last ? std::min(0.1f, float(now - cam_last) / 1e9f) : 0;
		if (h.shown) shown = h.shown();
		if (h.seen) seen = h.seen();
		if (h.middle) middle = h.middle();
		// (a new category or fighter: its view; the box's measures changed while at a view (or on the way): worked out again)
		if (cat != cam_cat || fighter() != cam_fighter ||
		    ((std::fabs(shown - cam_shown) > 0.005f || std::fabs(seen - cam_seen) > 0.005f || std::fabs(middle - cam_middle) > 0.005f) && (easing || !(cam != cam_goal)))) {
			cam_cat = cat, cam_fighter = fighter(), cam_shown = shown, cam_seen = seen, cam_middle = middle;
			ease_to(framing(cat, cam_fighter));
		}
		if (dt > 0) steer(dt);
		if (easing && dt > 0) {   // (most of the way in 0.25 s: 1 - e^-12t; the yaw the short way round)
			const float k = 1 - std::exp(-12 * dt);
			const float turn = std::fmod(std::fmod(cam_goal.yaw - cam.yaw, 360.0f) + 540.0f, 360.0f) - 180;
			cam.yaw += turn * k;
			cam.dist += (cam_goal.dist - cam.dist) * k;
			cam.height += (cam_goal.height - cam.height) * k;
			if (std::fabs(turn) < 0.2f && std::fabs(cam_goal.dist - cam.dist) < 0.002f && std::fabs(cam_goal.height - cam.height) < 0.002f)
				cam = cam_goal, easing = easing_reset = false;
			cam.clamp();
		}
		cam_last = now;
		cam_box = box;
		if (cam != cam_sent && h.camera) { h.camera(cam.yaw, cam.dist, cam.height); cam_sent = cam; }
		if (h.picture) h.picture(r, box);
	};

	p.screen = [&h, look, exists, is_on, profile, slot_name, guard_why](int sel, bool pad) {
		const int f = fighter();
		std::string r = "<div class=\"cu\">";
		const int pic = h.status ? h.status() : 3;
		r += "<div class=\"cu-pic\" id=\"picture\">";
		if (pic == 0 || pic == 3) r += "<div class=\"cu-wait\">" + E(pic == 3 ? std::string(tr::CU_NO_PREVIEW) : std::string(tr::CU_GETTING_READY)) + "</div>";
		r += "</div>";
		r += "<div class=\"cu-fade\"></div>";
		if (!h.stages.empty()) {
			const auto it = std::find(h.stages.begin(), h.stages.end(), h.stage);
			r += "<div class=\"cu-stage\"><div class=\"key\">" + std::string(pad ? "View" : "Tab") + "</div><div class=\"cu-label\">" + E(tr::CU_STAGE) + "</div>";
			r += "<div " + menu_row(STAGE, sel, "cu-tab stage") + "><span class=\"tri back\"></span>" + E(h.stage_name ? h.stage_name(it == h.stages.end() ? -1 : h.stage) : std::string(tr::CU_STAGE)) + "<span class=\"tri\"></span></div></div>";
		}
		r += "<div class=\"cu-shade\"></div><div class=\"cu-shade low\"></div>";
		r += "<div class=\"cu-camhints\">" + (pad ? hint("RS", tr::HINT_ROTATE) + hint("LT/RT", tr::HINT_ZOOM) + hint("R3", tr::HINT_RESET)
		                                       : hint("A/D", tr::HINT_ROTATE) + hint("W/S", tr::HINT_ZOOM) + hint("U/M", tr::HINT_PAN) + hint("Home", tr::HINT_RESET)) + "</div>";
		r += "<div class=\"cu-title\">" + E(tr::G_CUSTOMISE) + "</div>";
		// the fighter: LB, an arrow, the name, an arrow, RB
		r += "<div class=\"cu-fighter\">";
		r += "<div class=\"key\">" + std::string(pad ? "LB" : "Q") + "</div>";
		r += "<div " + menu_row(PREV, sel, "cu-arrow back") + "></div>";
		r += "<div class=\"cu-name\">" + E(NAMES[f]) + "</div>";
		r += "<div " + menu_row(NEXT, sel, "cu-arrow") + "></div>";
		r += "<div class=\"key\">" + std::string(pad ? "RB" : "E") + "</div>";
		r += "</div>";
		r += "<div class=\"cu-prof\"><div class=\"cu-label\">" + E(tr::CU_PROFILE) + "</div>";
		r += "<div " + menu_row(PROFILE, sel, "cu-tab prof") + "><span class=\"tri back\"></span>" + E(profile().name) + "<span class=\"tri\"></span></div></div>";
		r += "<div class=\"cu-slots\"><div class=\"cu-label\">" + E(tr::CU_LOOK) + "</div>";
		const int act = profile().active[size_t(f)];
		for (int k = 0; k < looks::SLOTS; k++) {
			const bool used = !(profile().slots[size_t(f)][size_t(k)] == looks::Slot{});
			r += "<div " + menu_row(SLOT + k, sel, "cu-slot" + std::string(k == act ? " on" : "") + (used ? " used" : "")) + ">" + std::to_string(k + 1) + "</div>";
		}
		r += "<div " + menu_row(OPTIONS, sel, "cu-tab opts") + ">" + E(tr::CU_OPTIONS) + "</div>";
		r += "<div class=\"cu-slotname\">" + E(slot_name(act)) + "</div></div>";
		// the categories, each with how many it has
		const looks::Look &l = look();
		r += "<div class=\"cu-cats\">";
		for (int c = 0; c < CATS; c++) {
			const std::string n = c == C_COLOURS ? std::to_string(COLOURS) : c == C_OUTFIT ? "2" : is_part(c) ? std::to_string(HEADS_N - 1)
			                    : std::to_string(int(movesets(f).size()) - 1);
			r += "<div " + menu_row(CAT + c, sel, "cu-cat" + std::string(c == cat ? " on" : "")) + "><div class=\"cu-catname\">" + E(CAT_NAME[c]) +
			     "</div><div class=\"cu-count\">" + n + "</div></div>";
		}
		r += "</div>";
		// the panel: the category's name, then its list, chips or moves
		r += "<div class=\"cu-panel\"><div class=\"cu-head\"><div class=\"cu-headname\">" + E(CAT_NAME[cat]) + "</div>";
		if (cat == C_MOVES)   // (the moveset: Left / Right)
			r += "<div class=\"cu-headtabs\"><div " + menu_row(MOVESET, sel, "cu-tab mvval preset") + "><span class=\"tri back\"></span>" +
			     E(l.moves < 0 ? tr::fill(tr::CU_MV_OWN_OF, { { "fighter", SHORT[f] } }) : possessive(l.moves)) + "<span class=\"tri\"></span></div></div>";
		else r += "<div class=\"cu-headcount\">" + (cat == C_COLOURS ? std::to_string(COLOURS) : is_part(cat) ? std::to_string(HEADS_N - 1) : std::string("2")) + "</div>";
		r += "</div>";
		if (cat == C_MOVES) {
			// what the moves bring, and what stays the body's, in words
			const int mv = l.moves < 0 ? f : l.moves;
			r += "<div class=\"cu-mv\"><div class=\"cu-mvhead\">" + E(tr::fill(tr::CU_MV_FROM, { { "fighter", SHORT[mv] } })) + "</div>";
			for (tr::text t : { tr::CU_MV_GIVES_1, tr::CU_MV_GIVES_2, tr::CU_MV_GIVES_3 })
				r += "<div class=\"cu-mrow" + std::string(l.moves >= 0 ? " set" : "") + "\"><div class=\"cu-mrname wide\">" + E(t) + "</div></div>";
			r += "<div class=\"cu-mvhead gap\">" + E(tr::fill(tr::CU_MV_STAYS, { { "fighter", SHORT[f] } })) + "</div>";
			for (tr::text t : { tr::CU_MV_STAYS_1, tr::CU_MV_STAYS_2 })
				r += "<div class=\"cu-mrow\"><div class=\"cu-mrname wide\">" + E(t) + "</div></div>";
			r += "</div>";
		}
		else if (cat == C_OUTFIT) {
			const tr::text NAME[OUTFITS] = { tr::CU_OUTFIT_OWN, tr::CU_TYPE_A, tr::CU_TYPE_B };
			r += "<div class=\"cu-list\">";
			for (int t = 0; t < OUTFITS; t++) {
				r += "<div " + menu_row(TILE + t, sel, "cu-item" + std::string(is_on(cat, t) ? " on" : "")) + " style=\"left: 0dp; top: " + std::to_string(t * 36) +
				     "dp; height: 33dp; line-height: 33dp; width: 372dp;\">";
				r += "<div class=\"cu-inum\">" + (t == 0 ? std::string("–") : two(t)) + "</div><div class=\"cu-iname\">" + E(NAME[t]) + "</div>";
				if (is_on(cat, t)) r += "<div class=\"cu-ion\">" + E(tr::CU_ON) + "</div>";
				r += "</div>";
			}
			r += "</div>";
		}
		else if (is_part(cat)) {
			// two columns (down the first, then the second): "03  Lau", the first row the fighter's own; a head that
			// doesn't go on this body dimmed (13 rows of 23 dp: the list's 300, its last row clear of the info bar's line)
			const int rows = (HEADS_N + 1) / 2, rh = 23, cw = 188;
			r += "<div class=\"cu-list tight\">";
			for (int t = 0; t < HEADS_N; t++) {
				const int col = t / rows, rw = t % rows;
				const bool lk = !guard_why(cat, t).empty();
				r += "<div " + menu_row(TILE + t, sel, "cu-item" + std::string(is_on(cat, t) ? " on" : "") + (lk ? " locked" : "")) + " style=\"left: " + std::to_string(col * cw) +
				     "dp; top: " + std::to_string(rw * rh) + "dp; height: " + std::to_string(rh - 3) + "dp; line-height: " + std::to_string(rh - 3) + "dp;\">";
				r += "<div class=\"cu-inum\">" + (t == 0 ? std::string("–") : two(t)) + "</div><div class=\"cu-iname\">" + E(head_name(t)) + "</div>";
				if (is_on(cat, t)) r += "<div class=\"cu-ion\">" + E(tr::CU_ON) + "</div>";
				r += "</div>";
			}
			r += "</div>";
		}
		else {
			// rows of chips: a label, then the dash (as made), the 16 chips in their colours, then Custom ("#"), on its
			// colour once one's set
			for (int k = 0; k < COLOURS; k++) {
				r += "<div class=\"cu-chiprow many\"><div class=\"cu-chiplabel\"><div class=\"cu-chipname\">" + E(ROW_NAME[k]) + "</div></div><div class=\"cu-chips\">";
				for (int v = 0; v < ROW - 1; v++) {
					const int t = ROW * k + v;
					r += "<div " + menu_row(TILE + t, sel, "cu-chip" + std::string(is_on(cat, t) ? " on" : "") + (v ? " sw" : "")) + ">";
					if (v) r += "<div class=\"cu-swatch\" style=\"background-color: #" + hex6(chips(k)[size_t(v - 1)]) + ";\"></div>";
					r += "<div class=\"cu-chipnum" + std::string(v == 0 ? " cu-asmade" : "") + "\">" + (v == 0 ? std::string("–") : std::to_string(v)) + "</div></div>";
				}
				const int t = ROW * k + ROW - 1;
				const uint32_t own = is_on(cat, t) ? colour_of(l, k) : 0;
				r += "<div " + menu_row(TILE + t, sel, "cu-chip cu-custom" + std::string(is_on(cat, t) ? " on" : "") + (own ? " sw" : "")) + ">";
				if (own) r += "<div class=\"cu-swatch\" style=\"background-color: #" + hex6(own) + ";\"></div>";
				r += "<div class=\"cu-chipnum\">#</div></div>";
				r += "</div></div>";
			}
		}
		r += "</div>";
		// the bar under it: what's selected, and where it is in its row
		std::string what, where;
		if (cat == C_MOVES && sel == MOVESET) {
			what = E(tr::CU_MOVES) + " · " + E(l.moves < 0 ? tr::fill(tr::CU_MV_OWN_OF, { { "fighter", SHORT[f] } }) : possessive(l.moves)) +
			       " <span class=\"cu-trying\">" + E(tr::CU_MV_SHOWN) + "</span>";
			where = std::to_string(moves_index(l, f) + 1) + " / " + std::to_string(movesets(f).size());
		}
		else if (sel >= TILE && sel < TILE + TILES && exists(cat, sel - TILE)) {
			const int t = sel - TILE;
			bool locked = false;
			if (cat == C_OUTFIT) {
				const tr::text NAME[OUTFITS] = { tr::CU_OUTFIT_OWN, tr::CU_TYPE_A, tr::CU_TYPE_B };
				what = E(tr::CU_OUTFIT) + " · " + E(NAME[t]);
				where = std::to_string(t) + " / 2";
			}
			else if (is_part(cat)) {
				what = E(CAT_NAME[cat]) + " · " + E(head_name(t));
				where = std::to_string(t) + " / " + std::to_string(HEADS_N - 1);
				if (const std::string why = guard_why(cat, t); !why.empty()) {
					what += " <span class=\"cu-guard\">· " + E(why) + "</span>";
					locked = true;
				}
			}
			else {
				const bool own = t % ROW == ROW - 1;
				what = E(ROW_NAME[t / ROW]) + " · " + (own ? E(tr::CU_CUSTOM) : t % ROW ? std::to_string(t % ROW) : E(tr::CU_AS_MADE));
				const uint32_t c = colour_of(l, t / ROW);
				where = own ? (c && chip_of(c, t / ROW) < 0 ? "#" + hex6(c) : std::string()) : std::to_string(t % ROW) + " / " + std::to_string(CHIPS);
			}
			if (is_on(cat, t)) what += " <span class=\"cu-onword\">" + E(tr::CU_ON) + "</span>";
			else if (!locked) what += " <span class=\"cu-trying\">" + E(tr::CU_TRYING) + "</span>";
		}
		else if (sel == STAGE && !h.stages.empty()) {
			const auto it = std::find(h.stages.begin(), h.stages.end(), h.stage);
			what = E(tr::CU_STAGE) + " · " + E(h.stage_name ? h.stage_name(h.stage) : std::string());
			where = std::to_string(it == h.stages.end() ? 1 : int(it - h.stages.begin()) + 1) + " / " + std::to_string(h.stages.size());
		}
		else if (sel == PROFILE)
			what = E(tr::CU_PROFILE) + " · " + E(profile().name), where = std::to_string(prof + 1) + " / " + std::to_string(looks::PROFILES);
		else if (sel >= SLOT && sel < OPTIONS)
			what = E(NAMES[f]) + " · " + E(slot_name(sel - SLOT)), where = std::to_string(sel - SLOT + 1) + " / " + std::to_string(looks::SLOTS);
		else if (sel == OPTIONS)
			what = E(NAMES[f]) + " · " + E(slot_name(profile().active[size_t(f)])) + " · " + E(tr::CU_OPTIONS);
		else if (sel >= CAT && sel < CAT + CATS) {
			// (a category: what of it is worn, counted as its column counts: the part worn out of the 24 costumes, the
			// colour rows changed out of 3, the outfit out of 2, the moves' fighter out of the others)
			const int c = sel - CAT;
			what = E(CAT_NAME[c]);
			auto of = [](int n, int all) { return std::to_string(n) + " / " + std::to_string(all); };
			if (is_part(c)) {
				int t = 0;
				for (int k = 0; k < HEADS_N; k++) if (is_on(c, k)) { t = k; break; }
				what += " · " + (t == 0 ? E(head_name(t)) : two(t) + "  " + E(head_name(t))) + " <span class=\"cu-onword\">" + E(tr::CU_ON) + "</span>";
				where = of(t, HEADS_N - 1);
			} else if (c == C_COLOURS) {
				int set = 0;
				for (int k = 0; k < COLOURS; k++) set += colour_of(l, k) != 0;
				where = of(set, COLOURS);
			} else if (c == C_OUTFIT) {
				const tr::text NAME[OUTFITS] = { tr::CU_OUTFIT_OWN, tr::CU_TYPE_A, tr::CU_TYPE_B };
				const int t = int(l.outfit) + 1;
				what += " · " + E(NAME[std::clamp(t, 0, OUTFITS - 1)]);
				where = of(t, OUTFITS - 1);
			} else {
				what += " · " + E(l.moves < 0 ? tr::fill(tr::CU_MV_OWN_OF, { { "fighter", SHORT[f] } }) : possessive(l.moves));
				where = of(moves_index(l, f), int(movesets(f).size()) - 1);
			}
		}
		else {
			what = E(NAMES[f]);
			const int set = (l.clothes != 0) + (l.skin != 0) + (l.hair != 0) + (l.outfit >= 0) + (l.moves >= 0);
			where = std::to_string(set) + " / 5";
		}
		r += "<div class=\"cu-info\"><div class=\"cu-what\">" + what + "</div><div class=\"cu-where\">" + where + "</div></div>";
		const tr::text help = sel == PROFILE ? tr::CU_HELP_PROFILE
		                      : sel == STAGE ? tr::CU_HELP_STAGE
		                      : sel >= SLOT && sel < OPTIONS ? tr::CU_HELP_SLOT
		                      : sel == OPTIONS ? tr::CU_HELP_OPTIONS
		                      : cat == C_COLOURS ? (sel >= TILE && sel < TILE + TILES && (sel - TILE) % ROW == ROW - 1 ? tr::CU_HELP_CUSTOM : tr::CU_HELP_COLOUR)
		                      : cat == C_OUTFIT ? tr::CU_HELP_OUTFIT
		                      : cat == C_HEAD ? tr::CU_HELP_HEAD
		                      : cat == C_UPPER ? tr::CU_HELP_UPPER
		                      : cat == C_LOWER ? tr::CU_HELP_LOWER
		                      : tr::CU_HELP_MOVES;
		r += "<div class=\"cu-foot\"><div class=\"cu-help\">" + E(help) + "</div><div class=\"cu-hints\">";
		if (pad) r += hint("Y", tr::HINT_RANDOM) + hint("X", tr::HINT_REMOVE) + hint("B", tr::HINT_BACK) + hint("A", tr::HINT_PUT_ON);
		else r += hint("R", tr::HINT_RANDOM) + hint("Del", tr::HINT_REMOVE) + hint("Esc", tr::HINT_BACK) + hint("Enter", tr::HINT_PUT_ON);
		r += "</div></div></div>";
		return r;
	};
	sent_fighter = -1;
	show();
	if (h.demo) h.demo({});
	demo_on = false;
	cam_sent = Cam{ -1, -1, -1 };
	if (h.shown) shown = h.shown();
	if (h.seen) seen = h.seen();
	if (h.middle) middle = h.middle();
	cam = framing(cat, fighter()), cam_cat = cat, cam_fighter = fighter(), easing = easing_reset = false;   // (opened: straight to the category's view)
	cam_goal = cam, cam_shown = shown, cam_seen = seen, cam_middle = middle;   // (that view the goal: worked out again as the box's real size comes)
	cam_last = 0;
	dragging = false;
	held_j = held_l = held_i = held_k = held_u = held_m = held_a = held_d = held_w = held_s = false;
	return p;
}

const char *fighter_name(int number) { return number >= 0 && number < looks::FIGHTERS ? NAMES[number] : ""; }

} // namespace customise
