// vf3study: a throwaway headless tool for the Customize study (docs/VF3-CUSTOMIZE-STUDY.md in the private repo).
// Not for a release. Commands, one a line, from the file given (or stdin); '#' starts a comment:
//   boot [N]              reset, FREE PLAY as the PC way, run to frame N (default 1290)
//   run N                 N frames (held and pressed inputs applied)
//   press IN [N]          hold IN (p1.punch, p2.left, ...) for N frames (6) from now; hold IN / release IN
//   random p1|p2 SEED|off random play for that player (stick and buttons, as input_script's)
//   save NAME / load NAME a save state in memory (savefile NAME PATH / loadfile NAME PATH: on disk)
//   poke8|poke16|poke32 A V, pokef A F, peek8|peek16|peek32|peekf A   RAM (the game's addresses; the program too)
//   copy DST SRC LEN      RAM bytes
//   dump A LEN PATH       RAM bytes as the PowerPC sees them
//   hash                  the state's hash (FNV-1a over the save state past its header: what netplay compares)
//   hashlog PATH|off      each frame's state hash to PATH
//   log A,A,...|off       those RAM bytes each frame
//   watch A | trace A     the interpreter's store watch on that word / r3-r8 at that PC (rec off first)
//   rec on|off            the recompiled code (on by default)
//   models PATH           the scene's models now: viewport, address, place in the view, culling nodes above
//   hide NODE,...|none    leave out models under these culling nodes in pictures; show NODE,...: only those (none: all)
//   focus ADDR [dx dy dz] the camera's orbit centre: the first model at ADDR (+ an offset in the view's units)
//   orbit YAW PITCH DIST  pictures from a camera round the focus (degrees, view units); orbit off
//   shot NAME             run one frame with the 2D drawn, then the picture (2D, 3D, 2D): NAME.png
//   pic NAME [SCALE]      the 3D alone now (no frame run), over grey: NAME.png
//   tint NODE RGB         (look only) the models under NODE drawn with their colour times RGB (hex); tint off
//   time                  the time since the last time
#include "../src/machine/model3.h"
#include "../src/machine/romset.h"
#include "../src/machine/customize.h"
#include "../src/rec/ppc_rec.h"
#include "../src/host/png.h"
#include "../src/video/tilegen.h"
#include "../src/video/r3d_scene.h"
#include "../src/video/r3d_raster.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

static m3::Model3 board;
static ppcrec::Rec recompiler;
static video::TileGen tiles;
static video::SceneBuilder builder;
static video::Raster raster;
static bool rec_on = true, rec_built = false;
static std::map<std::string, std::vector<uint8_t>> states;
static FILE *hashlog = nullptr;
static std::vector<uint32_t> log_bytes;
static std::set<uint32_t> hide_nodes, show_nodes;
static std::map<uint32_t, uint32_t> tints;
static uint32_t focus_addr = 0;
static bool focus_vp = false;   // (focus vp NODE: the first model in that viewport)
static float focus_off[3] = {};
static int only_side = -1;            // (onlyside: the viewports of that side's fighter alone)
static uint32_t pic_bg = 0xFF707070u; // (bg RRGGBB: pic's background)
static bool orbit_on = false;
static bool midi_log = false;
static FILE *survey_f = nullptr;      // (survey PATH N: every N frames, each fighter's drawn models and their texture places)
static unsigned survey_every = 0;
static int survey_costume[2] = { -1, -1 };
static std::set<std::string> survey_seen;
static void survey_sample();
static void model_addrs(uint32_t node, std::vector<uint32_t> &out, int depth);
static std::map<std::string, std::vector<uint16_t>> saved_tex;
// (look only) texel rectangles recoloured in a copy of the texture RAM the pictures are drawn from: hue turned by deg,
// texels that look like skin (hue 5-50, saturation 0.15-0.75) or grey (saturation under 0.12) left alone
struct Recolour { int page, x, y, w, h; float deg; };
static std::vector<Recolour> recolours;
static std::vector<uint16_t> tex_copy;
static const uint16_t *texels_for_pictures()
{
	if (recolours.empty()) return board.tex_ram.data();
	tex_copy = board.tex_ram;
	for (const Recolour &r : recolours)
		for (int y = r.y; y < r.y + r.h && y < 1024; y++)
			for (int x = r.x; x < r.x + r.w && x < 2048; x++) {
				uint16_t &t = tex_copy[size_t(r.page * 1024 + y) * 2048 + size_t(x)];
				float R = ((t >> 10) & 31) / 31.0f, G = ((t >> 5) & 31) / 31.0f, B = (t & 31) / 31.0f;
				const float mx = std::max(R, std::max(G, B)), mn = std::min(R, std::min(G, B)), d = mx - mn;
				const float sat = mx > 0 ? d / mx : 0;
				float hue = 0;
				if (d > 0) hue = mx == R ? 60 * std::fmod((G - B) / d + 6, 6.0f) : mx == G ? 60 * ((B - R) / d + 2) : 60 * ((R - G) / d + 4);
				if (sat < 0.12f || (hue >= 5 && hue <= 50 && sat >= 0.15f && sat <= 0.75f)) continue;
				hue = std::fmod(hue + r.deg + 360, 360.0f);
				const float c = mx * sat, X = c * (1 - std::fabs(std::fmod(hue / 60, 2.0f) - 1)), m = mx - c;
				float rr = 0, gg = 0, bb = 0;
				const int k = int(hue / 60) % 6;
				if (k == 0) rr = c, gg = X; else if (k == 1) rr = X, gg = c; else if (k == 2) gg = c, bb = X;
				else if (k == 3) gg = X, bb = c; else if (k == 4) rr = X, bb = c; else rr = c, bb = X;
				t = uint16_t((t & 0x8000) | uint16_t(std::lround((rr + m) * 31)) << 10 | uint16_t(std::lround((gg + m) * 31)) << 5 | uint16_t(std::lround((bb + m) * 31)));
			}
	return tex_copy.data();
}
static float orbit_yaw = 0, orbit_pitch = 0, orbit_dist = 0;

