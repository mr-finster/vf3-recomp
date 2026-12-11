// Game > Customize's preview, its engine side (VF2 Recomp's look_preview, VF4 Recomp's vf4_preview: one family,
// docs/CUSTOMIZE-FAMILY.md in the private repo): a hidden board of its own (its own ROMs, never the match's, no sound),
// Customize's patches and Play as Dural's on, driven to the first round of a versus with player 1 the look's base
// fighter and player 2 another, standing; player 2 and its shadow not drawn, the HUD off (the 2D over the 3D left out),
// the free camera on player 1 (VF4's: yaw 0 from the fighter's left side, 90 from in front, 135 by default; the distance
// showing them whole). A look is shown through the match's own path: the select's pick (the outfit, the moves) and the
// round's start from a saved select when the fighter or outfit is new; else that round's saved start with the look's
// moves and colours put on it (as the record fill and the texture uploads would: customize.h), so its first pictures are
// always the same moment.
// The screen runs it on a thread of its own (nothing here is shared with the game's board) and shows picture().
#pragma once
#include "../machine/fighter_look.h"
#include "../machine/model3.h"
#include "../rec/ppc_rec.h"
#include "../video/r3d_raster.h"
#include "../video/r3d_scene.h"
#include "../video/tilegen.h"

#include <algorithm>
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

