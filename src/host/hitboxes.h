// Practice's Hitboxes: the game's own collision spheres drawn over the fight (display only: read from the board's RAM
// and CROM, never written; Practice is never on online). Revision D's and Team Battle's fight code (the same records
// and table in both; Revision D's addresses here, Team Battle's in brackets):
//   0x125D0 [0x14900] each frame, for both fighters (r14 one, r15 the other): every one of a fighter's 28 spheres
//           tested against every one of the other's, each sphere swept from where it was (its record's +0x1080, a
//           pointer to 28 points) to where it is (+0x107C): the pair touch if the gap between the two moving centres
//           comes within the radii's sum during the frame. A fighter's radii are its record's +0xF9C (28 floats, the
//           code's own: the fighter's table, its attacking limb's scaled by 1.2); the points are in metres, the
//           3D's world 2048 times that, z turned (x, y, -z). Each of the attacker's spheres gets a word, +0x100C + 4i:
//           the other's spheres it touched (bit 31 - j)
//   0x12A04 [0x14D30] a hit: the attacker's move is a strike that's out (its state word +0x58 has 0x00800000, its
//           frame in the move +0x4E at least +0x168C, the first that can hit, and the move hasn't hit yet: +0x00's
//           0x00001000 clear) and one of its attacking spheres touched the other: the spheres are the mask at
//           0xFF8084EC + 4 * its +0x16A0 (the move's limb: bit 31 - i for sphere i, e.g. 0x0003F800 a leg's 7) in the
//           CROM; the other's spheres all count but for those its +0x1D18 masks off (all, at times: -1)
// What's drawn: each fighter's 28 spheres (player 1 green, player 2 blue, as in VF1 and VF2), and a strike's attacking spheres red while
// it can hit (and LINGER frames after, fading; the spheres a landed strike struck yellow, orange guarded: fade()), as circles of the sphere's size where the game's camera (the main viewport's root matrix) puts them.
// The 3D on show at a frame is the board's of the frame before (its display list: the 3D's models lie on the spheres
// of the frame before, 8 cm off on average, against 10 cm with the frame's own), so the spheres are taken before
// each frame runs. Checked (VF3_TEST_HITBOXES_LOG, Revision D and Team Battle, 12000 and 8000 frames of random play
// against the Counter dummy): of 185 strikes that landed or were guarded, 184 touched by this test on the frame (the
// one not, 6 mm apart: the fighters pushed apart after the test, likely); 9 touches of the 503 frames a strike was out had no
// hit, the game's rules over the touch (0x13790: a high strike over a crouch, a fighter down, a trade)
#pragma once
#include "../machine/model3.h"
#include "../video/r3d_scene.h"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace hitboxes {

constexpr int PARTS = 28;
constexpr float WORLD = 2048.0f;   // (the 3D's units a metre)
constexpr uint32_t LIMB_TABLE = 0xFF8084EC, LIMB_MAX = 41;
constexpr uint32_t CUR = 0x107C, PREV = 0x1080, RADII = 0xF9C, STATE = 0x58, MOVE = 0x4C, MOVE_FRAME = 0x4E, ACTIVE_FROM = 0x168C, LIMB = 0x16A0, FLAGS = 0x00, IMMUNE = 0x1D18;

struct Sphere { float p[3] = {}, q[3] = {}, r = 0; };   // (p where it is, q where it was this frame; metres)
struct Fighter {
	bool ok = false;
	Sphere s[PARTS];
	uint32_t attack = 0;   // (the spheres that can hit now: bit 31 - i)
	uint32_t immune = 0;   // (+0x1D18)
	uint16_t move = 0;     // (its move, +0x4C)
	bool landed = false;   // (its move has hit: +0x00's 0x00001000)
	// host-side fades (fade(), never in the game's RAM, savestates or netplay): an attack's spheres kept red after
	// it can no longer hit, and the spheres a landed strike struck, each with its alpha (0-255)
	uint32_t linger = 0, struck = 0;
	uint8_t linger_a = 0, struck_a = 0;
	bool guarded = false;   // (the struck strike was guarded)
};
struct Frame { Fighter f[2]; bool ok() const { return f[0].ok || f[1].ok; } };

inline uint32_t ram32(const m3::Model3 &b, uint32_t a) { uint32_t v = 0; if (a + 4 <= b.ram.size()) memcpy(&v, &b.ram[a & ~3u], 4); return v; }
inline float ramf(const m3::Model3 &b, uint32_t a) { const uint32_t v = ram32(b, a); float f; memcpy(&f, &v, 4); return f; }
inline uint16_t ram16(const m3::Model3 &b, uint32_t a) { return a + 2 <= b.ram.size() ? uint16_t(b.ram[a ^ 3] << 8 | b.ram[(a + 1) ^ 3]) : 0; }

