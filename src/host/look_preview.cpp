// Game > Customize's preview, its engine side (look_preview.h)
#include "look_preview.h"
#include "vf3_netplay.h"
#include "../machine/customize.h"
#include "../video/parallel.h"
#include "free_cam.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

using clock_ = std::chrono::steady_clock;
double ms_since(clock_::time_point t) { return std::chrono::duration<double, std::milli>(clock_::now() - t).count(); }

// The select's grid (both programs): its top row, its bottom row; Dural a seventh column of the top row (Play as Dural)
const int GRID[2][7] = { { 0, 6, 4, 7, 5, 3, 9 }, { 2, 1, 8, 10, 11, 12, 9 } };
bool where(int f, int &row, int &col)
{
	for (int r = 0; r < 2; r++)
		for (int c = 0; c < 7; c++)
			if (GRID[r][c] == f) { row = r, col = c; return true; }
	return false;
}
constexpr int READY_FRAMES = 660;   // (from the picks to the round's start: the load, the VS screen, Round 1, Ready, Fight)
constexpr int RESTART = 57 * 20;
constexpr int SIDE = 1;   // (the fighter shown: player 2's, facing the game's camera)    // (the round's start loaded again every 20 s standing: never its time running out)

} // namespace

look_preview::look_preview(const m3::Profile *profile, const std::string &zip)
{
	m_board = std::make_unique<m3::Model3>();
	m_board->profile = profile;
	std::string err;
	if (!m_board->load(zip, err)) { m_board.reset(); return; }
	// (the CROM's patches, from the boot: Customize's, and Play as Dural's for her place on the select)
	if (!m_board->set_customize(true)) { m_board.reset(); return; }
	m_board->custom_keep_uploads = true;   // (the game's uploads of the fighters' tiles kept: a look's colours put on as a match does, recolour_side)
	m_board->set_dural(true, true);
	// (nothing culled against the game's camera, as the match's free camera: the preview's looks from anywhere round
	// the fighter, and the stage ended where the game's own view did: the owner, "the stages are culled beyond the initial
	// camera angle")
	m_builder.cull_off = !getenv("VF3_PREVIEW_CULL");
	m_ok = true;
	set_scale(2);
}

void look_preview::set_scale(int scale)
{
	const int k = std::clamp(scale, 1, 4);
	set_view(video::W * k, video::H * k, 1, 0, 0, 1, 1);
}

void look_preview::set_view(int w, int h, int aa, float u0, float v0, float u1, float v1)
{
	w = std::clamp(w, 16, 8192), h = std::clamp(h, 16, 8192), aa = std::clamp(aa, 1, 4);
	u0 = std::clamp(u0, 0.0f, 1.0f), v0 = std::clamp(v0, 0.0f, 1.0f);
	u1 = std::clamp(u1, u0 + 1e-4f, 1.0f + 1e-4f), v1 = std::clamp(v1, v0 + 1e-4f, 1.0f + 1e-4f);
	m_crop[0] = u0, m_crop[1] = v0, m_crop[2] = u1, m_crop[3] = v1;
	if (w == m_w && h == m_h && aa == m_aa) return;
	m_w = w, m_h = h, m_aa = aa;
	if (m_gpu) {   // (the host draws: the size only, no pictures' memory)
		m_raster.resize(w * aa, h * aa, w * aa, false);
		m_pic = {}, m_under = {}, m_big = {};
		return;
	}
	m_raster.resize(w * aa, h * aa, w * aa);   // (the game's 496 x 384 over all of it: the part shown is the frustum's, draw())
	m_pic.assign(size_t(m_w) * size_t(m_h), 0);
	m_under.assign(size_t(w * aa) * size_t(h * aa), 0);
	m_big.assign(aa > 1 ? m_under.size() : 0, 0);
}

void look_preview::set_gpu(bool on)
{
	if (on == m_gpu) return;
	m_gpu = on;
	const int w = m_w, h = m_h;
	m_w = m_h = 0;   // (the pictures' memory made, or let go)
	set_view(w, h, m_aa, m_crop[0], m_crop[1], m_crop[2], m_crop[3]);
	// (the host's GPU has none of the texture memory yet, or not its changes since)
	if (on && m_board) { m_board->tex_uploads.clear(); m_board->tex_uploads.push_back({ 0, 0, 2048, 2048 }); }
}

void look_preview::set_stage(int place) { m_stage = ((place % 16) + 16) % 16; }

void look_preview::demo(const std::vector<Step> &steps)
{
	m_demo = steps;
	m_demo_at = 0;
	m_demo_left = steps.empty() ? 0 : steps[0].frames;
	if (m_booted && !m_ready.empty()) { load(m_ready); wear(m_look); }
}

void look_preview::load(const std::vector<uint8_t> &s)
{
	m3::Model3 &b = *m_board;
	b.load_state(s.data(), s.size());
	// (the texture memory another moment's: all of it the host's GPU's to take again)
	b.tex_uploads.clear();
	b.tex_uploads.push_back({ 0, 0, 2048, 2048 });
	m_rec.recount();
	m_since_ready = 0;
	m_showroom = &s == &m_ready;
	b.controls = m3::Controls{};
}

void look_preview::frame(bool draw)
{
	if (stopping()) return;   // (asked to stop: what's left of a boot or a replay run through at once)
	m3::Model3 &b = *m_board;
	// the demo's inputs to player 1 (the fighter shown; facing right: forward is Right), then a rest, again
	m3::Controls &c = b.controls;
	const int sd = SIDE, fw = sd ? 0x80 : 0x40, bk = sd ? 0x40 : 0x80;   // (player 2 faces left: forward is Left)
	if (m_showroom) c.up[sd] = c.down[sd] = c.left[sd] = c.right[sd] = c.punch[sd] = c.kick[sd] = c.guard[sd] = false;
	if (m_showroom && !m_demo.empty()) {
		const uint8_t in = m_demo[m_demo_at].in;
		const uint8_t d = uint8_t((in & 0x40 ? fw : 0) | (in & 0x80 ? bk : 0));
		c.right[sd] = d & 0x40, c.left[sd] = d & 0x80, c.up[sd] = in & 0x20, c.down[sd] = in & 0x10;
		c.punch[sd] = in & 1, c.kick[sd] = in & 2, c.guard[sd] = in & 4;
		if (--m_demo_left <= 0) {
			if (++m_demo_at >= m_demo.size()) { load(m_ready); wear(m_look); m_demo_at = 0; }   // (again: the look worn again, its colours too)
			m_demo_left = m_demo[m_demo_at].frames;
		}
	}
	if (draw) b.on_line = [this](unsigned y) { if (y == 0) m_tiles.clear(); m_tiles.line(*m_board, y); };
	else b.on_line = nullptr;
	b.run_frame();
	b.on_line = nullptr;
	b.midi.clear();
	m_since_ready++;
	if (m_demo.empty() && m_since_ready > RESTART && !m_ready.empty()) { load(m_ready); wear(m_look); }
}