struct HeldIn { bool *flag; uint64_t until; };   // until 0: held till released
static std::vector<HeldIn> held;
struct Rand { bool on = false; uint64_t state = 1, until = 0; bool dir[4] = {}, btn[4] = {}; };
static Rand rnd[2];

static bool *input_flag(const std::string &n)
{
	m3::Controls &c = board.controls;
	if (n.size() < 4 || n[0] != 'p' || (n[1] != '1' && n[1] != '2') || n[2] != '.') return nullptr;
	const int p = n[1] - '1';
	const std::string k = n.substr(3);
	if (k == "coin") return &c.coin[p];
	if (k == "start") return &c.start[p];
	if (k == "up") return &c.up[p];
	if (k == "down") return &c.down[p];
	if (k == "left") return &c.left[p];
	if (k == "right") return &c.right[p];
	if (k == "punch") return &c.punch[p];
	if (k == "kick") return &c.kick[p];
	if (k == "guard") return &c.guard[p];
	if (k == "escape") return &c.escape[p];
	return nullptr;
}

static uint64_t state_hash()
{
	static std::vector<uint8_t> s;
	board.save_state(s);
	uint64_t h = 1469598103934665603ull;
	for (size_t i = m3::Model3::STATE_HEADER; i < s.size(); i++) h = (h ^ s[i]) * 1099511628211ull;
	return h;
}

// The state's hash as the release's would be: Customize's program words and its RAM as the release has them (a look
// as made must change nothing else)
static uint64_t state_hash_x()
{
	std::vector<std::pair<size_t, uint32_t>> put;
	for (const auto &[a, was] : board.custom_words) {
		uint32_t &w = *reinterpret_cast<uint32_t *>(&board.ram[a]);
		put.push_back({ a, w });
		w = was;
	}
	std::vector<uint8_t> area;
	if (board.customize_on()) {
		area.assign(board.ram.begin() + m3::custom::CUSTOM_LO, board.ram.begin() + m3::custom::RAM_END);
		m3::custom::clear_ram(board);
	}
	const uint64_t h = state_hash();
	for (const auto &[a, v] : put) *reinterpret_cast<uint32_t *>(&board.ram[a]) = v;
	if (!area.empty()) {   // (Play as Dural's inside it kept as it was)
		std::copy(area.begin(), area.begin() + (m3::custom::DURAL_LO - m3::custom::CUSTOM_LO), board.ram.begin() + m3::custom::CUSTOM_LO);
		std::copy(area.begin() + (m3::custom::DURAL_HI - m3::custom::CUSTOM_LO), area.end(), board.ram.begin() + m3::custom::DURAL_HI);
	}
	return h;
}

static void ensure_rec()
{
	if (!rec_on) { board.cpu.rec = nullptr; return; }
	if (!rec_built) {
		std::vector<uint32_t> seeds(board.profile->map, board.profile->map + board.profile->map_count);
		ppcrec::Stats st;
		if (!recompiler.build(board.cpu, board.program_image(), seeds.data(), seeds.size(), &st)) {
			fprintf(stderr, "vf3study: the recompile failed\n");
			exit(1);
		}
		rec_built = true;
	}
	board.cpu.rec = &recompiler;
	recompiler.recount();
}

static void one_frame(bool draw_tiles)
{
	// inputs: the random players, then the held and pressed ones
	for (int p = 0; p < 2; p++) {
		Rand &r = rnd[p];
		if (!r.on) continue;
		if (board.frame >= r.until) {
			r.state = r.state * 6364136223846793005ull + 1442695040888963407ull;
			const uint32_t x = uint32_t(r.state >> 33);
			for (int i = 0; i < 4; i++) r.dir[i] = false, r.btn[i] = false;
			const int d = x % 9;   // none, or one of 8 directions
			if (d == 1 || d == 2 || d == 8) r.dir[0] = true;
			if (d >= 4 && d <= 6) r.dir[1] = true;
			if (d >= 6 && d <= 8) r.dir[2] = true;
			if (d >= 2 && d <= 4) r.dir[3] = true;
			for (int i = 0; i < 4; i++) r.btn[i] = ((x >> (8 + i * 3)) & 7) == 0;
			r.until = board.frame + 3 + ((x >> 24) % 12);
		}
		m3::Controls &c = board.controls;
		c.up[p] = r.dir[0]; c.down[p] = r.dir[1]; c.left[p] = r.dir[2]; c.right[p] = r.dir[3];
		c.punch[p] = r.btn[0]; c.kick[p] = r.btn[1]; c.guard[p] = r.btn[2]; c.escape[p] = r.btn[3];
	}
	for (size_t i = 0; i < held.size();) {
		if (held[i].until && board.frame >= held[i].until) { *held[i].flag = false; held.erase(held.begin() + long(i)); continue; }
		*held[i].flag = true;
		i++;
	}
	if (!log_bytes.empty()) {
		printf("bytes %llu", (unsigned long long)board.frame);
		for (uint32_t a : log_bytes) printf(" %u", board.ram[a ^ 3]);
		printf("\n");
	}
	if (draw_tiles) board.on_line = [](unsigned y) { if (y == 0) tiles.clear(); tiles.line(board, y); };
	else board.on_line = nullptr;
	board.run_frame();
	board.on_line = nullptr;
	if (midi_log && !board.midi.empty()) {
		printf("midi %llu", (unsigned long long)board.frame);
		for (uint8_t m : board.midi) printf(" %02X", m);
		printf("\n");
	}
	board.midi.clear();
	if (survey_f && survey_every && board.frame % survey_every == 0) survey_sample();
	if (hashlog) fprintf(hashlog, "%llu %016llx\n", (unsigned long long)board.frame, (unsigned long long)state_hash());
	if (board.cpu.s.fatal) {
		fprintf(stderr, "vf3study: frame %llu: CPU stopped: %s\n", (unsigned long long)board.frame, board.cpu.fatal_message);
		exit(1);
	}
}

