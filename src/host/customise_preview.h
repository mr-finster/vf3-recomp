// Game > Customize's preview for the screen (VF2 Recomp's customise_preview.h, VF4's vf4_preview: one family):
// look_preview's hidden board (look_preview.h) run on a thread of its own, its pictures handed over as they're made. It
// boots when opened (a few seconds), then shows each look asked for (the newest only: a sweep across a list loads its
// last), and between changes goes on drawing the showroom (the fighter in their stance, or the moves' demonstration)
// through its camera. The player's own board is never touched.
#pragma once
#include "looks.h"
#include "../machine/model3.h"
#include "../machine/profile.h"
#include "../video/r3d_scene.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace customise_preview {

class Preview
{
public:
	Preview();
	~Preview();
	// Starts the board (the ROMs loaded again from zip, the program's profile) on its own thread and returns at once:
	// state() booting meanwhile, failed if it can't be had (not the program known)
	void open(const m3::Profile *profile, const std::string &zip);
	// What to show (a fighter number, the look): returns the request's number
	uint64_t want(int fighter, const looks::Look &look);
	// The stage behind them (the versus's stage list's place, look_preview::set_stage): a change replays
	uint64_t stage(int place);
	// The camera round the fighter (look_preview::camera) and where the fighter's middle is drawn (look_preview::across)
	void camera(float yaw, float distance, float height);
	void across(float x, float y);
	void shape(float aspect);   // (the window's: look_preview::shape)
	void smooth_bg(bool on);    // (Display's background filter: look_preview::set_smooth_bg)
	// The part of the picture shown, its size and antialiasing (look_preview::set_view: the window's pixels at the game's
	// render scale)
	void view(int w, int h, int aa, float u0, float v0, float u1, float v1);
	// The moves shown: inputs for the fighter, over and over (look_preview::demo); none: standing
	struct Step { uint8_t in; int frames; };
	void demo(const std::vector<Step> &steps);
	// The newest picture, if newer than seq (which it updates): 0x00RRGGBB, w x h pixels (the arcade's 4:3)
	bool picture(std::vector<uint32_t> &px, int &w, int &h, uint64_t &seq);
	// The 3D drawn by the host on the GPU, as the match's (look_preview::set_gpu): no pictures made here then, but
	// what the host draws them from, take(): the newest scene and the 2D under it if newer than seq (which it updates),
	// and the board's texture memory when it's changed since the last take (tex swapped for the newest copy, its
	// changed areas added to uploads: R3dGpu::render's)
	void gpu(bool on);
	struct Gpu { video::Scene scene; int w = 0, h = 0, aa = 1; std::vector<uint32_t> under; int uw = 0, uh = 0; float src[4] = {}; };
	bool take(Gpu &out, std::vector<uint16_t> &tex, std::vector<m3::Model3::TexUpload> &uploads, uint64_t &seq);
	// Held, it stops between pictures (the screen not shown)
	void hold(bool on);
	// A recording's (VF3_RECORD_MENU): a picture each tick() of the host's, the showroom's frames in step with the
	// host's pictures (the recording's own time), not the clock's; the newest picture's number (picture()'s seq)
	void lockstep(bool on);
	void tick();
	uint64_t latest_seq() const;
	enum class State { off, booting, loading, showing, failed };
	State state() const { return state_.load(); }
	double last_change_ms() const;   // (tests)
	// What a picture takes on its thread, of late (ms; 0 before the first): its frame and, without gpu(), its drawing.
	// The host draws fewer pixels when it's more than a picture's time
	double step_ms() const;
	uint64_t shown() const;

private:
	struct Impl;
	std::unique_ptr<Impl> d;
	std::atomic<State> state_{ State::off };
	void run();
};

} // namespace customise_preview
