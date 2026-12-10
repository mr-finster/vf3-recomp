// watchpace: a watcher's pace (src/net/watch.h, Spectator), simulated: no ROM, no network, no window. The players'
// frames made at their pace (a slow side's match a little under the game's 59.76 a second, stalls), the host's uploads
// (every 200 ms on its WebSocket, or bunched a second apart as over HTTPS) reaching the watcher late by a varying
// time, and the watcher ticked once a field as vf4play's game thread does (59.76 a second), its sound queue as
// vf4play's play_samples keeps it online (a field's sound for each frame shown, played up to 2% faster or slower to
// keep about three queued). Said for each case: the frames held (a picture shown again and a field's sound missing),
// how many came close together (under 10 fields apart: heard as a stutter), the frames run unseen, the times it ran
// dry, how far behind it sat, and the sound queue's least and the fields it ran empty.
//   watchpace [--seconds S] [--trace]
// Deterministic (a seeded generator); exits 1 if a case's checks fail (every frame run, the match's end reached, a
// late joiner caught up).
#include "../src/net/watch.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

namespace {

namespace vw = vfnet::watch;
constexpr double FIELD_HZ = 59.76;   // (vf4play's field rate: the watcher's ticks, and the players' frames at full pace)

struct Toy : vfnet::Game
{
	uint64_t seen = 0, unseen = 0;
	bool begin(const std::vector<uint8_t> &) override { seen = unseen = 0; return true; }
	void save(std::vector<uint8_t> &st) override { st.assign(8, 0); }
	bool load(const std::vector<uint8_t> &) override { return true; }
	void advance(const uint16_t[2], bool resim) override { (resim ? unseen : seen)++; }
};

struct Rng
{
	uint64_t s;
	double next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return double(s >> 11) / 9007199254740992.0; }
};

struct Case
{
	const char *name;
	double rate = FIELD_HZ;       // the players' frames a second
	double push_ms = 200;         // the host's uploads
	double lat_ms = 60, jit_ms = 60;   // an upload's way to the watcher: lat_ms, and up to jit_ms more
	double stall_every_s = 0, stall_ms = 0;   // (the players' session stalled, now and then)
	bool stall_random = false;    // (the stalls' lengths and times at random, about those on average)
	double late_s = 0;            // (the watcher comes this far into the match: caught up from its start first)
	double gap_at_s = 0, gap_ms = 0;   // (the watcher's connection held up once: nothing reaches it meanwhile)
};

struct Out
{
	uint64_t ticks = 0, shown = 0, held = 0, close = 0, extra = 0, unseen = 0, underruns = 0, jumps = 0, empty = 0;
	double behind_sum = 0, behind_n = 0, q_least = 1e9;
	bool over = false, all_run = false;
};

Out run(const Case &c, double seconds, bool trace)
{
	Toy game;
	vw::Spectator::Config cfg;
	cfg.buffer_min_ms = 1500;   // (online.cpp's WATCH_BUFFER_MIN_MS)
	vw::Spectator sp(game, cfg);
	bool mute = true, shown_once = false;
	sp.on_catch_up = [&](bool on) { mute = on || !shown_once; };
	vw::Start st;
	st.match = 0x1234;
	sp.start(st);
	Rng rng{ 0x9E3779B97F4A7C15ull };
	const double field_ms = 1000.0 / FIELD_HZ, end_ms = seconds * 1000;
	// the players' frames: made one at a time at their pace, the session stalled now and then
	double made_f = 0, stall_left = 0, next_stall = c.stall_every_s > 0 ? c.stall_every_s * 1000 : 1e18;
	uint32_t made = 0;
	// the uploads, as they reach the watcher (in order: a WebSocket's, a stream's)
	struct Up { double at; uint32_t upto; bool last; };
	std::deque<Up> way;
	double next_push = 0, last_reach = 0;
	bool match_over = false;
	// the sound queue (fields), as play_samples steers it
	double q = 0, ratio = 1;
	Out o;
	uint64_t last_held_tick = 0;
	bool any_held = false;
	const double t0 = c.late_s * 1000;   // (the watcher's start: the players' frames before it all at the lobby)
	const double step_ms = 1.0;
	double next_tick = t0;
	for (double t = 0; t < end_ms + t0 + 30000; t += step_ms) {
		// the players
		if (t < end_ms) {
			if (t >= next_stall) {
				stall_left = c.stall_random ? c.stall_ms * 2 * rng.next() : c.stall_ms;
				next_stall += c.stall_every_s * 1000 * (c.stall_random ? 0.5 + rng.next() : 1.0);
			}
			if (stall_left > 0) stall_left -= step_ms;
			else made_f += c.rate * step_ms / 1000.0;
			made = uint32_t(made_f);
		} else if (!match_over) { match_over = true; next_push = t; }
		// the host's uploads (the lobby's word of the end with the last)
		if (t >= next_push && (made > 0 || match_over)) {
			double reach = t + c.lat_ms + rng.next() * c.jit_ms;
			if (c.gap_ms > 0 && reach >= c.gap_at_s * 1000 + t0 && reach < c.gap_at_s * 1000 + t0 + c.gap_ms) reach = c.gap_at_s * 1000 + t0 + c.gap_ms;
			reach = std::max(reach, last_reach);   // (in order)
			last_reach = reach;
			if (t >= t0) way.push_back({ reach, made, match_over });
			next_push = match_over ? 1e18 : t + c.push_ms;
		}
		// the watcher (from its start: whatever the lobby has by then, at once)
		if (t < t0) continue;
		auto give = [&](uint32_t upto, bool last) {
			vw::Reply r;
			r.match = st.match;
			r.state = last ? 2 : 1;
			r.total = upto;
			r.frames.first = sp.ask_from();
			for (uint32_t f = r.frames.first; f < upto && f < r.frames.first + vw::MAX_REPLY; f++) { r.frames.in.push_back(uint16_t(f)); r.frames.in.push_back(uint16_t(f >> 3)); }
			r.total = std::max(r.total, r.frames.first + r.frames.count());
			sp.reply(r, t);
		};
		if (t == t0) while (sp.ask_from() < made) give(made, false);   // (a late joiner's backlog, as asked for page by page)
		while (!way.empty() && way.front().at <= t) {
			const Up u = way.front();
			way.pop_front();
			do give(u.upto, u.last); while (sp.ask_from() < u.upto);
		}
		if (t < next_tick) continue;
		next_tick += field_ms;
		// a field: the device plays a field's worth at the ratio play_samples set
		if (shown_once) {
			q -= ratio;
			if (q < 0) { o.empty++; q = 0; }
			o.q_least = std::min(o.q_least, q);
		}
		sp.time(t);
		bool shown = false;
		const uint64_t seen0 = game.seen;
		sp.tick(&shown, 1e9);
		if (shown && !shown_once) { shown_once = true; mute = false; q = 3; }
		const bool ran_seen = game.seen > seen0;
		if (shown_once && sp.state() != vw::Spectator::State::over) {
			o.ticks++;
			if (ran_seen) o.shown++;
			else if (sp.state() == vw::Spectator::State::playing || sp.state() == vw::Spectator::State::buffering) {
				o.held++;
				if (any_held && o.ticks - last_held_tick < 10) o.close++;
				any_held = true;
				last_held_tick = o.ticks;
			}
			o.behind_sum += double(int64_t(sp.have()) - int64_t(sp.frame())) / FIELD_HZ;
			o.behind_n++;
		}
		if (ran_seen && !mute) {   // (play_samples: the field's sound in, the ratio from the queue)
			if (q > 12) q = 0;
			q += 1;
			ratio = 1 + std::clamp((q - 3) / 3 * 0.01, -0.02, 0.02);
		}
		if (trace && o.ticks % 600 == 0 && shown_once)
			printf("  %6.1f s: frame %u of %u, %.2f s held, buffer %.0f ms, sound %.1f fields queued\n", (t - t0) / 1000, sp.frame(), sp.have(), double(sp.have() - sp.frame()) / FIELD_HZ, sp.buffer_ms(), q);
		if (sp.state() == vw::Spectator::State::over) { o.over = true; break; }
	}
	o.extra = sp.extra_frames;
	o.unseen = sp.frames_unseen;
	o.underruns = sp.underruns;
	o.jumps = sp.jumps;
	o.all_run = sp.frame() == made && made > 0;
	return o;
}

} // namespace