static uint32_t peek(uint32_t a, int bytes)
{
	uint32_t v = 0;
	for (int i = 0; i < bytes; i++) v = v << 8 | board.ram[(a + i) ^ 3];
	return v;
}
static void poke(uint32_t a, uint32_t v, int bytes)
{
	for (int i = bytes; i-- > 0; v >>= 8) board.ram[(a + i) ^ 3] = uint8_t(v);
	if (a < board.profile->program_size && board.cpu.rec) recompiler.recount();   // (the program's words: native code rechecks)
}

// the culling nodes' filters and the camera, on a scene built now
static void filter_scene(video::Scene &sc)
{
	if (only_side >= 0) {   // (each side's polygon RAM: from its load list's first place to the next one's, as the preview's)
		uint32_t first[3] = { 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF };
		for (int p = 0; p < 3; p++)
			for (uint32_t e = 0x13F000 + 0x500 * uint32_t(p), k = 0; k < 0xA0; k++, e += 8) {
				const uint32_t head = peek(e, 4), place = peek(e + 4, 4);
				if (head >> 16 == 0xFFFF || !place || place >= 0x100000) break;
				first[p] = std::min(first[p], place);
			}
		const uint32_t from = first[only_side], to = only_side ? (first[2] == 0xFFFFFFFF ? 0x100000u : first[2]) : first[1];
		for (auto &vp : sc.viewports) {
			bool mine = false;
			for (auto &m : vp.models) mine = mine || (m.addr >= from && m.addr < to);
			if (!mine) vp.models.clear();
		}
	}
	for (auto &vp : sc.viewports) {
		std::vector<video::Model> keep;
		for (auto &m : vp.models) {
			bool under_hide = false, under_show = show_nodes.empty();
			for (int i = 0; i < m.ndepth && i < 8; i++) {
				if (hide_nodes.count(m.nodes[i])) under_hide = true;
				if (show_nodes.count(m.nodes[i])) under_show = true;
			}
			if (show_nodes.count(m.addr)) under_show = true;
			if (hide_nodes.count(m.addr)) under_hide = true;
			if (!under_hide && under_show) keep.push_back(m);
		}
		vp.models.swap(keep);
		if (!tints.empty())
			for (auto &m : vp.models)
				for (int i = 0; i < m.ndepth && i < 8; i++) {
					auto it = tints.find(m.nodes[i]);
					if (it == tints.end()) continue;
					auto copy = std::make_shared<std::vector<video::Mesh>>(*m.meshes);
					const uint32_t t = it->second;
					for (auto &me : *copy)
						for (auto &v : me.verts) {
							v.colour[0] = uint8_t(v.colour[0] * ((t >> 16) & 255) / 255);
							v.colour[1] = uint8_t(v.colour[1] * ((t >> 8) & 255) / 255);
							v.colour[2] = uint8_t(v.colour[2] * (t & 255) / 255);
						}
					m.meshes = copy;
					break;
				}
	}
	if (!orbit_on) return;
	// the focus: the first model at focus_addr in any viewport (every fighter part is a viewport of its own, all in the
	// same view space); the same camera then for every viewport
	const video::Model *f = nullptr;
	for (auto &vp : sc.viewports) { for (auto &m : vp.models) if (focus_vp ? (m.ndepth > 0 && m.nodes[0] == focus_addr) : m.addr == focus_addr) { f = &m; break; } if (f) break; }
	if (!f) { fprintf(stderr, "focus %06X not in the scene\n", focus_addr); return; }
	float c[3] = { f->matrix.m[12], f->matrix.m[13], f->matrix.m[14] };
	for (int k = 0; k < 3; k++) c[k] += focus_off[k];
	const float y = orbit_yaw * 3.14159265f / 180, p = orbit_pitch * 3.14159265f / 180;
	video::Mat4 t = video::Mat4::identity(), ry = video::Mat4::identity(), rx = video::Mat4::identity(), back = video::Mat4::identity();
	t.m[12] = -c[0]; t.m[13] = -c[1]; t.m[14] = -c[2];
	ry.m[0] = std::cos(y); ry.m[8] = std::sin(y); ry.m[2] = -std::sin(y); ry.m[10] = std::cos(y);
	rx.m[5] = std::cos(p); rx.m[9] = -std::sin(p); rx.m[6] = std::sin(p); rx.m[10] = std::cos(p);
	back.m[14] = -orbit_dist;
	const video::Mat4 cam = back * rx * ry * t;
	for (auto &vp : sc.viewports)
		for (auto &m : vp.models) m.matrix = cam * m.matrix;
}

static void survey_sample()
{
	std::map<uint32_t, std::pair<int, uint32_t>> listed;   // (place: side, id)
	uint32_t first[3] = { 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF };
	for (int p = 0; p < 3; p++)
		for (uint32_t e = 0x13F000 + 0x500 * uint32_t(p), k = 0; k < 0xA0; k++, e += 8) {
			const uint32_t head = peek(e, 4), place = peek(e + 4, 4);
			if (head >> 16 == 0xFFFF || !place || place >= 0x100000) break;
			first[p] = std::min(first[p], place);
			listed[place] = { p, head >> 16 };
		}
	std::map<uint32_t, std::string> by_dir;   // (polygon RAM address: the model ids whose nodes reach it, by the RAM directory 0x1E0A54)
	for (uint32_t id = 0; id < 0x2000; id++) {
		const uint32_t node = peek(0x1E0A54 + 4 * id, 4);
		if (!node || node >= 0x1000000) continue;
		std::vector<uint32_t> v;
		model_addrs(node, v, 0);
		char t[16];
		snprintf(t, sizeof t, "%X", id);
		for (uint32_t a : v) { std::string &x = by_dir[a]; x += x.empty() ? "" : "/"; x += t; }
	}
	int now[2];
	for (int p = 0; p < 2; p++) now[p] = int(peek(peek(0x102108 + 4 * uint32_t(p), 4) + 0x70, 1));
	video::Scene sc;
	builder.build(board, sc);
	for (auto &vp : sc.viewports)
		for (auto &m : vp.models) {
			int side = -1;
			if (m.addr >= first[0] && m.addr < first[1]) side = 0;
			else if (m.addr >= first[1] && m.addr < (first[2] == 0xFFFFFFFF ? 0x100000u : first[2])) side = 1;
			if (side < 0 || now[side] != survey_costume[side]) continue;
			char buf[256];
			auto it = listed.upper_bound(m.addr);
			if (it != listed.begin()) { --it; if (m.addr >= it->first + board.peek32(0xFFA10000 + 8 * it->second.second)) it = listed.end(); }
			else it = listed.end();
			size_t nv = 0;
			for (auto &me : *m.meshes) nv += me.verts.size();
			if (it != listed.end()) snprintf(buf, sizeof buf, "%d %d L %X +%X", side, now[side], it->second.second, m.addr - it->first);
			else if (auto d = by_dir.find(m.addr); d != by_dir.end()) snprintf(buf, sizeof buf, "%d %d D %s v%zu @%06X", side, now[side], d->second.c_str(), nv / 3, m.addr);
			else snprintf(buf, sizeof buf, "%d %d O %06X v%zu", side, now[side], m.addr, nv / 3);
			std::string line = buf;
			for (auto &me : *m.meshes) {
				bool flat = true;   // (an emptied model's: every corner at 0, nothing drawn)
				for (auto &v : me.verts) if (v.pos[0] != 0 || v.pos[1] != 0 || v.pos[2] != 0) { flat = false; break; }
				if (me.textured && !flat) { snprintf(buf, sizeof buf, " %d,%d,%dx%d,p%d", me.x, me.y, me.width, me.height, me.page ^ m.page); line += buf; }
			}
			survey_seen.insert(line);
		}
}