class look_preview
{
public:
	look_preview(const m3::Profile *profile, const std::string &zip);   // (the ROMs loaded: the board boots at the first start)
	bool ok() const { return m_ok; }
	// The showroom: booted once (the boot unseen, the select saved), then the look shown for a fighter (0-12). False:
	// not the program known
	bool start(int fighter, const fighter_look::Look &look);
	// A look shown, and what it took: the same fighter and outfit as the round's saved start: that loaded and the look
	// put on (its moves' fighter, its colours); another: replayed from the select, picked as a match picks it
	struct timing { bool ok = false, replayed = false; double ms = 0; int frames = 0; };
	timing show(int fighter, const fighter_look::Look &look);
	// One more frame of the showroom (the fighter in their stance, or the demo's inputs), its picture drawn; and the last
	// picture (0x00RRGGBB, width() x height())
	void step();
	const std::vector<uint32_t> &picture() const { return m_pic; }
	int width() const { return m_w; }
	int height() const { return m_h; }
	// The camera, VF4's meaning: yaw in degrees round the fighter from their own facing (forward toward player 2: 0 from
	// their left side, 90 from in front, 135 the face and chest three-quarter from the front), distance as VF4's (2.8
	// shows them whole; 0.6-4.2), height (-1 to 1: the point looked at moved up or down)
	void camera(float yaw, float distance, float height) { m_yaw = yaw, m_dist = distance, m_height = height; }
	// Where in the picture the fighter's middle is drawn: x -1 the left edge to 1 the right, y -1 the bottom to 1 the top
	void across(float x, float y) { m_across[0] = x, m_across[1] = y; }
	// The window's shape (width / height) the picture is shown to cover: a wider one shows less of its height, the
	// fighter framed in what's shown
	void shape(float aspect) { m_visible = std::min(1.0f, 4.0f / 3 / std::max(0.5f, aspect)); }
	// The picture's size: the arcade's 496 x 384 times scale (the whole 4:3 picture)
	void set_scale(int scale);
	// The part of the picture shown and its size: the whole picture (the arcade's 4:3, as the screen covers the window
	// with it, enlarged) from u0, v0 to u1, v1 (0-1, from its top left), drawn w x h (the window's pixels at the game's
	// render scale), the 3D aa times larger each way and averaged (the game's antialiasing): its textures' levels for
	// that size, so a close view is as sharp as the match's picture at that size (it was the whole picture at 2x,
	// enlarged: blocks)
	void set_view(int w, int h, int aa, float u0, float v0, float u1, float v1);
	// The stage behind the fighter: the versus's stage list's place (0-15, vf3net::set_versus_count's count + 1): a
	// change replays from the attract
	void set_stage(int place);
	// The 2D backgrounds behind the 3D smoothed between their pixels when enlarged (Display's background filter), or blocks
	void set_smooth_bg(bool on) { m_smooth_bg = on; }
	// The 3D drawn by the host, on the GPU as the match's (R3dGpu): step() and show() then make no picture but what
	// the host draws one from, gpu_view(): the scene through the preview's camera (the part shown over w x h, drawn aa
	// times larger each way), and the 2D under it, the stage's backdrop: its own pixels (RGBA, red in the low byte),
	// uw x uh, of which the part src (x, y, w, h in them) lies under the whole picture: enlarged by the host as the
	// match's backgrounds are. The board's texture memory and its changes (board().tex_uploads) are the host's to take.
	// A picture's sharpness is then the GPU's, at any size: the CPU's 3D took 0.2 s a picture at a window's size (the owner:
	// "incredibly low fps")
	struct GpuView { video::Scene scene; int w = 0, h = 0, aa = 1; std::vector<uint32_t> under; int uw = 0, uh = 0; float src[4] = {}; };
	void set_gpu(bool on);
	bool gpu() const { return m_gpu; }
	GpuView &gpu_view() { return m_gv; }
	int stage() const { return m_stage; }
	// The moves shown: these inputs (0x40 forward, 0x80 back, 0x20 up, 0x10 down, 1 P, 2 K, 4 G, each for its frames)
	// given to the fighter from the round's start, over and over; none: standing
	struct Step { uint8_t in; int frames; };
	void demo(const std::vector<Step> &steps);
	static constexpr float YAW = 135, DISTANCE = 2.8f, HEIGHT = 0;
	// Asked to stop (the screen closing, the game quitting): the boot and a replay give up at the next frame
	void cancel_when(std::function<bool()> f) { m_cancel = std::move(f); }
	m3::Model3 &board() { return *m_board; }

private:
	std::unique_ptr<m3::Model3> m_board;
	ppcrec::Rec m_rec;
	video::TileGen m_tiles;
	video::TileGen::Panorama m_pano;
	video::SceneBuilder m_builder;
	video::Raster m_raster;
	bool m_ok = false, m_booted = false, m_smooth_bg = true, m_gpu = false;
	GpuView m_gv;
	int m_head = -1, m_upper = -1, m_lower = -1;   // (the parts worn in the round's start saved: others need the match's loads again)
	int m_fighter = -1, m_outfit = -1, m_stage = 1, m_ready_stage = -1, m_select_stage = -1, m_w = 0, m_h = 0, m_aa = 1;
	float m_crop[4] = { 0, 0, 1, 1 };   // (the part of the whole picture drawn: u0, v0, u1, v1)
	std::vector<uint32_t> m_big;   // (antialiasing: the picture aa times larger, before it's averaged)
	std::vector<uint8_t> m_attract, m_select, m_ready;   // (the attract after the boot; the select on m_select_stage; the round's start)
	std::vector<uint32_t> m_pic, m_under;
	float m_yaw = YAW, m_dist = DISTANCE, m_height = HEIGHT, m_across[2] = { 0, 0 }, m_visible = 0.75f;
	fighter_look::Look m_look;
	std::vector<Step> m_demo;
	size_t m_demo_at = 0;
	int m_demo_left = 0, m_since_ready = 0;
	float m_span = 0, m_floor = 0, m_fwd[2] = { 1, 0 }, m_mid[2] = {}, m_feet[3] = {};   // (at the round's start: the fighter's parts' height, lowest place, facing, middle across from their feet, the feet)
	float m_track[3] = {};   // (the feet's place followed: past a few units' slack)
	// (the game's view at the round's start's first frame, by a stage model's place then: the scene put back in that view
	// every frame, so its camera's own moves (a stage's opening sweep still going) don't turn the preview's)
	bool m_ref_ok = false, m_root_ok = false;
	video::Mat4 m_root0 = video::Mat4::identity();   // (the game's camera at the round's start: the stage's viewport's root)
	size_t m_ref_vp = 0;
	// (the stage's models the scene is put back by: several, the one most agree with taken each frame, as one of them may
	// move by itself (Team Battle's night beach, its roof: the stage turned out of the picture))
	struct Ref { uint32_t addr, path; video::Mat4 m; };
	std::vector<Ref> m_refs;
	video::Mat4 m_back = video::Mat4::identity();
	bool m_showroom = false;   // (the round's start loaded: the demo's inputs given, the rest let go)
	std::function<bool()> m_cancel;
	bool stopping() const { return m_cancel && m_cancel(); }
	void frame(bool draw);
	bool boot();
	bool to_select();
	bool replay(int fighter, const fighter_look::Look &look);
	void wear(const fighter_look::Look &look);   // (on the round's start just loaded: the look's moves and colours)
	void draw();
	void load(const std::vector<uint8_t> &s);
};