bool look_preview::boot()
{
	m3::Model3 &b = *m_board;
	b.reset();
	b.hide_free_play_text();
	for (int i = 0; i < 300 && b.coin_setting() < 0; i++) { if (stopping()) return false; b.run_frame(); }
	b.set_coin_setting(m3::Model3::COIN_FREE_PLAY);
	// the stage screen off, as a match online has it when not chosen (vf3_netplay's): the versus's stage is then the
	// list's place set_stage chose. Team Battle's is on as a fresh board's backup has it: its stage screen came up
	// for the challenger, nothing chose there, and every stage asked for showed the dojo, its first
	if (b.profile->settings.at) b.backup[vf3net::stage_select(b)] = 1;
	b.reset();
	std::vector<uint32_t> seeds(b.profile->map, b.profile->map + b.profile->map_count);
	if (m_rec.build(b.cpu, b.program_image(), seeds.data(), seeds.size())) b.cpu.rec = &m_rec;
	while (b.frame < 1290) { if (stopping()) return false; frame(false); }
	if (b.cpu.s.fatal) return false;
	b.save_state(m_attract);
	m_booted = true;
	return true;
}

bool look_preview::to_select()
{
	m3::Model3 &b = *m_board;
	load(m_attract);
	m3::custom::clear_looks(b);
	vf3net::set_versus_count(b, uint32_t((m_stage + 15) % 16));   // (the versus's stage: its list's place (count + 1) % 16)
	const bool tb = std::strcmp(b.profile->set, "vf3tb") == 0;
	auto run = [&](int n) { for (int i = 0; i < n; i++) frame(false); };
	auto press = [&](bool &flag, int n) { flag = true; run(n); flag = false; };
	// (Team Battle: its 1 vs 1, Down with Start when 3 vs 3 is its own; held with each Start, then let go while the
	// select comes up: player 2's Down was still held when the select was saved, so the replays' Down, to the bottom
	// row, was no new press and was missed (the cursor stayed on Kage: Kage 2P shown for Taka-Arashi, the owner's picture))
	b.controls.down[0] = tb;
	press(b.controls.start[0], 6);
	b.controls.down[0] = false;
	run(54);
	b.controls.down[1] = tb;
	press(b.controls.start[1], 6);
	b.controls.down[1] = false;
	run(194);
	if (stopping()) return false;
	b.save_state(m_select);
	m_select_stage = m_stage;
	return !b.cpu.s.fatal;
}

bool look_preview::replay(int fighter, const fighter_look::Look &look)
{
	m3::Model3 &b = *m_board;
	if (m_select.empty() || m_select_stage != m_stage)
		if (!to_select()) return false;
	load(m_select);
	// the look worn as a match wears it (its outfit at the pick, its moves at the round's start), but no colours: the
	// round's start keeps the fighter's own textures, which wear() recolours
	fighter_look::Look none[fighter_look::FIGHTERS], mine[fighter_look::FIGHTERS];
	mine[fighter] = look;
	mine[fighter].clothes = mine[fighter].skin = mine[fighter].hair = 0;
	if (mine[fighter].outfit < 0) mine[fighter].outfit = 0;   // (as picked: the first outfit, player 1's own, shown on player 2's side)
	m3::custom::write_looks(b, SIDE, mine);
	m3::custom::write_looks(b, 1 - SIDE, none);
	auto run = [&](int n) { for (int i = 0; i < n; i++) frame(false); };
	auto press = [&](bool &flag, int n) { flag = true; run(n); flag = false; };
	m3::Controls &c = b.controls;
	int row = 0, col = 0;
	if (!where(fighter, row, col)) return false;
	// the fighter shown on player 2's side (their cursor from Kage, the top row's sixth: facing the game's camera, the
	// stage seen behind them as a match shows it); player 1 Akira (where their cursor starts), or the next of the top row:
	// not the fighter, nor a costume the look takes a part from (one place a model: the part would be refused)
	if (row) press(c.down[1], 4), run(10);
	for (int k = 5; k < col; k++) press(c.right[1], 4), run(10);
	for (int k = col; k < 5; k++) press(c.left[1], 4), run(10);
	const int p1[6] = { 0, 6, 4, 7, 5, 3 };   // (the top row: Akira, Pai, Lau, Wolf, Jeffry, Kage)
	int p1_col = 0;
	while (p1_col < 5 && (p1[p1_col] == fighter || p1[p1_col] == look.head || p1[p1_col] == look.upper || p1[p1_col] == look.lower)) p1_col++;
	for (int k = 0; k < p1_col; k++) press(c.right[0], 4), run(10);
	press(c.punch[0], 4);
	run(26);
	press(c.punch[1], 4);
	run(READY_FRAMES);
	if (b.cpu.s.fatal || stopping()) return false;
	// (the fighter shown must be the one asked for, in the outfit asked for: else what's drawn is another fighter's
	// (Team Battle's select missed a press: Kage 2P shown as Taka-Arashi) and the screen says so instead)
	{
		const uint32_t obj = *reinterpret_cast<const uint32_t *>(&b.ram[0x102108 + 4 * SIDE]);
		const int got = obj >= 0x100000 && obj < 0x200000 ? b.ram[(obj + 0x70) ^ 3] : -1, want = fighter + 13 * std::max<int>(0, look.outfit);
		if (got != want) { fprintf(stderr, "Customize's preview: the select gave costume %d, not %d (%s)\n", got, want, b.profile->set); return false; }
	}
	b.save_state(m_ready);
	m_ready_stage = m_stage;
	m_fighter = fighter;
	m_outfit = std::max<int>(0, look.outfit);
	m_head = look.head, m_upper = look.upper, m_lower = look.lower;
	return true;
}