static void write_rgba(const std::string &path, std::vector<uint32_t> &px, int w, int h)
{
	write_png(path.c_str(), px.data(), w, h);
}

static int retex(uint32_t at, int x0, int y0, int x1, int y1)
{
	static const int shared[16] = { 0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4 };
	int moved = 0;
	for (int guard = 0; guard < 100000 && at + 7 <= board.poly_ram.size(); guard++) {
		uint32_t *h = &board.poly_ram[at];
		if (h[6] == 0) break;
		if (h[6] & 0x400) {
			int x = 32 * (((h[4] & 0x1F) << 1) | ((h[5] >> 7) & 1)), y = 32 * (h[5] & 0x1F);
			if (x >= x0 && x < x0 + 256 && y >= y0 && y < y0 + 256) {
				x += x1 - x0; y += y1 - y0;
				const uint32_t xi = uint32_t(x / 32), yi = uint32_t(y / 32);
				h[4] = (h[4] & ~0x1Fu) | (xi >> 1);
				h[5] = (h[5] & ~0x9Fu) | ((xi & 1) << 7) | (yi & 0x1F);
				moved++;
			}
		}
		const int cnt = (h[0] & 0x40) ? 4 : 3;
		const bool last = h[1] & 4;
		at += uint32_t(7 + (cnt - shared[h[0] & 0xF]) * 4);
		if (last) break;
	}
	return moved;
}

// the polygon RAM models under a low culling RAM node (its child and the child's siblings)
static void model_addrs(uint32_t node, std::vector<uint32_t> &out, int depth)
{
	if (depth > 6 || node >= board.cull_lo.size() - 8) return;
	const uint32_t w5 = board.cull_lo[node + 5];
	if ((w5 >> 24) & 1) { if ((w5 & 0xFFFFFF) < 0x100000) out.push_back(w5 & 0xFFFFFF); }
	else if (w5 & 0xFFFFFF) {
		for (uint32_t n = w5 & 0xFFFFFF, k = 0; n && k < 32; k++) {
			model_addrs(n, out, depth + 1);
			const uint32_t sib = board.cull_lo[n + 6];
			if (!sib || (sib & 0x1000000) || (sib & 0xFFFFFF) == n) break;
			n = sib & 0xFFFFFF;
		}
	}
}

static std::vector<std::string> split(const std::string &s)
{
	std::vector<std::string> v;
	std::istringstream is(s);
	std::string w;
	while (is >> w) v.push_back(w);
	return v;
}

static std::set<uint32_t> hex_list(const std::string &s)
{
	std::set<uint32_t> r;
	if (s == "none") return r;
	for (size_t i = 0; i < s.size();) {
		size_t j = s.find(',', i);
		if (j == std::string::npos) j = s.size();
		r.insert(uint32_t(strtoul(s.substr(i, j - i).c_str(), nullptr, 16)));
		i = j + 1;
	}
	return r;
}

