// Game > Customize's preview for the screen (customise_preview.h)
#include "customise_preview.h"
#include "look_preview.h"

#include <chrono>
#include <cstdio>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace customise_preview {

struct Preview::Impl
{
	std::thread th;
	std::mutex mx;
	std::condition_variable cv;
	std::atomic<bool> quit{ false };
	bool held = false;
	const m3::Profile *profile = nullptr;
	std::string zip;
	// (asked for: the newest look, the stage, the camera, the demo)
	uint64_t gen = 0, shown = 0, demo_gen = 0;
	int fighter = 0, stage = 1;
	looks::Look look;
	float yaw = look_preview::YAW, distance = look_preview::DISTANCE, height = 0, ax = 0, ay = 0, aspect = 16.0f / 9;
	std::vector<Step> steps;
	int view_w = 0, view_h = 0, view_aa = 1;
	bool smooth_bg = true, gpu = false;
	// (made for the host's GPU: the newest scene, the texture memory as of its last change, the areas changed since
	// the host last took it)
	bool gv_new = false;
	Gpu gv;
	std::vector<uint16_t> tex;
	std::vector<m3::Model3::TexUpload> ups;
	float crop[4] = { 0, 0, 1, 1 };
	// (made: the newest picture)
	std::vector<uint32_t> px;
	int w = 0, h = 0;
	uint64_t seq = 0;
	double change_ms = 0, step_ms = 0;
	bool lock_on = false;   // (a recording: in step with the host's pictures, ticks under mx)
	uint64_t ticks_given = 0, ticks_used = 0;
};

Preview::Preview() : d(std::make_unique<Impl>()) {}

Preview::~Preview()
{
	{
		std::lock_guard<std::mutex> lk(d->mx);
		d->quit = true;
	}
	d->cv.notify_all();
	if (d->th.joinable()) d->th.join();
}

void Preview::open(const m3::Profile *profile, const std::string &zip)
{
	if (d->th.joinable()) return;
	d->profile = profile;
	d->zip = zip;
	state_ = State::booting;
	d->th = std::thread([this] { run(); });
}

uint64_t Preview::want(int fighter, const looks::Look &look)
{
	std::lock_guard<std::mutex> lk(d->mx);
	d->fighter = fighter;
	d->look = look;
	d->cv.notify_all();
	return ++d->gen;
}

uint64_t Preview::stage(int place)
{
	std::lock_guard<std::mutex> lk(d->mx);
	d->stage = place;
	d->cv.notify_all();
	return ++d->gen;
}

void Preview::camera(float yaw, float distance, float height)
{
	std::lock_guard<std::mutex> lk(d->mx);
	d->yaw = yaw, d->distance = distance, d->height = height;
}

void Preview::across(float x, float y)
{
	std::lock_guard<std::mutex> lk(d->mx);
	d->ax = x, d->ay = y;
}

void Preview::shape(float aspect)
{
	std::lock_guard<std::mutex> lk(d->mx);
	d->aspect = aspect;
}

void Preview::view(int w, int h, int aa, float u0, float v0, float u1, float v1)
{
	std::lock_guard<std::mutex> lk(d->mx);
	d->view_w = w, d->view_h = h, d->view_aa = aa;
	d->crop[0] = u0, d->crop[1] = v0, d->crop[2] = u1, d->crop[3] = v1;
}

void Preview::gpu(bool on)
{
	std::lock_guard<std::mutex> lk(d->mx);
	// (to the CPU's, the GPU's failed: the view asked for was the GPU's size, up to 16 million pixels, and a picture of it
	// on the CPU before the screen's next view() took seconds and a gigabyte; no larger than the CPU's first budget)
	if (!on && d->gpu) {
		d->view_aa = 1;
		while (double(d->view_w) * double(d->view_h) > 1.5e6) d->view_w = d->view_w * 3 / 4, d->view_h = d->view_h * 3 / 4;
	}
	d->gpu = on;
}

bool Preview::take(Gpu &out, std::vector<uint16_t> &tex, std::vector<m3::Model3::TexUpload> &uploads, uint64_t &seq)
{
	std::lock_guard<std::mutex> lk(d->mx);
	if (d->seq == seq || !d->gv_new) return false;
	std::swap(out, d->gv);
	d->gv_new = false;
	if (!d->ups.empty()) {   // (the copy's whole: the one given back is written over at the next change)
		std::swap(tex, d->tex);
		uploads.insert(uploads.end(), d->ups.begin(), d->ups.end());
		d->ups.clear();
	}
	seq = d->seq;
	return true;
}