void look_preview::wear(const fighter_look::Look &look)
{
	m3::Model3 &b = *m_board;
	fighter_look::Look mine[fighter_look::FIGHTERS];
	mine[m_fighter] = look;
	if (mine[m_fighter].outfit < 0) mine[m_fighter].outfit = 0;
	m3::custom::write_looks(b, SIDE, mine, true);   // (worn at once: the round's start, loaded, was picked with it staged)
	const uint32_t obj = *reinterpret_cast<const uint32_t *>(&b.ram[0x102108 + 4 * SIDE]);
	if (obj >= 0x100000 && obj < 0x200000) b.ram[(obj + 0x71) ^ 3] = uint8_t(look.moves >= 0 ? look.moves : m_fighter);
	m3::custom::recolour_side(b, SIDE);
	m3::custom::place_block_models(b, SIDE);
	m_look = look;
}

bool look_preview::start(int fighter, const fighter_look::Look &look)
{
	if (!m_ok) return false;
	if (!m_booted && !boot()) return false;
	return show(fighter, look).ok;
}

look_preview::timing look_preview::show(int fighter, const fighter_look::Look &look)
{
	timing t;
	const auto t0 = clock_::now();
	if (!m_ok || fighter < 0 || fighter >= fighter_look::FIGHTERS) return t;
	if (fighter != m_fighter || std::max<int>(0, look.outfit) != m_outfit || look.head != m_head || look.upper != m_upper || look.lower != m_lower || m_ready_stage != m_stage || m_ready.empty()) {
		if (!replay(fighter, look)) return t;
		t.replayed = true;
	}
	load(m_ready);
	wear(look);
	m_demo_at = 0;
	m_demo_left = m_demo.empty() ? 0 : m_demo[0].frames;
	frame(true);
	draw();
	t.ok = true;
	t.frames = 1;
	t.ms = ms_since(t0);
	return t;
}

void look_preview::step()
{
	if (!m_ok || m_ready.empty()) return;
	frame(true);
	draw();
}