int main(int argc, char **argv)
{
	double seconds = 180;
	bool trace = false;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = atof(argv[++i]);
		else if (!strcmp(argv[i], "--trace")) trace = true;
		else { fprintf(stderr, "watchpace [--seconds S] [--trace]\n"); return 2; }
	}
	std::vector<Case> cases;
	{ Case c{ "steady, the players at full pace" }; cases.push_back(c); }
	{ Case c{ "a slow side's match, 2.3% under" }; c.rate = FIELD_HZ * 0.977; cases.push_back(c); }
	{ Case c{ "full pace, a 0.6 s stall every 20 s" }; c.stall_every_s = 20; c.stall_ms = 600; cases.push_back(c); }
	{ Case c{ "over HTTPS: a second apart, 0.4 s jitter" }; c.push_ms = 1000; c.jit_ms = 400; cases.push_back(c); }
	{ Case c{ "HTTPS and 2.3% under" }; c.rate = FIELD_HZ * 0.977; c.push_ms = 1000; c.jit_ms = 400; cases.push_back(c); }
	{ Case c{ "1% under, a 3 s gap in the link at 60 s" }; c.rate = FIELD_HZ * 0.99; c.gap_at_s = 60; c.gap_ms = 3000; cases.push_back(c); }
	{ Case c{ "joined 60 s late, 2.3% under" }; c.rate = FIELD_HZ * 0.977; c.late_s = 60; cases.push_back(c); }
	{ Case c{ "a side's stalls at random, 0.12 s a 5 s on average" }; c.stall_every_s = 5; c.stall_ms = 120; c.stall_random = true; cases.push_back(c); }
	{ Case c{ "full pace, a 12 s gap in the link at 60 s" }; c.gap_at_s = 60; c.gap_ms = 12000; cases.push_back(c); }
	{ Case c{ "full pace, a 25 s gap in the link at 60 s (a jump)" }; c.gap_at_s = 60; c.gap_ms = 25000; cases.push_back(c); }
	int bad = 0;
	for (const Case &c : cases) {
		if (trace) printf("%s:\n", c.name);
		const Out o = run(c, seconds, trace);
		const double per600 = o.ticks ? 600.0 / double(o.ticks) : 0;
		printf("%-52s held %4llu (%5.1f a 600, %3llu close together), unseen %3llu (%llu in all), ran dry %llu, jumps %llu, %.2f s behind; sound: least %.1f fields queued, empty %llu fields%s\n",
		       c.name, (unsigned long long)o.held, double(o.held) * per600, (unsigned long long)o.close, (unsigned long long)o.extra, (unsigned long long)o.unseen, (unsigned long long)o.underruns,
		       (unsigned long long)o.jumps, o.behind_n ? o.behind_sum / o.behind_n : 0.0, o.q_least < 1e8 ? o.q_least : 0.0, (unsigned long long)o.empty,
		       o.over && o.all_run ? "" : "  FAILED: the match's end not reached, or frames not run");
		if (!o.over || !o.all_run) bad++;
	}
	return bad ? 1 : 0;
}