// The fighters' spheres as the RAM has them now, between two frames: the frame just run's test's (records: the
// profile's two record pointers, practice.h's). before: the same read a frame earlier. A move's "has hit" is set by
// the test that found the hit, so a strike set so now that wasn't before (or was, for another move: the test clears
// it for a new one) was out at that test
inline Frame read(const m3::Model3 &b, uint32_t records, const Frame &before)
{
	Frame out;
	for (int k = 0; k < 2; k++) {
		Fighter &f = out.f[k];
		const uint32_t r = ram32(b, records + 4 * uint32_t(k));
		if (r < 0x100000 || r + 0x1D20 > b.ram.size()) continue;
		const uint32_t c = ram32(b, r + CUR), q = ram32(b, r + PREV);
		if (c < 0x100000 || c + 4 + 12 * PARTS > b.ram.size() || q < 0x100000 || q + 4 + 12 * PARTS > b.ram.size()) continue;
		bool ok = true;
		for (int i = 0; i < PARTS && ok; i++) {
			Sphere &s = f.s[i];
			for (int a = 0; a < 3; a++) { s.p[a] = ramf(b, c + 4 + 12 * i + 4 * a); s.q[a] = ramf(b, q + 4 + 12 * i + 4 * a); }
			s.r = ramf(b, r + RADII + 4 * i);
			for (int a = 0; a < 3; a++) ok &= std::isfinite(s.p[a]) && std::fabs(s.p[a]) < 1000 && std::isfinite(s.q[a]) && std::fabs(s.q[a]) < 1000;
			ok &= s.r >= 0 && s.r < 2;
		}
		if (!ok) continue;
		f.ok = true;
		f.immune = ram32(b, r + IMMUNE);
		const uint32_t limb = b.ram[(r + LIMB) ^ 3];
		f.move = ram16(b, r + MOVE);
		f.landed = ram32(b, r + FLAGS) & 0x00001000;
		const bool landed_before = f.landed && before.f[k].ok && before.f[k].landed && before.f[k].move == f.move;
		const bool out_now = (ram32(b, r + STATE) & 0x00800000) && ram16(b, r + MOVE_FRAME) >= ram16(b, r + ACTIVE_FROM) && !landed_before;
		if (out_now && limb < LIMB_MAX && b.crom.size() >= 0x800000) {
			uint32_t m;
			memcpy(&m, &b.crom[(LIMB_TABLE + 4 * limb) & 0x7FFFFF], 4);
			f.attack = m & ~((1u << (32 - PARTS)) - 1);
		}
	}
	return out;
}

// The game's test of two spheres moving over the frame (0x125D0): the gap between the centres within the radii's sum
// at some moment from where they were to where they are
inline bool touch(const Sphere &a, const Sphere &b)
{
	float d0[3], v[3];
	for (int k = 0; k < 3; k++) { d0[k] = a.q[k] - b.q[k]; v[k] = (a.p[k] - b.p[k]) - d0[k]; }
	const float R = a.r + b.r;
	const float vv = v[0] * v[0] + v[1] * v[1] + v[2] * v[2], dv = d0[0] * v[0] + d0[1] * v[1] + d0[2] * v[2];
	const float c = d0[0] * d0[0] + d0[1] * d0[1] + d0[2] * d0[2] - R * R;
	if (vv == 0 || dv * dv - vv * c < 0) return false;   // (as the game's: no relative move, no touch; never near enough)
	if (c <= 0 || c + 2 * dv + vv <= 0) return true;     // (touching where they were, or where they are)
	return dv < 0 && -dv < vv;                           // (nearest between)
}
// attacker k's attacking spheres touching the other fighter (the hit the game would find this frame)
inline bool hits(const Frame &f, int k)
{
	const Fighter &a = f.f[k], &d = f.f[k ^ 1];
	if (!a.ok || !d.ok || !a.attack) return false;
	for (int i = 0; i < PARTS; i++)
		if (a.attack & (0x80000000u >> i))
			for (int j = 0; j < PARTS; j++)
				if (!(d.immune & (0x80000000u >> j)) && touch(a.s[i], d.s[j])) return true;
	return false;
}