// The picture: the scene without player 2 and its shadow, through the free camera round player 1, over the layer below
// the 3D (the stage's backdrop); the HUD (the layer above) left out
void look_preview::draw()
{
	m3::Model3 &b = *m_board;
	video::Scene sc;
	m_builder.build(b, sc);
	// (the part of the picture shown, set_view: each viewport's place on the screen as the whole picture's u0-u1, v0-v1
	// fills the output (its frustum as it was: the part drawn is the part shown, at the output's size), and its
	// textures' levels by that size: the game's for this many lines on the whole picture's height)
	const float cu0 = m_crop[0], cv0 = m_crop[1], cuw = m_crop[2] - m_crop[0], cvh = m_crop[3] - m_crop[1];
	auto crop = [&](float lens) {
		for (auto &vp : sc.viewports) {
			if (vp.full_screen) vp.vp_x = 0, vp.vp_w = float(video::W), vp.vp_y = 0, vp.vp_h = float(video::H);
			vp.full_screen = false;
			vp.vp_x = (vp.vp_x - cu0 * video::W) / cuw, vp.vp_w /= cuw;
			vp.vp_y = (vp.vp_y - cv0 * video::H) / cvh, vp.vp_h /= cvh;
			vp.spot_ellipse[0] = (vp.spot_ellipse[0] - cu0 * video::W) / cuw, vp.spot_ellipse[1] = (vp.spot_ellipse[1] - cv0 * video::H) / cvh;
			vp.spot_ellipse[2] /= cuw, vp.spot_ellipse[3] /= cvh;
			vp.cota /= cvh * lens;
		}
	};
	// whose each viewport is: a fighter's parts are in their own polygon RAM (player 1's from 0x800, player 2's from
	// 0x1A800); a viewport of ROM models only (the shadows) the nearer fighter's
	// (each side's polygon RAM: from its load list's first place to the next one's, player 1's from RAM 0x13F000's,
	// player 2's from 0x13F500's, the stage's from 0x13FA00's (8 bytes an entry: id, size in words, place; those
	// lists hold the models changed each frame, the static ones after them in the same area): the stage's models come
	// after the fighters', in RAM the snow stage's ground among them)
	enum { STAGE, P1, P2 };
	uint32_t first[3] = { 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF };
	for (int p = 0; p < 3; p++)
		for (uint32_t e = 0x13F000 + 0x500 * uint32_t(p), k = 0; k < 0xA0; k++, e += 8) {
			auto w = [&](uint32_t a) { return uint32_t(b.ram[a ^ 3]) << 24 | uint32_t(b.ram[(a + 1) ^ 3]) << 16 | uint32_t(b.ram[(a + 2) ^ 3]) << 8 | b.ram[(a + 3) ^ 3]; };
			const uint32_t head = w(e), place = w(e + 4);
			if (head >> 16 == 0xFFFF || !place || place >= 0x100000) break;
			first[p] = std::min(first[p], place);
		}
	const uint32_t from[2] = { first[0], first[1] }, to[2] = { first[1], first[2] == 0xFFFFFFFF ? 0x100000u : first[2] };
	// (the game's camera still moving after the round's start, a stage's opening sweep (the castle's): the scene put
	// back in the view of the round's start's first frame, by where a model of the stage's is now and was then, so the
	// preview's camera, worked out in that view, stays where it was round the fighter. It was worked out each frame in
	// the game's view as it moved: a new stage's picture turned on by itself a few seconds after it loaded)
	float back_yaw = 0;   // (how far the game's camera has turned since: the sky's place is the game's camera's)
	{
		auto affine_inverse = [](const video::Mat4 &a) {
			const float *m = a.m;
			const float det = m[0] * (m[5] * m[10] - m[9] * m[6]) - m[4] * (m[1] * m[10] - m[9] * m[2]) + m[8] * (m[1] * m[6] - m[5] * m[2]);
			video::Mat4 r = video::Mat4::identity();
			if (std::fabs(det) < 1e-12f) return r;
			const float k = 1 / det;
			r.m[0] = (m[5] * m[10] - m[9] * m[6]) * k, r.m[4] = -(m[4] * m[10] - m[8] * m[6]) * k, r.m[8] = (m[4] * m[9] - m[8] * m[5]) * k;
			r.m[1] = -(m[1] * m[10] - m[9] * m[2]) * k, r.m[5] = (m[0] * m[10] - m[8] * m[2]) * k, r.m[9] = -(m[0] * m[9] - m[8] * m[1]) * k;
			r.m[2] = (m[1] * m[6] - m[5] * m[2]) * k, r.m[6] = -(m[0] * m[6] - m[4] * m[2]) * k, r.m[10] = (m[0] * m[5] - m[4] * m[1]) * k;
			for (int i = 0; i < 3; i++) r.m[12 + i] = -(r.m[i] * m[12] + r.m[4 + i] * m[13] + r.m[8 + i] * m[14]);
			return r;
		};
		// (by the game's camera itself, the stage's viewport's root matrix, as the match's free camera (free_cam.h: F = V
		// R0 R^-1): exact on every stage. It was by the stage's models alone, below: none found on three stages (the
		// cave, the roof, the desert: under 48 of the ROM's in the viewport), the game's camera's own sway left in the
		// picture, the owner: "some levels the camera bobs"; and one of them a moving model on others. Those stay for a
		// scene with no such viewport)
		const int root_vp = getenv("VF3_PREVIEW_REFS") ? -1 : freecam::Cam::main_viewport(sc);
		const bool rooted = root_vp >= 0 && (m_since_ready <= 1 || m_root_ok);
		if (rooted) {
			const video::Mat4 &now = sc.viewports[size_t(root_vp)].root;
			if (m_since_ready <= 1) m_root0 = now, m_root_ok = true;
			m_back = m_since_ready <= 1 ? video::Mat4::identity() : m_root0 * affine_inverse(now);
		} else if (m_since_ready <= 1) m_root_ok = false;
		if (rooted && m_since_ready > 1) {
		} else if (m_since_ready > 1 && m_ref_ok) {   // (the models chosen then: their viewport first, else any)
			auto find = [&](const video::Viewport &vp, const Ref &r) {
				for (const video::Model &m : vp.models) if (m.addr == r.addr && m.node_path == r.path) return &m;
				return static_cast<const video::Model *>(nullptr);
			};
			std::vector<video::Mat4> backs;
			for (const Ref &r : m_refs) {
				const video::Model *now = m_ref_vp < sc.viewports.size() ? find(sc.viewports[m_ref_vp], r) : nullptr;
				for (size_t v = 0; !now && v < sc.viewports.size(); v++) now = find(sc.viewports[v], r);
				if (now) backs.push_back(r.m * affine_inverse(now->matrix));
			}
			// (the one nearest the others, by its turn and its move: a model that moves by itself is far from the rest)
			float best = 1e30f;
			for (const video::Mat4 &x : backs) {
				float d = 0;
				for (const video::Mat4 &y : backs) {
					const float dyaw = std::fabs(std::remainder(std::atan2(-x.m[8], x.m[10]) - std::atan2(-y.m[8], y.m[10]), 6.2831853f));
					d += dyaw * 1000 + std::fabs(x.m[12] - y.m[12]) + std::fabs(x.m[13] - y.m[13]) + std::fabs(x.m[14] - y.m[14]);
				}
				if (d < best) best = d, m_back = x;
			}
		} else {   // (the round's start: models of the ROM's in the viewport with the most of them, the stage's)
			m_ref_ok = false;
			m_refs.clear();
			if (!rooted) m_back = video::Mat4::identity();
			// (never a fighter's: their viewports hold ROM models of theirs too, a costume's pieces, 76 in Akira's,
			// and the stage's were fewer, so the camera was kept on his chest and went with his stance's breathing:
			// the stage behind moving to and fro, turning a little, the owner)
			size_t best = 0;
			for (size_t v = 0; v < sc.viewports.size(); v++) {
				size_t k = 0;
				bool fighter = false;
				for (const video::Model &m : sc.viewports[v].models) k += m.addr >= 0x100000, fighter = fighter || (m.addr >= from[0] && m.addr < to[1]);
				if (k > best && !fighter) best = k, m_ref_vp = v;
			}
			if (best > 48) {   // (not a shadows' viewport): up to 9, spread through its list
				std::vector<const video::Model *> rom;
				for (const video::Model &m : sc.viewports[m_ref_vp].models) if (m.addr >= 0x100000) rom.push_back(&m);
				for (size_t i = 0; i < 9; i++) {
					const video::Model &m = *rom[i * (rom.size() - 1) / 8];
					if (std::none_of(m_refs.begin(), m_refs.end(), [&](const Ref &r) { return r.addr == m.addr && r.path == m.node_path; }))
						m_refs.push_back({ m.addr, m.node_path, m.matrix });
				}
				m_ref_ok = !m_refs.empty();
			}
		}
		if ((rooted || m_ref_ok) && !getenv("VF3_PREVIEW_FOLLOW_GAME_CAMERA")) {
			const video::Mat4 &e = m_back;
			for (auto &vp : sc.viewports) {
				for (auto &m : vp.models) m.matrix = e * m.matrix;
				float sun[3];
				for (int i = 0; i < 3; i++) sun[i] = e.m[i] * vp.sun[0] + e.m[4 + i] * vp.sun[1] + e.m[8 + i] * vp.sun[2];
				const float l = std::sqrt(sun[0] * sun[0] + sun[1] * sun[1] + sun[2] * sun[2]), l0 = std::sqrt(vp.sun[0] * vp.sun[0] + vp.sun[1] * vp.sun[1] + vp.sun[2] * vp.sun[2]);
				if (l > 1e-6f) for (int i = 0; i < 3; i++) vp.sun[i] = sun[i] * l0 / l;
			}
			back_yaw = std::atan2(-e.m[8], e.m[10]);
		}
	}
	float turn = 0;
	bool have_turn = false;
	std::vector<int> who(sc.viewports.size(), STAGE);
	float lo[2] = { 1e30f, 1e30f }, hi[2] = { -1e30f, -1e30f }, sum[2][3] = {};
	int n[2] = {};
	for (size_t v = 0; v < sc.viewports.size(); v++)
		for (const video::Model &m : sc.viewports[v].models) {
			if (m.addr >= from[0] && m.addr < to[0]) who[v] = P1;
			else if (m.addr >= from[1] && m.addr < to[1]) who[v] = P2;
		}
	// (each fighter's parts: their own polygon RAM's models only, the ROM's pieces in their viewports aside; their
	// heights' 5th and 95th of a hundred, not the extremes)
	// (the joints, rebuilt each frame in view space, sit at one matrix far from the body: left out by their distance
	// from the parts' median place)
	// (and left out of that median too: they're known by their vertices, the body's places far from their matrix's.
	// Dural's parts are few, each in its own viewport (her chrome's), and her joints outnumbered them: the median was
	// the joints' place, 16,000 units below the floor, her body left out as far from it, and the camera looked there:
	// an empty stage, the castle's upside down)
	// (each mesh's first vertex only: a joint's are all far, together. Every vertex of every part each frame halved
	// Customize's screen's frame rate, the owner)
	auto joint = [](const video::Model &m) {
		for (const video::Mesh &me : *m.meshes)
			if (!me.verts.empty()) {
				const video::Vertex &q = me.verts.front();
				if (std::fabs(q.pos[0]) > 4000 || std::fabs(q.pos[1]) > 4000 || std::fabs(q.pos[2]) > 4000) return true;
			}
		return false;
	};
	std::vector<float> ys[2], med[2][3];
	std::vector<std::array<float, 2>> pts[2];   // (each fighter's parts' places across the floor: x, z)
	std::vector<std::array<float, 3>> places[2];   // (and in full: x, y, z)
	for (size_t v = 0; v < sc.viewports.size(); v++) {
		if (who[v] == STAGE) continue;
		const int p = (who[v] == P1 ? 0 : 1) ^ SIDE;   // (0 the fighter shown, 1 the other)
		for (const video::Model &m : sc.viewports[v].models)
			if (m.addr < 0x100000 && !joint(m)) for (int k = 0; k < 3; k++) med[p][k].push_back(m.matrix.m[12 + k]);
	}
	float mid[2][3] = {};
	for (int p = 0; p < 2; p++)
		for (int k = 0; k < 3; k++)
			if (!med[p][k].empty()) {
				std::nth_element(med[p][k].begin(), med[p][k].begin() + long(med[p][k].size() / 2), med[p][k].end());
				mid[p][k] = med[p][k][med[p][k].size() / 2];
			}
	for (size_t v = 0; v < sc.viewports.size(); v++) {
		if (who[v] == STAGE) continue;
		const int p = (who[v] == P1 ? 0 : 1) ^ SIDE;
		for (const video::Model &m : sc.viewports[v].models) {
			if (m.addr >= 0x100000) continue;
			bool far = false;
			for (int k = 0; k < 3; k++) far = far || std::fabs(m.matrix.m[12 + k] - mid[p][k]) > 4000;
			if (far) continue;
			for (int k = 0; k < 3; k++) sum[p][k] += m.matrix.m[12 + k];
			ys[p].push_back(m.matrix.m[13]);
			pts[p].push_back({ m.matrix.m[12], m.matrix.m[14] });
			places[p].push_back({ m.matrix.m[12], m.matrix.m[13], m.matrix.m[14] });
			n[p]++;
		}
	}
	for (int p = 0; p < 2; p++)
		if (!ys[p].empty()) {
			std::sort(ys[p].begin(), ys[p].end());
			lo[p] = ys[p][ys[p].size() * 5 / 100], hi[p] = ys[p][ys[p].size() * 95 / 100];
		}
	if (!n[0] || !n[1]) {   // (not a fight's scene: drawn as the game's)
		crop(1);
		if (!m_gpu) m_raster.render(sc, b.tex_ram.data());
	} else {
		float c1[3], c2[3];
		for (int k = 0; k < 3; k++) c1[k] = sum[0][k] / float(n[0]), c2[k] = sum[1][k] / float(n[1]);
		// the shadows (a viewport of ROM models only, a piece under each of a fighter's parts): the fighter whose parts
		// its pieces lie under, piece by piece (so two fighters close together are told apart), when clearly that one's
		for (size_t v = 0; v < sc.viewports.size(); v++) {
			const auto &ms = sc.viewports[v].models;
			if (who[v] != STAGE || ms.empty() || ms.size() > 48) continue;
			bool rom = true;
			for (const video::Model &m : ms) rom = rom && m.addr >= 0x100000;
			if (!rom) continue;
			float d[2] = {};
			for (const video::Model &m : ms)
				for (int p = 0; p < 2; p++) {
					float best = 1e30f;
					for (const auto &q : pts[p]) best = std::min(best, (m.matrix.m[12] - q[0]) * (m.matrix.m[12] - q[0]) + (m.matrix.m[14] - q[1]) * (m.matrix.m[14] - q[1]));
					d[p] += std::sqrt(best);
				}
			const float near_enough = (hi[0] - lo[0]) * 0.35f * float(ms.size());
			if (d[1] < d[0] * 0.5f && d[1] < near_enough) who[v] = SIDE ? P1 : P2;   // (the other fighter's)
			else if (d[0] < d[1] * 0.5f && d[0] < near_enough) who[v] = SIDE ? P2 : P1;
		}
		if (getenv("VF3_PREVIEW_LOG"))
			for (size_t v = 0; v < sc.viewports.size(); v++) {
				uint32_t lo_a = 0xFFFFFFFF, hi_a = 0;
				for (const video::Model &m : sc.viewports[v].models) lo_a = std::min(lo_a, m.addr), hi_a = std::max(hi_a, m.addr);
				const video::Viewport &q = sc.viewports[v];
				fprintf(stderr, "  vp %zu who %d models %zu addr %06X-%06X full %d sun %.3f %.3f %.3f i %.3f amb %.3f spot %.0f %.0f %.0f %.0f r %.0f %.0f c %.2f %.2f %.2f fog %.2f %.2f %.2f d %.6f s %.3f att %.3f famb %.3f\n", v, who[v], q.models.size(), lo_a, hi_a, int(q.full_screen),
				        q.sun[0], q.sun[1], q.sun[2], q.sun_intensity, q.ambient, q.spot_ellipse[0], q.spot_ellipse[1], q.spot_ellipse[2], q.spot_ellipse[3], q.spot_range[0], q.spot_range[1],
				        q.spot_colour[0], q.spot_colour[1], q.spot_colour[2], q.fog_colour[0], q.fog_colour[1], q.fog_colour[2], q.fog_density, q.fog_start, q.fog_attenuation, q.fog_ambient);
			}
		for (size_t v = 0; v < sc.viewports.size(); v++)
			if (who[v] == (SIDE ? P1 : P2) && !getenv("VF3_PREVIEW_KEEP_P2")) sc.viewports[v].models.clear();
		// the camera: round player 1's middle (the parts' places: 0.55 of the way up from their lowest), yaw from
		// their own facing (forward toward player 2), at the distance asked (2.8 their whole height in view)
		// (the height and the floor as they were at the round's start, standing: kept through the demonstration, so a kick,
		// a crouch or a lunge doesn't take the camera nearer and back; across, the camera follows)
		// (and the facing, toward player 2: a hit opponent knocked away or round doesn't swing the camera round)
		// (while no demonstration plays, the camera goes with the fighter's feet, not their parts' middle: that sways
		// with the stance's breathing, and the camera went with it, the stage behind moving to and fro (the owner); VF4's
		// looks at the fighter's own place, which stands still. The feet stay put in a stance, but for a few units'
		// shuffle (left out: followed only past it), and go with the floor where it moves (the raft's). A
		// demonstration's followed by the middle: a dash or a lunge takes them away)
		float feet[3] = {};
		int nf = 0;
		// (the lowest parts, each by how low: all of one at the lowest, none a fifth of the height up, the height the
		// round's start's. It was every part under a tenth of this frame's height, counted whole: the height goes with the
		// stance's breathing, a shin in and out of the count frame by frame, and on the temple the feet's place, the
		// camera with it, jumped 170 units to and fro: the owner, "some levels the camera bobs")
		float fw = 0;
		const float band = (m_since_ready > 1 && m_span > 0 ? m_span : hi[0] - lo[0]) * 0.2f;
		for (const auto &q : places[0]) {
			const float w = band > 0 ? std::clamp(1 - (q[1] - lo[0]) / band, 0.0f, 1.0f) : 0;
			for (int k = 0; k < 3; k++) feet[k] += q[k] * w;
			fw += w;
			nf += w > 0;
		}
		if (nf && fw > 0) for (float &f : feet) f /= fw;
		else feet[0] = c1[0], feet[1] = lo[0], feet[2] = c1[2];
		if (m_since_ready <= 1 || m_span <= 0) {
			m_span = hi[0] - lo[0], m_floor = lo[0], m_fwd[0] = c2[0] - c1[0], m_fwd[1] = c2[2] - c1[2];
			for (int k = 0; k < 3; k++) m_feet[k] = m_track[k] = feet[k];
			m_mid[0] = c1[0] - feet[0], m_mid[1] = c1[2] - feet[2];
		}
		const float slack = m_span * 0.03f;
		for (int k = 0; k < 3; k++) {
			const float d = feet[k] - m_track[k];
			if (std::fabs(d) > slack) m_track[k] += d > 0 ? d - slack : d + slack;
			feet[k] = m_track[k];
		}
		const bool still = m_demo.empty();
		float c[3] = { still ? feet[0] + m_mid[0] : c1[0], m_floor + m_span * 0.46f + m_height * m_span * 0.5f + (still ? feet[1] - m_feet[1] : 0), still ? feet[2] + m_mid[1] : c1[2] };
		float fwd[3] = { m_fwd[0], 0, m_fwd[1] };
		const float fl = std::sqrt(fwd[0] * fwd[0] + fwd[2] * fwd[2]);
		if (fl > 1e-3f) fwd[0] /= fl, fwd[2] /= fl;
		else fwd[0] = 1, fwd[2] = 0;
		const float left[3] = { fwd[2], 0, -fwd[0] };   // (the fighter's left, as the board's world turns)
		const video::Viewport *fv = nullptr;
		for (size_t v = 0; v < sc.viewports.size(); v++) if (who[v] == (SIDE ? P2 : P1)) { fv = &sc.viewports[v]; break; }
		const float fv0_top = fv ? fv->top : 0.34f;
		const float y = (m_yaw - 135) * 3.14159265f / 180;   // (135: the face and chest, three-quarter: found by pictures)
		const float dir[3] = { std::cos(y) * left[0] + std::sin(y) * fwd[0], 0, std::cos(y) * left[2] + std::sin(y) * fwd[2] };   // (the fighter to the camera)
		// (how far the camera looks right of the game's own, about the view's up: the stage's sky turned with it)
		turn = std::atan2(-dir[0], dir[2]);
		have_turn = true;
		const float height = std::max(500.0f, m_span * 1.1f);   // (the parts' places' span: about the body's height)
		// (a narrower view than the game's, the camera nearer for the same framing: inside a stage's walls, its cage)
		// (a wider view than the game's, the camera nearer for the same framing: inside a stage's walls, its cage; the
		// fighter's whole height, about 1.45 times their parts' places' span, 0.8 of the picture's at 2.8)
		constexpr float LENS = 1.4f;
		const float D = m_dist / 2.8f * (height / 1.1f * 1.45f / 2) / (std::max(0.1f, fv0_top) * LENS * 0.66f * m_visible);
		for (auto &vp : sc.viewports) vp.left *= LENS, vp.right *= LENS, vp.bottom *= LENS, vp.top *= LENS;
		// view: the camera at c + dir * D looking at c, level (the view's up)
		const float zf[3] = { dir[0], 0, dir[2] };   // (the new view's +z: from c to the camera)
		const float xf[3] = { zf[2], 0, -zf[0] };    // (its +x: right)
		video::Mat4 r = video::Mat4::identity();
		r.m[0] = xf[0], r.m[4] = xf[1], r.m[8] = xf[2];
		r.m[1] = 0, r.m[5] = 1, r.m[9] = 0;
		r.m[2] = zf[0], r.m[6] = zf[1], r.m[10] = zf[2];
		// where the middle's drawn: the box's (the fighter viewport's frustum, ax / ay across it)
		const float lt = fv ? fv->left : -LENS, rt = fv ? fv->right : LENS, bt = fv ? fv->bottom : -LENS, tp = fv ? fv->top : LENS;
		const float sx = D * (lt + (m_across[0] + 1) / 2 * (rt - lt)), sy = D * (bt + (m_across[1] + 1) / 2 * (tp - bt));
		if (getenv("VF3_PREVIEW_LOG"))
			fprintf(stderr, "preview: p1 %d models c %.0f %.0f %.0f lo %.0f hi %.0f p2 %.0f %.0f %.0f D %.0f frustum %.2f %.2f %.2f %.2f vp %.0f %.0f %.0f %.0f\n", n[0], c[0], c[1], c[2], lo[0], hi[0],
			        c2[0], c2[1], c2[2], D, lt, rt, bt, tp, fv ? fv->vp_x : 0, fv ? fv->vp_y : 0, fv ? fv->vp_w : 0, fv ? fv->vp_h : 0);
		video::Mat4 t = video::Mat4::identity(), back = video::Mat4::identity();
		t.m[12] = -c[0], t.m[13] = -c[1], t.m[14] = -c[2];
		back.m[12] = sx, back.m[13] = sy, back.m[14] = -D;
		if (getenv("VF3_PREVIEW_NOTURN")) r = video::Mat4::identity();
		const video::Mat4 cam = back * r * t;
		// the light as the match's (the owner, picture 28: the preview's fighter lit redder than in a match): the sun, a
		// direction in the view, turned with the camera (as the free camera turns it), so it falls on the fighter from
		// where it does in the match; and what the game lights by depth and by place on the screen kept as at the
		// fighter's place in the game's view: the spotlight's range (the lava cave's red light reaches only 2,305 units
		// from the camera: the match's fighters stand about 8,800 away, the preview's camera much nearer, so it lit
		// them full red), the fog by depth, and the spotlight's ellipse (moved and scaled as the fighter is)
		const float d_match = std::max(1.0f, -c[2]), delta = D - d_match;
		const float lt0 = lt / LENS, rt0 = rt / LENS, bt0 = bt / LENS, tp0 = tp / LENS;
		const float vx = fv ? fv->vp_x : 0, vy = fv ? fv->vp_y : 0, vw = fv ? fv->vp_w : float(video::W), vh = fv ? fv->vp_h : float(video::H);
		const float mx = vx + (c[0] / d_match - lt0) / (rt0 - lt0) * vw, my = vy + (tp0 - c[1] / d_match) / (tp0 - bt0) * vh;
		const float px = vx + (sx / D - lt) / (rt - lt) * vw, py = vy + (tp - sy / D) / (tp - bt) * vh;
		const float k = d_match / D / LENS;
		const bool same_light = !getenv("VF3_PREVIEW_OLD_LIGHT");   // (tests: the light as before, for a picture of the difference)
		for (auto &vp : sc.viewports) {
			for (auto &m : vp.models) m.matrix = cam * m.matrix;
			if (!same_light) continue;
			float sun[3];
			for (int i = 0; i < 3; i++) sun[i] = cam.m[i] * vp.sun[0] + cam.m[4 + i] * vp.sun[1] + cam.m[8 + i] * vp.sun[2];
			for (int i = 0; i < 3; i++) vp.sun[i] = sun[i];
			vp.spot_range[0] += delta;
			vp.fog_start -= vp.fog_density * delta;
			vp.spot_ellipse[0] = px + (vp.spot_ellipse[0] - mx) * k, vp.spot_ellipse[1] = py + (vp.spot_ellipse[1] - my) * k;
			vp.spot_ellipse[2] *= k, vp.spot_ellipse[3] *= k;
		}
		if (static const bool bl = getenv("VF3_PREVIEW_BOB") != nullptr; bl) {   // (tests: the stage's models the scene's put back by, in the preview's view, a line a frame: still, while the fighter stands)
			fprintf(stderr, "cam %d: %.2f %.2f %.2f D %.2f rooted %d\n", m_since_ready, c[0], c[1], c[2], D, int(m_root_ok));
			fprintf(stderr, "bob %d: refs %zu", m_since_ready, m_ref_ok ? m_refs.size() : 0);
			if (m_ref_ok && m_ref_vp < sc.viewports.size())
				for (const Ref &r : m_refs) {
					bool found = false;
					for (const video::Model &m : sc.viewports[m_ref_vp].models)
						if (m.addr == r.addr && m.node_path == r.path) { fprintf(stderr, " %.1f,%.1f,%.1f", m.matrix.m[12], m.matrix.m[13], m.matrix.m[14]); found = true; break; }
					if (!found) fprintf(stderr, " -");
				}
			fprintf(stderr, "\n");
		}
		crop(LENS);   // (the lens: the frustum LENS times wider, so a texel's that much smaller on the screen than the game's)
		if (!m_gpu) m_raster.render(sc, b.tex_ram.data());
	}
	// over the stage's sky: its whole backdrop (the game's map of it, TileGen::panorama, as the free camera draws it)
	// turned as the camera's turned from the game's (freecam::SKY_TURN: 3968 of its pixels a turn), at the lens's
	// width; else the layer below as the game drew it, enlarged
	m_tiles.panorama(b, m_pano);
	const video::TileGen::Panorama &pn = m_pano;
	const int rw = m_raster.width(), rh = m_raster.height();
	// (a pixel of a 2D layer at u, v (its pixels' corners whole numbers): as the game shows its backgrounds, smoothed
	// between its pixels when Display's background filter is on (bilinear, as its texture's linear scale mode), else
	// the nearest. It was always the nearest: the stage behind the fighter enlarged 2 to 10 times as blocks (the owner: the
	// dojo's windows), the match's smooth)
	auto sample = [this](const uint32_t *px, int w, int h, float u, float v, bool wrap) -> uint32_t {
		if (!m_smooth_bg) {
			const int x = wrap ? ((int(std::floor(u)) % w) + w) % w : std::clamp(int(u), 0, w - 1);
			return px[size_t(std::clamp(int(v), 0, h - 1)) * size_t(w) + size_t(x)];
		}
		const float fu = u - 0.5f, fv = v - 0.5f;
		const int x0 = int(std::floor(fu)), y0 = int(std::floor(fv));
		const float ax = fu - float(x0), ay = fv - float(y0);
		auto cx = [&](int x) { return wrap ? ((x % w) + w) % w : std::clamp(x, 0, w - 1); };
		const int xa = cx(x0), xb = cx(x0 + 1), ya = std::clamp(y0, 0, h - 1), yb = std::clamp(y0 + 1, 0, h - 1);
		const uint32_t q[4] = { px[size_t(ya) * size_t(w) + size_t(xa)], px[size_t(ya) * size_t(w) + size_t(xb)],
		                        px[size_t(yb) * size_t(w) + size_t(xa)], px[size_t(yb) * size_t(w) + size_t(xb)] };
		const float wt[4] = { (1 - ax) * (1 - ay), ax * (1 - ay), (1 - ax) * ay, ax * ay };
		uint32_t o = 0;
		for (int c = 0; c < 4; c++) {
			float t = 0;
			for (int i = 0; i < 4; i++) t += wt[i] * float(q[i] >> (8 * c) & 0xFF);
			o |= uint32_t(std::min(255.0f, t + 0.5f)) << (8 * c);
		}
		return o;
	};
	if (m_gpu) {
		// The host's: the backdrop's own pixels under the part shown, a pixel more each side for its filter, and where
		// in them the picture's edges fall (the same places as the CPU's below: u, v by the output's column and row)
		const float gx0 = cu0 * video::W, gx1 = (cu0 + cuw) * video::W, gy0 = cv0 * video::H, gy1 = (cv0 + cvh) * video::H;
		const bool sky = have_turn && pn.ok && pn.w > 0 && pn.h > 0 && pn.px.size() == size_t(pn.w) * size_t(pn.h);
		constexpr float SKY_PX = 3968.0f / (2 * 3.14159265f), LENS_W = 1.4f;
		const bool wraps = sky && 3968 % pn.w == 0;
		float u0 = gx0, u1 = gx1, v0 = gy0, v1 = gy1;
		if (sky) {
			const float off = float(pn.x) + (turn - back_yaw) * SKY_PX + video::W / 2.0f;
			u0 = off + (gx0 - video::W / 2.0f) * LENS_W, u1 = off + (gx1 - video::W / 2.0f) * LENS_W;
			if (wraps) { const float turns = std::floor(u0 / float(pn.w)) * float(pn.w); u0 -= turns, u1 -= turns; }
			v0 = float(pn.y) + (gy0 - video::H / 2.0f) * LENS_W + video::H / 2.0f, v1 = float(pn.y) + (gy1 - video::H / 2.0f) * LENS_W + video::H / 2.0f;
		}
		const int iu0 = int(std::floor(u0)) - 1, iu1 = int(std::ceil(u1)) + 1, iv0 = int(std::floor(v0)) - 1, iv1 = int(std::ceil(v1)) + 1;
		GpuView &g = m_gv;
		g.uw = std::clamp(iu1 - iu0, 1, 4096), g.uh = std::clamp(iv1 - iv0, 1, 4096);
		g.under.resize(size_t(g.uw) * size_t(g.uh));
		const uint32_t above = pn.above ? pn.above : 0xFF000000u, below_c = pn.below ? pn.below : above;
		const std::vector<uint32_t> &below = m_tiles.below;
		for (int y = 0; y < g.uh; y++) {
			const int v = iv0 + y;
			uint32_t *row = &g.under[size_t(y) * size_t(g.uw)];
			for (int x = 0; x < g.uw; x++) {
				const int u = iu0 + x;
				uint32_t p;
				if (sky) {
					if (v < 0) p = above;
					else if (v >= pn.h) p = below_c;
					else p = pn.px[size_t(v) * size_t(pn.w) + size_t(wraps ? ((u % pn.w) + pn.w) % pn.w : std::clamp(u, 0, pn.w - 1))];
				} else {
					p = below[size_t(std::clamp(v, 0, video::H - 1)) * size_t(video::W) + size_t(std::clamp(u, 0, video::W - 1))];
					if (!(p >> 24)) p = 0;
				}
				row[x] = p | 0xFF000000u;
			}
		}
		g.src[0] = u0 - float(iu0), g.src[1] = v0 - float(iv0), g.src[2] = u1 - u0, g.src[3] = v1 - v0;
		g.w = m_w, g.h = m_h, g.aa = m_aa;
		g.scene = std::move(sc);
		return;
	}
	// (each of the output's columns and rows as the whole picture's: the arcade's 496 x 384)
	std::vector<float> gxs(static_cast<size_t>(rw)), gys(static_cast<size_t>(rh));
	for (int x = 0; x < rw; x++) gxs[size_t(x)] = (cu0 + (float(x) + 0.5f) / float(rw) * cuw) * video::W;
	for (int y = 0; y < rh; y++) gys[size_t(y)] = (cv0 + (float(y) + 0.5f) / float(rh) * cvh) * video::H;
	if (have_turn && pn.ok && pn.w > 0 && pn.h > 0 && pn.px.size() == size_t(pn.w) * size_t(pn.h)) {
		constexpr float SKY_PX = 3968.0f / (2 * 3.14159265f), LENS_W = 1.4f;
		const bool wraps = 3968 % pn.w == 0;
		const uint32_t above = pn.above ? pn.above : 0xFF000000u, below_c = pn.below ? pn.below : above;
		parallel_rows(rh, [&](int ya, int yb) {   // (the rows shared out, as the 3D's: a window's size of them)
		for (int y = ya; y < yb; y++) {
			const float v = float(pn.y) + (gys[size_t(y)] - video::H / 2.0f) * LENS_W + video::H / 2.0f;
			for (int x = 0; x < rw; x++) {
				uint32_t p;
				if (v < 0) p = above;
				else if (v >= float(pn.h)) p = below_c;
				else {
					float u = float(pn.x) + (turn - back_yaw) * SKY_PX + (gxs[size_t(x)] - video::W / 2.0f) * LENS_W + video::W / 2.0f;
					if (wraps) { u = std::fmod(u, float(pn.w)); if (u < 0) u += float(pn.w); }
					else u = std::clamp(u, 0.0f, float(pn.w - 1));
					p = sample(pn.px.data(), pn.w, pn.h, u, v, wraps);
				}
				m_under[size_t(y) * size_t(rw) + size_t(x)] = p | 0xFF000000u;
			}
		}
		});
	} else {
		const std::vector<uint32_t> &below = m_tiles.below;
		parallel_rows(rh, [&](int ya, int yb) {
		for (int y = ya; y < yb; y++) {
			for (int x = 0; x < rw; x++) {
				const uint32_t p = sample(below.data(), video::W, video::H, gxs[size_t(x)], gys[size_t(y)], false);
				m_under[size_t(y) * size_t(rw) + size_t(x)] = (p >> 24) ? p : 0xFF000000u;
			}
		}
		});
	}
	// (antialiasing: drawn aa times larger, each output pixel the average of its aa x aa)
	const int k = m_aa;
	if (k <= 1) m_raster.compose(m_under.data(), m_pic.data());
	else {
		m_raster.compose(m_under.data(), m_big.data());
		parallel_rows(m_h, [&](int ya, int yb) {
		for (int y = ya; y < yb; y++)
			for (int x = 0; x < m_w; x++) {
				uint32_t sum[4] = {};
				for (int j = 0; j < k; j++)
					for (int i = 0; i < k; i++) {
						const uint32_t p = m_big[size_t(y * k + j) * size_t(rw) + size_t(x * k + i)];
						for (int c = 0; c < 4; c++) sum[c] += p >> (8 * c) & 0xFF;
					}
				uint32_t o = 0;
				for (int c = 0; c < 4; c++) o |= (sum[c] / uint32_t(k * k)) << (8 * c);
				m_pic[size_t(y) * size_t(m_w) + size_t(x)] = o;
			}
		});
	}
	for (uint32_t &p : m_pic) p = (p & 0xFF) << 16 | (p & 0xFF00) | (p >> 16 & 0xFF);   // (RGBA, red in the low byte, to 0x00RRGGBB)
}