int main(int argc, char **argv)
{
	if (argc < 2) { fprintf(stderr, "usage: vf3study <vf3.zip> [commands]\n"); return 2; }
	if (const char *set = getenv("VF3_SET"))
		if (!(board.profile = m3::find_profile(set))) { fprintf(stderr, "no such set %s\n", set); return 2; }
	std::string error;
	if (!board.load(argv[1], error)) { fprintf(stderr, "vf3study: %s\n", error.c_str()); return 1; }
	if (getenv("VF3_DURAL") && atoi(getenv("VF3_DURAL"))) board.set_dural(true, true);
	FILE *in = argc > 2 ? fopen(argv[2], "r") : stdin;
	if (!in) { fprintf(stderr, "can't read %s\n", argv[2]); return 1; }
	raster.resize(video::W, video::H);
	auto tlast = std::chrono::steady_clock::now();
	char line[4096];
	while (fgets(line, sizeof line, in)) {
		std::string l = line;
		if (size_t h = l.find('#'); h != std::string::npos) l.resize(h);
		auto a = split(l);
		if (a.empty()) continue;
		const std::string &c = a[0];
		auto num = [&](size_t i, unsigned long d = 0) { return i < a.size() ? strtoul(a[i].c_str(), nullptr, 0) : d; };
		auto hex = [&](size_t i) { return i < a.size() ? uint32_t(strtoul(a[i].c_str(), nullptr, 16)) : 0u; };
		if (c == "boot") {
			board.reset();
			if (board.hide_free_play_text() != 2) fprintf(stderr, "FREE PLAY notices stay\n");
			for (int i = 0; i < 300 && board.coin_setting() < 0; i++) board.run_frame();
			if (!board.set_coin_setting(m3::Model3::COIN_FREE_PLAY) && !board.free_play()) fprintf(stderr, "couldn't set FREE PLAY\n");
			board.reset();
			ensure_rec();
			const uint64_t to = num(1, 1290);
			while (board.frame < to) one_frame(false);
		} else if (c == "run") {
			ensure_rec();
			for (unsigned long i = 0, n = num(1); i < n; i++) one_frame(false);
		} else if (c == "press" || c == "hold") {
			bool *f = input_flag(a.size() > 1 ? a[1] : "");
			if (!f) { fprintf(stderr, "no input %s\n", l.c_str()); continue; }
			held.push_back({ f, c == "hold" ? 0 : board.frame + num(2, 6) });
		} else if (c == "release") {
			bool *f = input_flag(a.size() > 1 ? a[1] : "");
			for (size_t i = 0; i < held.size();) if (held[i].flag == f) held.erase(held.begin() + long(i)); else i++;
			if (f) *f = false;
		} else if (c == "random") {
			const int p = a.size() > 1 && a[1] == "p2";
			if (a.size() > 2 && a[2] == "off") {
				rnd[p] = Rand();
				m3::Controls &k = board.controls;
				k.up[p] = k.down[p] = k.left[p] = k.right[p] = k.punch[p] = k.kick[p] = k.guard[p] = k.escape[p] = false;
			} else { rnd[p].on = true; rnd[p].state = num(2, 1); rnd[p].until = 0; }
		} else if (c == "save" || c == "savefile") {
			board.save_state(states[a[1]]);
			if (c == "savefile") { FILE *f = fopen(a[2].c_str(), "wb"); fwrite(states[a[1]].data(), 1, states[a[1]].size(), f); fclose(f); }
		} else if (c == "load" || c == "loadfile") {
			if (c == "loadfile") {
				std::ifstream f(a[2], std::ios::binary);
				states[a[1]].assign(std::istreambuf_iterator<char>(f), {});
			}
			auto it = states.find(a[1]);
			if (it == states.end() || !board.load_state(it->second.data(), it->second.size())) { fprintf(stderr, "can't load %s\n", a[1].c_str()); return 1; }
			held.clear();
			if (board.customize_on()) board.set_customize(true, true);   // (a state from before the patches: its program patched again)
			ensure_rec();
		} else if (c == "poke8" || c == "poke16" || c == "poke32") {
			poke(hex(1), uint32_t(strtoul(a[2].c_str(), nullptr, 16)), c == "poke8" ? 1 : c == "poke16" ? 2 : 4);
		} else if (c == "pokef") {
			float f = float(atof(a[2].c_str()));
			uint32_t v;
			memcpy(&v, &f, 4);
			poke(hex(1), v, 4);
		} else if (c == "peek8" || c == "peek16" || c == "peek32") {
			const int n = c == "peek8" ? 1 : c == "peek16" ? 2 : 4;
			printf("%s %06X = %0*X\n", c.c_str(), hex(1), n * 2, peek(hex(1), n));
		} else if (c == "peekf") {
			uint32_t v = peek(hex(1), 4);
			float f;
			memcpy(&f, &v, 4);
			printf("peekf %06X = %g\n", hex(1), f);
		} else if (c == "copy") {
			std::vector<uint8_t> b(num(3));
			for (size_t i = 0; i < b.size(); i++) b[i] = uint8_t(peek(hex(2) + uint32_t(i), 1));
			for (size_t i = 0; i < b.size(); i++) board.ram[(hex(1) + i) ^ 3] = b[i];
			if (board.cpu.rec) recompiler.recount();
		} else if (c == "dump") {
			FILE *f = fopen(a[3].c_str(), "wb");
			for (uint32_t i = 0, n = uint32_t(num(2)); i < n; i++) fputc(int(peek(hex(1) + i, 1)), f);
			fclose(f);
		} else if (c == "crom" || c == "banked") {   // ROM bytes as the PowerPC reads them (offsets into the fixed CROM or the banked CROM)
			const std::vector<uint8_t> &r = c == "crom" ? board.crom : board.banked;
			FILE *f = fopen(a[3].c_str(), "wb");
			for (uint32_t i = 0, n = uint32_t(num(2)); i < n && hex(1) + i < r.size(); i++) fputc(r[(hex(1) + i) ^ 3], f);
			fclose(f);
		} else if (c == "cpoke32" || c == "cpoke16" || c == "cpoke8") {   // the fixed CROM (offset or 0xFF800000 on): ROM, so not in a save state
			const int n = c == "cpoke32" ? 4 : c == "cpoke16" ? 2 : 1;
			uint32_t at = hex(1) & 0x7FFFFF, v = hex(2);
			for (int i = n; i-- > 0; v >>= 8) board.crom[(at + uint32_t(i)) ^ 3] = uint8_t(v);
		} else if (c == "cpeek32") {
			uint32_t at = hex(1) & 0x7FFFFF, v = 0;
			for (int i = 0; i < 4; i++) v = v << 8 | board.crom[(at + uint32_t(i)) ^ 3];
			printf("cpeek32 %06X = %08X\n", at, v);
		} else if (c == "cull" || c == "poly") {   // culling RAM (word address; 0x800000 on the high) / polygon RAM words
			const uint32_t at = hex(1);
			const unsigned n = unsigned(num(2, 8));
			printf("%s %06X:", c.c_str(), at);
			for (unsigned i = 0; i < n; i++) {
				uint32_t v = 0;
				if (c == "poly") v = at + i < board.poly_ram.size() ? board.poly_ram[at + i] : 0;
				else if (at >= 0x800000) v = at - 0x800000 + i < board.cull_hi.size() ? board.cull_hi[at - 0x800000 + i] : 0;
				else v = at + i < board.cull_lo.size() ? board.cull_lo[at + i] : 0;
				printf(" %08X", v);
			}
			printf("\n");
		} else if (c == "ramhash") {   // ramhash A B: FNV-1a of RAM [A, B) as the PowerPC sees it
			uint64_t h = 1469598103934665603ull;
			for (uint32_t x = hex(1); x < hex(2); x++) h = (h ^ board.ram[x ^ 3]) * 1099511628211ull;
			printf("ramhash %06X-%06X %016llX frame %llu\n", hex(1), hex(2), (unsigned long long)h, (unsigned long long)board.frame);
		} else if (c == "hashx") {   // the state's hash with Customize's words and RAM as the release's
			printf("hashx %016llX frame %llu\n", (unsigned long long)state_hash_x(), (unsigned long long)board.frame);
		} else if (c == "hash") {
			printf("hash %llu %016llx\n", (unsigned long long)board.frame, (unsigned long long)state_hash());
		} else if (c == "hashlog") {
			if (hashlog) fclose(hashlog), hashlog = nullptr;
			if (a[1] != "off") hashlog = fopen(a[1].c_str(), "w");
		} else if (c == "log") {
			log_bytes.clear();
			if (a[1] != "off") for (uint32_t v : hex_list(a[1])) log_bytes.push_back(v);
		} else if (c == "watch" || c == "trace") {
			if (c == "watch") board.cpu.watch = hex(1) & ~3u; else board.cpu.trace_pc = hex(1);

		} else if (c == "recolour") {   // recolour PAGE,X,Y,W,H DEG (look only) | recolour off
			if (a[1] == "off") recolours.clear();
			else { Recolour r{}; sscanf(a[1].c_str(), "%d,%d,%d,%d,%d", &r.page, &r.x, &r.y, &r.w, &r.h); r.deg = float(atof(a[2].c_str())); recolours.push_back(r); }
		} else if (c == "savetex") {   // savetex NAME: a copy of the texture RAM now
			saved_tex[a[1]] = board.tex_ram;
		} else if (c == "copytex") {   // copytex NAME PAGE SX SY DX DY W H: a rect of a saved texture RAM into the board's (game state: the texture RAM)
			const std::vector<uint16_t> &src = saved_tex[a[1]];
			int pg = int(num(2)), sx = int(num(3)), sy = int(num(4)), dx = int(num(5)), dy = int(num(6)), w = int(num(7)), h = int(num(8));
			for (int y = 0; y < h; y++)
				for (int x = 0; x < w; x++)
					board.tex_ram[size_t(pg * 1024 + dy + y) * 2048 + size_t(dx + x)] = src[size_t(pg * 1024 + sy + y) * 2048 + size_t(sx + x)];
			board.tex_uploads.push_back({ unsigned(dx), unsigned(pg * 1024 + dy), unsigned(w), unsigned(h) });
			board.tex_serial++;
		} else if (c == "retex") {   // retex POLYADDR X0 Y0 X1 Y1: the model's textured polygons placed in the 256x256 tile at X0,Y0 moved to X1,Y1
			printf("retex: %d polygons moved\n", retex(hex(1), int(num(2)), int(num(3)), int(num(4)), int(num(5))));
		} else if (c == "retexid") {   // retexid MODELID X0 Y0 X1 Y1: the same for each model under the model id's culling node (the RAM directory 0x1E0A54)
			std::vector<uint32_t> models;
			model_addrs(peek(0x1E0A54 + 4 * hex(1), 4), models, 0);
			int moved = 0;
			for (uint32_t m : models) moved += retex(m, int(num(2)), int(num(3)), int(num(4)), int(num(5)));
			printf("retexid %X: %zu models, %d polygons moved\n", hex(1), models.size(), moved);
		} else if (c == "texhalf") {   // texhalf PAGE X Y W H: the rect at half detail (each 2x2 of 1555 texels averaged), as a half-size copy would draw
			int pg = int(num(1)), x0 = int(num(2)), y0 = int(num(3)), w = int(num(4)), h = int(num(5));
			auto at = [&](int x, int y) -> uint16_t & { return board.tex_ram[size_t(pg * 1024 + y) * 2048 + size_t(x)]; };
			for (int y = y0; y + 1 < y0 + h; y += 2)
				for (int x = x0; x + 1 < x0 + w; x += 2) {
					unsigned r = 0, g = 0, bl = 0, al = 0;
					for (int k = 0; k < 4; k++) {
						const uint16_t t = at(x + (k & 1), y + (k >> 1));
						r += t >> 10 & 31, g += t >> 5 & 31, bl += t & 31, al += t >> 15;
					}
					const uint16_t v = uint16_t((al >= 2 ? 0x8000 : 0) | ((r + 2) / 4) << 10 | ((g + 2) / 4) << 5 | ((bl + 2) / 4));
					for (int k = 0; k < 4; k++) at(x + (k & 1), y + (k >> 1)) = v;
				}
			board.tex_uploads.push_back({ unsigned(x0), unsigned(pg * 1024 + y0), unsigned(w), unsigned(h) });
			board.tex_serial++;
		} else if (c == "texdump") {   // texdump PAGE X Y W H PATH: texels, 16-bit little-endian, row by row
			int pg = int(num(1)), x0 = int(num(2)), y0 = int(num(3)), w = int(num(4)), h = int(num(5));
			FILE *f = fopen(a[6].c_str(), "wb");
			for (int y = y0; y < y0 + h; y++) fwrite(&board.tex_ram[size_t(pg * 1024 + y) * 2048 + size_t(x0)], 2, size_t(w), f);
			fclose(f);
		} else if (c == "bpoke8") {   // the backup RAM (Model3::backup's index, as vf3run's "b" pokes)
			if (hex(1) < board.backup.size()) board.backup[hex(1)] = uint8_t(hex(2));
		} else if (c == "texlog") {
			board.study_tex_log = a[1] == "on";
		} else if (c == "midilog") {
			midi_log = a[1] == "on";
		} else if (c == "cullwatch") {
			board.study_cull_watch = hex(1);
		} else if (c == "rec") {
			rec_on = a[1] == "on";
			ensure_rec();
		} else if (c == "models") {
			video::Scene sc;
			builder.build(board, sc);
			FILE *f = fopen(a[1].c_str(), "w");
			for (size_t v = 0; v < sc.viewports.size(); v++)
				for (auto &m : sc.viewports[v].models) {
					size_t nv = 0;
					for (auto &me : *m.meshes) nv += me.verts.size();
					fprintf(f, "%zu %06X %8.0f %8.0f %8.0f v%zu d%d", v, m.addr, m.matrix.m[12], m.matrix.m[13], m.matrix.m[14], nv / 3, m.ndepth);
					for (int i = 0; i < m.ndepth && i < 8; i++) fprintf(f, " %06X", m.nodes[i]);
					fprintf(f, " |");
					for (auto &me : *m.meshes)
						if (me.textured) fprintf(f, " t%d,%d,%dx%d,p%d%s", me.x, me.y, me.width, me.height, me.page ^ m.page, me.format ? (",f" + std::to_string(me.format)).c_str() : "");
						else fprintf(f, " c%02X%02X%02X", me.verts[0].colour[0], me.verts[0].colour[1], me.verts[0].colour[2]);
					fprintf(f, "\n");
				}
			fclose(f);
		} else if (c == "hide") {
			hide_nodes = hex_list(a[1]);
		} else if (c == "show") {
			show_nodes = hex_list(a[1]);
		} else if (c == "tint") {
			if (a[1] == "off") tints.clear(); else tints[hex(1)] = hex(2);
		} else if (c == "focus") {
			focus_vp = a[1] == "vp";
			if (focus_vp) a.erase(a.begin() + 1);
			focus_addr = hex(1);
			for (int k = 0; k < 3; k++) focus_off[k] = a.size() > 2 + size_t(k) ? float(atof(a[2 + k].c_str())) : 0;
		} else if (c == "orbit") {
			if (a[1] == "off") orbit_on = false;
			else orbit_on = true, orbit_yaw = float(atof(a[1].c_str())), orbit_pitch = float(atof(a[2].c_str())), orbit_dist = float(atof(a[3].c_str()));
		} else if (c == "shot") {
			ensure_rec();
			one_frame(true);
			video::Scene sc;
			builder.build(board, sc);
			filter_scene(sc);
			raster.resize(video::W, video::H);
			raster.render(sc, texels_for_pictures());
			std::vector<uint32_t> below, above, pic(size_t(video::W) * video::H);
			tiles.aligned(below, above);
			for (size_t i = 0; i < pic.size(); i++) pic[i] = (below[i] >> 24) ? below[i] : 0xFF000000u;
			raster.compose(pic.data(), pic.data());
			if (!orbit_on) for (size_t i = 0; i < pic.size(); i++) if (above[i] >> 24) pic[i] = above[i];
			write_rgba(a[1] + ".png", pic, video::W, video::H);
		} else if (c == "pic") {
			const auto t0 = std::chrono::steady_clock::now();
			video::Scene sc;
			builder.build(board, sc);
			filter_scene(sc);
			const int k = int(num(2, 1));
			static video::Raster big;
			big.resize(video::W * k, video::H * k);
			big.render(sc, texels_for_pictures());
			std::vector<uint32_t> o(size_t(big.width()) * big.height(), pic_bg);
			big.compose(o.data(), o.data());
			const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
			write_rgba(a[1] + ".png", o, big.width(), big.height());
			printf("pic %s: scene and render %.1f ms\n", a[1].c_str(), ms);
		} else if (c == "headpieces") {   // headpieces COSTUME: the pieces emptied under another's head (tests)
			for (const std::string &x : m3::custom::head_pieces_list(board, int(num(1)))) printf("headpiece %lu: %s\n", num(1), x.c_str());
		} else if (c == "modeltex") {   // modeltex ID,ID,...: each model's texture places (tests)
			std::vector<uint16_t> ids;
			for (uint32_t v : hex_list(a[1])) ids.push_back(uint16_t(v));
			for (const std::string &x : m3::custom::head_pieces_list(board, -1, &ids)) printf("model %s\n", x.c_str());
		} else if (c == "onlyside") {   // onlyside 0|1|off: pictures of that side's fighter's viewports alone
			only_side = a.size() > 1 && a[1] != "off" ? int(num(1) & 1) : -1;
		} else if (c == "bg") {   // bg RRGGBB: pic's background
			const uint32_t v = uint32_t(strtoul(a[1].c_str(), nullptr, 16));
			pic_bg = 0xFF000000u | (v & 0xFF) << 16 | (v & 0xFF00) | (v >> 16 & 0xFF);
		} else if (c == "time") {
			const auto t = std::chrono::steady_clock::now();
			printf("time %.1f ms (frame %llu)\n", std::chrono::duration<double, std::milli>(t - tlast).count(), (unsigned long long)board.frame);
			tlast = t;
		} else if (c == "echo") {
			printf("%s\n", l.c_str() + 5);
		} else if (c == "dural") {   // dural on|off: Play as Dural's patches, live (as Customize's preview has them)
			const int n = board.set_dural(a.size() > 1 && a[1] == "on", true);
			printf("dural %s: %d words\n", a.size() > 1 ? a[1].c_str() : "?", n);
			rec_built = false;
			if (rec_on) ensure_rec();
		} else if (c == "versus") {   // versus N: the versus count (vf3_netplay's set_versus_count: the stage)
			uint32_t v = uint32_t(num(1));
			if (board.profile->versus_count) memcpy(board.ram.data() + board.profile->versus_count, &v, 4);
		} else if (c == "custom") {   // custom on|off: Customize's patches, live (the program in RAM and the CROM); the recompiled code made again
			const int n = board.set_customize(a.size() > 1 && a[1] == "on", true);
			printf("custom %s: %d words\n", a.size() > 1 ? a[1].c_str() : "?", n);
			rec_built = false;
			if (rec_on) ensure_rec();
		} else if (c == "look") {   // look SIDE FIGHTER [moves=N] [outfit=N] [clothes=RRGGBB] [skin=RRGGBB] [hair=RRGGBB]: that side's look for the fighter (others kept)
			static fighter_look::Look L[2][fighter_look::FIGHTERS];
			const int side = int(num(1)) & 1, f = int(num(2));
			if (f >= 0 && f < fighter_look::FIGHTERS) {
				fighter_look::Look l;
				for (size_t i = 3; i < a.size(); i++) {
					const size_t eq = a[i].find('=');
					if (eq == std::string::npos) continue;
					const std::string k = a[i].substr(0, eq);
					const unsigned long v = strtoul(a[i].c_str() + eq + 1, nullptr, k == "moves" || k == "outfit" || k == "voice" ? 10 : 16);
					if (k == "moves") l.moves = int8_t(v);
					else if (k == "head") l.head = int8_t(strtoul(a[i].c_str() + eq + 1, nullptr, 10));
					else if (k == "upper") l.upper = int8_t(strtoul(a[i].c_str() + eq + 1, nullptr, 10));
					else if (k == "lower") l.lower = int8_t(strtoul(a[i].c_str() + eq + 1, nullptr, 10));
					else if (k == "voice") l.voice = int8_t(v);
					else if (k == "outfit") l.outfit = int8_t(v);
					else if (k == "clothes") l.clothes = fighter_look::rgb15(uint32_t(v));
					else if (k == "skin") l.skin = fighter_look::rgb15(uint32_t(v));
					else if (k == "hair") l.hair = fighter_look::rgb15(uint32_t(v));
				}
				L[side][f] = l;
			}
			m3::custom::write_looks(board, side, L[side], !(a.size() > 3 && a.back() == "staged"));   // (worn at once, unless "staged": then from the side's next pick)
		} else if (c == "focushead") {   // focushead SIDE [dx dy dz]: the orbit's centre the side's head mesh (its record's id, found in the side's load list)
			const uint32_t obj = peek(0x102108 + 4 * uint32_t(num(1) & 1), 4);
			const uint32_t id = peek(obj + (board.profile && strcmp(board.profile->set, "vf3tb") == 0 ? 0x1EB2 : 0x1ECE), 2);
			focus_addr = 0;
			for (uint32_t e = 0x13F000 + 0x500 * uint32_t(num(1) & 1), k = 0; k < 0xA0; k++, e += 8)
				if (peek(e, 2) == id) { focus_addr = peek(e + 4, 4); break; }
			focus_vp = false;
			for (int k = 0; k < 3; k++) focus_off[k] = a.size() > 2 + size_t(k) ? float(atof(a[2 + k].c_str())) : 0;
			printf("focushead %lu: mesh %X at %06X\n", num(1), id, focus_addr);
		} else if (c == "headfit") {   // headfit BODY HEAD: whether a costume's head goes on another's body (and why not)
			const std::string why = m3::custom::head_refusal(board, int(num(1)), int(num(2)));
			printf("headfit %d %d: %s\n", int(num(1)), int(num(2)), why.empty() ? "fits" : why.c_str());
		} else if (c == "partsfit") {   // partsfit BODY HEAD UPPER LOWER (-1 own): whether a look's parts go on a body
			const int v[4] = { int(strtol(a[1].c_str(), nullptr, 10)), int(strtol(a[2].c_str(), nullptr, 10)), int(strtol(a[3].c_str(), nullptr, 10)), int(strtol(a[4].c_str(), nullptr, 10)) };
			const m3::custom::Refusal r = m3::custom::parts_refusal_of(board, v[0], v[1], v[2], v[3]);
			printf("partsfit %d %d %d %d: %s (reason %d, fighter %d)\n", v[0], v[1], v[2], v[3], r.empty() ? "fits" : r.why.c_str(), int(r.code), r.fighter);
		} else if (c == "noloks" || c == "nolooks") {
			m3::custom::clear_looks(board);
		} else if (c == "hairmap") {   // hairmap C PATH: the costume's head's classes and texels (head_classes_dump)
			printf("hairmap %lu: %s\n", num(1), m3::custom::head_classes_dump(board, int(num(1)), a[2].c_str()) ? "ok" : "none");
		} else if (c == "rects") {   // rects C: the colours' groups' texture places (logical)
			for (const std::string &x : m3::custom::rect_groups(board, int(num(1)))) printf("rect %lu %s\n", num(1), x.c_str());
		} else if (c == "planall") {   // planall: every costume's head on every body, the plans (VF3_PLAN_DEBUG's lines) and refusals
			setenv("VF3_PLAN_DEBUG", "1", 1);
			for (int B = 0; B < 26; B++)
				for (int H = 0; H < 26; H++) {
					if (H == B) continue;
					fprintf(stderr, "pair %d %d\n", B, H);
					const std::string why = m3::custom::parts_refusal(board, B, H, -1, -1);
					fprintf(stderr, "fit %d %d: %s\n", B, H, why.empty() ? "fits" : why.c_str());
				}
		} else if (c == "dir") {   // dir ID,ID: each model id's culling node (the RAM directory) and the polygon RAM models under it
			for (uint32_t id : hex_list(a[1])) {
				const uint32_t node = peek(0x1E0A54 + 4 * id, 4);
				std::vector<uint32_t> v;
				if (node && node < 0x1000000) model_addrs(node, v, 0);
				printf("dir %X: node %06X", id, node);
				for (uint32_t x : v) printf(" %06X", x);
				printf("\n");
			}
		} else if (c == "lists") {   // lists: each costume's lists A and B
			for (int k = 0; k < 26; k++) { printf("lists %d", k); for (uint16_t id : m3::custom::load_lists(board, k)) printf(" %X", id); printf("\n"); }
		} else if (c == "survey") {   // survey PATH N | survey off: each fighter's drawn models (listed: L id, else O addr) and their textures
			if (survey_f) { for (const std::string &x : survey_seen) fprintf(survey_f, "%s\n", x.c_str()); fclose(survey_f); survey_f = nullptr; survey_seen.clear(); }
			if (a[1] != "off") {
				survey_f = fopen(a[1].c_str(), "w");
				survey_every = unsigned(num(2, 3));
				for (int p = 0; p < 2; p++) survey_costume[p] = int(peek(peek(0x102108 + 4 * uint32_t(p), 4) + 0x70, 1));
				fprintf(survey_f, "costumes %d %d\n", survey_costume[0], survey_costume[1]);
			}
		} else if (c == "quit") {
			break;
		} else {
			fprintf(stderr, "vf3study: unknown command %s\n", c.c_str());
		}
		fflush(stdout);
	}
	return 0;
}