void Preview::smooth_bg(bool on)
{
	std::lock_guard<std::mutex> lk(d->mx);
	d->smooth_bg = on;
}

void Preview::demo(const std::vector<Step> &steps)
{
	std::lock_guard<std::mutex> lk(d->mx);
	d->steps = steps;
	d->demo_gen++;
	d->cv.notify_all();
}

bool Preview::picture(std::vector<uint32_t> &px, int &w, int &h, uint64_t &seq)
{
	std::lock_guard<std::mutex> lk(d->mx);
	if (d->seq == seq || d->px.empty()) return false;
	px = d->px;
	w = d->w, h = d->h, seq = d->seq;
	return true;
}

void Preview::hold(bool on)
{
	{
		std::lock_guard<std::mutex> lk(d->mx);
		d->held = on;
	}
	d->cv.notify_all();
}

double Preview::step_ms() const { std::lock_guard<std::mutex> lk(d->mx); return d->step_ms; }
double Preview::last_change_ms() const { std::lock_guard<std::mutex> lk(d->mx); return d->change_ms; }
uint64_t Preview::shown() const { std::lock_guard<std::mutex> lk(d->mx); return d->shown; }

// The thread: the board loaded, then (once a look's asked for) the showroom started; each newer request shown (the
// screen's spinner meanwhile), else a frame of the showroom at the arcade's pace, its picture handed over
void Preview::run()
{
	using clock_ = std::chrono::steady_clock;
	auto pv = std::make_unique<look_preview>(d->profile, d->zip);
	if (!pv->ok()) { state_ = State::failed; return; }
	pv->cancel_when([this] { return d->quit.load(); });   // (the boot and replays give up when the screen's closed for good)
	auto publish = [&] {
		std::lock_guard<std::mutex> lk(d->mx);
		m3::Model3 &b = pv->board();
		if (pv->gpu()) {
			look_preview::GpuView &g = pv->gpu_view();
			d->gv.scene = std::move(g.scene);
			d->gv.under.swap(g.under);
			d->gv.w = g.w, d->gv.h = g.h, d->gv.aa = g.aa, d->gv.uw = g.uw, d->gv.uh = g.uh;
			for (int k = 0; k < 4; k++) d->gv.src[k] = g.src[k];
			d->gv_new = true;
			if (!b.tex_uploads.empty()) {
				d->tex = b.tex_ram;
				d->ups.insert(d->ups.end(), b.tex_uploads.begin(), b.tex_uploads.end());
				if (d->ups.size() > 256) d->ups.assign(1, { 0, 0, 2048, 2048 });
			}
			d->px.clear();
			d->w = d->h = 0;
		} else {
			d->w = pv->width(), d->h = pv->height();
			d->px = pv->picture();
			d->gv_new = false;
		}
		b.tex_uploads.clear();   // (taken, or the CPU's drawing, which reads the memory itself: they were kept for ever)
		d->seq++;
	};
	bool started = false;
	uint64_t failed_gen = 0;   // (the request that failed: tried again only when another comes)
	uint64_t demo_seen = 0;
	auto next = clock_::now();
	for (;;) {
		uint64_t g, dg, shown;
		int f, st;
		looks::Look l;
		float yaw, dist, height, ax, ay, aspect, crop[4];
		int vw, vh, vaa;
		bool sbg, gpu;
		std::vector<Step> steps;
		{
			std::unique_lock<std::mutex> lk(d->mx);
			d->cv.wait(lk, [&] { return d->quit || (!d->held && d->gen > 0); });
			if (d->quit) return;
			g = d->gen, dg = d->demo_gen, f = d->fighter, st = d->stage, l = d->look, shown = d->shown;
			yaw = d->yaw, dist = d->distance, height = d->height, ax = d->ax, ay = d->ay, aspect = d->aspect;
			vw = d->view_w, vh = d->view_h, vaa = d->view_aa, sbg = d->smooth_bg, gpu = d->gpu;
			for (int k = 0; k < 4; k++) crop[k] = d->crop[k];
			if (dg != demo_seen) steps = d->steps;
		}
		pv->camera(yaw, dist, height);
		pv->across(ax, ay);
		pv->shape(aspect);
		pv->set_gpu(gpu);
		if (vw > 0 && vh > 0) pv->set_view(vw, vh, vaa, crop[0], crop[1], crop[2], crop[3]);
		pv->set_stage(st);
		pv->set_smooth_bg(sbg);
		if (dg != demo_seen) {
			std::vector<look_preview::Step> s;
			for (const Step &x : steps) s.push_back({ x.in, x.frames });
			pv->demo(s);
			demo_seen = dg;
		}
		if ((!started && g != failed_gen) || (started && g != shown)) {
			state_ = started ? State::loading : State::booting;
			const auto t0 = clock_::now();
			bool ok;
			if (!started) ok = started = pv->start(f, l);
			else ok = pv->show(f, l).ok;
			if (d->quit) return;
			if (!ok) {
				// (failed: said, the picture it had dropped (it was another fighter's, or another look's: the screen
				// went on showing it as this one, the owner's Kage 2P for Taka-Arashi), and the next change tried afresh on a
				// board booted again. It ended the thread: nothing more was shown until the game was restarted)
				fprintf(stderr, "Customize's preview: fighter %d couldn't be shown (%s)\n", f, started ? "its round's start" : "the boot");
				{
					std::lock_guard<std::mutex> lk(d->mx);
					d->shown = g;
					d->px.clear();
					d->w = d->h = 0;
					d->seq++;
				}
				state_ = State::failed;
				failed_gen = g;
				pv = std::make_unique<look_preview>(d->profile, d->zip);
				if (!pv->ok()) return;
				pv->cancel_when([this] { return d->quit.load(); });
				started = false;
				demo_seen = 0;
				continue;
			}
			{
				std::lock_guard<std::mutex> lk(d->mx);
				d->shown = g;
				d->change_ms = std::chrono::duration<double, std::milli>(clock_::now() - t0).count();
			}
			publish();
			state_ = State::showing;
			next = clock_::now();
			continue;
		}
		if (!started) {   // (failed: nothing to step until the next change)
			std::unique_lock<std::mutex> lk(d->mx);
			d->cv.wait(lk, [&] { return d->quit || d->gen != g; });
			continue;
		}
		// the showroom's next frame, at the arcade's pace (57.5 a second); a recording's: one a tick of the host's
		bool locked = false;
		{
			std::unique_lock<std::mutex> lk(d->mx);
			if (d->lock_on) {
				locked = true;
				d->cv.wait(lk, [&] { return d->quit || d->gen != g || d->demo_gen != dg || d->ticks_given > d->ticks_used; });
				if (d->quit) return;
				if (d->gen != g || d->demo_gen != dg) continue;
				d->ticks_used++;
			}
		}
		if (!locked) {
			next += std::chrono::microseconds(17391);
			const auto now = clock_::now();
			if (next > now) std::this_thread::sleep_until(next);
			else if (now - next > std::chrono::milliseconds(100)) next = now;
		}
		const auto ts = clock_::now();
		pv->step();
		const double took = std::chrono::duration<double, std::milli>(clock_::now() - ts).count();
		publish();
		{
			std::lock_guard<std::mutex> lk(d->mx);
			// (one slow step alone left out: the demonstration's start again, a state's load and the look put on, every
			// loop or 20 s; it took the average over the screen's 40 ms and the CPU's picture a size down each time, and
			// a steady 22 to 40 ms never brought it back. Two in a row count: the pictures are slower)
			static thread_local bool spiked = false;
			const bool spike = d->step_ms > 0 && took > d->step_ms * 2.5 && !spiked;
			spiked = spike;
			if (!spike) d->step_ms = d->step_ms > 0 ? d->step_ms * 0.8 + took * 0.2 : took;
		}
	}
}

void Preview::lockstep(bool on)
{
	{
		std::lock_guard<std::mutex> lk(d->mx);
		d->lock_on = on;
	}
	d->cv.notify_all();
}

void Preview::tick()
{
	{
		std::lock_guard<std::mutex> lk(d->mx);
		d->ticks_given = std::max(d->ticks_given, d->ticks_used) + 1;
	}
	d->cv.notify_all();
}

uint64_t Preview::latest_seq() const
{
	std::lock_guard<std::mutex> lk(d->mx);
	return d->seq;
}

} // namespace customise_preview