// The fades, once a game frame on the frame just read (impact: each fighter's practice.h impact, 15 guarded): an
// attack's red spheres kept LINGER frames after it can't hit, fading (a new attack replaces them); a strike that
// lands (its move's "has hit" newly set, the game's own: read()'s landed) marks the defender's spheres its attacking
// spheres touched (touch(), the game's test; the nearest one when none quite do) yellow, orange if guarded, for
// STRUCK frames, fading. The state is the host's own (st), cleared with the fight
constexpr int LINGER = 20, STRUCK = 30;
struct Fades { uint32_t linger[2] = {}, struck[2] = {}; int lt[2] = { LINGER, LINGER }, st[2] = { STRUCK, STRUCK }; bool guarded[2] = {}; };
inline void fade(Frame &f, const Frame &before, const int impact[2], Fades &st)
{
	for (int k = 0; k < 2; k++) {
		Fighter &a = f.f[k], &d = f.f[k ^ 1];
		if (a.attack) { st.linger[k] = a.attack; st.lt[k] = 0; }
		else if (st.lt[k] < LINGER) st.lt[k]++;
		const bool landed_now = a.ok && a.landed && !(before.f[k].ok && before.f[k].landed && before.f[k].move == a.move);
		if (landed_now && d.ok) {
			const uint32_t att = a.attack ? a.attack : st.linger[k];
			uint32_t m = 0;
			float best = 1e9f; int bj = -1;
			for (int i = 0; i < PARTS; i++)
				if (att & (0x80000000u >> i))
					for (int j = 0; j < PARTS; j++) {
						if (touch(a.s[i], d.s[j])) m |= 0x80000000u >> j;
						float g = 0;
						for (int c = 0; c < 3; c++) g += (a.s[i].p[c] - d.s[j].p[c]) * (a.s[i].p[c] - d.s[j].p[c]);
						g = std::sqrt(g) - a.s[i].r - d.s[j].r;
						if (g < best) { best = g; bj = j; }
					}
			if (!m && bj >= 0) m = 0x80000000u >> bj;
			if (m) { st.struck[k ^ 1] = m; st.st[k ^ 1] = 0; st.guarded[k ^ 1] = impact[k ^ 1] == 15; }
		}
	}
	for (int k = 0; k < 2; k++) {
		Fighter &a = f.f[k];
		if (!a.attack && st.lt[k] < LINGER) { a.linger = st.linger[k]; a.linger_a = uint8_t(255 * (LINGER - st.lt[k]) / LINGER); }
		if (st.st[k] < STRUCK) { a.struck = st.struck[k]; a.struck_a = uint8_t(255 * (STRUCK - st.st[k]) / STRUCK); a.guarded = st.guarded[k]; st.st[k]++; }
	}
}

// A circle on the 496 x 384 screen, and its colour (red the low byte, alpha the high)
struct Circle { float x, y, r; uint32_t rgba; };
constexpr uint32_t BLUE = 0xFF8C3Cu, GREEN = 0x5AE63Cu, RED = 0x2828FFu;   // (red the low byte; player 1, player 2, an attack)
constexpr uint32_t YELLOW = 0x00FFFFu, ORANGE = 0x0090FFu;                  // (a struck sphere: a hit, a guarded one)

// The circles for frame f (b: the frame before, blended in t of the way, as smooth motion's picture is; null: f's
// own) seen through the scene's game camera; none without one
inline void project(const video::Scene &s, const Frame &f, const Frame *b, float t, std::vector<Circle> &out)
{
	out.clear();
	const video::Viewport *vp = nullptr;
	for (const video::Viewport &v : s.viewports)   // (the game's camera: free_cam.h's main viewport)
		if (v.full_screen && v.root_matrix >= 0 && !v.models.empty() && (!vp || v.models.size() > vp->models.size())) vp = &v;
	if (!vp || !(vp->right > vp->left) || !(vp->top > vp->bottom)) return;
	const float *m = vp->root.m;
	auto one = [&](const Sphere &sp, const Sphere *was, uint32_t rgb, uint32_t alpha) {
		float w[3];
		for (int k = 0; k < 3; k++) w[k] = was ? was->p[k] + (sp.p[k] - was->p[k]) * t : sp.p[k];
		const float x = w[0] * WORLD, y = w[1] * WORLD, z = -w[2] * WORLD;
		const float vx = m[0] * x + m[4] * y + m[8] * z + m[12], vy = m[1] * x + m[5] * y + m[9] * z + m[13], vz = -(m[2] * x + m[6] * y + m[10] * z + m[14]);
		if (vz < 64) return;   // (behind the camera or at it)
		const float kx = vp->vp_w / (vp->right - vp->left), ky = vp->vp_h / (vp->top - vp->bottom);
		out.push_back({ vp->vp_x + kx * (vx / vz - vp->left), vp->vp_y + ky * (vp->top - vy / vz), sp.r * WORLD / vz * kx, rgb | alpha << 24 });
	};
	for (int pass = 0; pass < 3; pass++)   // (bodies first, the struck and the attacks over them)
		for (int k = 0; k < 2; k++) {
			const Fighter &fi = f.f[k];
			if (!fi.ok) continue;
			const Fighter *bi = b && b->f[k].ok ? &b->f[k] : nullptr;
			for (int i = 0; i < PARTS; i++) {
				const bool att = fi.attack & (0x80000000u >> i);
				if (pass == 0 && !att) one(fi.s[i], bi ? &bi->s[i] : nullptr, k ? BLUE : GREEN, 255);
				const uint32_t bit = 0x80000000u >> i;
				if (pass == 1 && (fi.struck & bit) && fi.struck_a) one(fi.s[i], bi ? &bi->s[i] : nullptr, fi.guarded ? ORANGE : YELLOW, fi.struck_a);
				if (pass == 2 && att) one(fi.s[i], bi ? &bi->s[i] : nullptr, RED, 255);
				if (pass == 2 && !att && (fi.linger & bit) && fi.linger_a) one(fi.s[i], bi ? &bi->s[i] : nullptr, RED, fi.linger_a);
			}
		}
}

} // namespace hitboxes
