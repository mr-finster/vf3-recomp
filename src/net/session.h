// A netplay session: GGPO-style rollback between two players over a Link, knowing nothing of the game but what
// its Game hooks do (save, load, run a frame). Meant to be shared by VF1, VF2 and VF3 Recomp.
//
// The host is player 1, the guest player 2. A session starts with a handshake: the guest says who it is (the game,
// its build, a hash of the ROM's contents, the player's name); the host checks both match and sends the starting
// blob (what the game needs to start both sides alike: VF3's, the host's backup RAM and EEPROM); then both run
// frame 0 on.
//
// Each frame the host calls step() with this player's input. The input is put input-delay frames on, sent at once
// (with every input the other side hasn't acknowledged, so a lost packet costs nothing), and the frame runs with
// the other player's input guessed (the last one come) where it hasn't arrived. When it arrives and the guess was
// wrong, the next step() goes back to that frame's state and runs the frames since again (rollback, up to
// max_rollback frames: past that it waits). The two sides keep in time (the one ahead waits a frame now and then),
// compare a hash of their state every checksum_every frames, and say when the other's gone quiet or gone.
#pragma once
#include <chrono>
#include "link.h"
#include <algorithm>
#include <cstdint>
#include <deque>
#include <functional>
#include <future>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace vfnet {

constexpr int MAX_DELAY = 15;   // input delay's most, frames (Auto's at a very far opponent: ~260 ms)

constexpr int MAX_NAME = 10;   // a player's name, in letters
constexpr int MAX_EXTRA = 32;  // a game's extra in the hello (Identity::extra)

uint64_t hash64(const uint8_t *p, size_t n);   // (the default state hash: the same on every platform)

// What the session needs of the game
struct Game
{
	// The starting blob, from the host (on both sides, before frame 0): the game starts from it
	virtual bool begin(const std::vector<uint8_t> &blob) = 0;
	virtual void save(std::vector<uint8_t> &state) = 0;           // the state before the next frame
	virtual bool load(const std::vector<uint8_t> &state) = 0;
	// One frame, with both players' inputs; resim: a frame run again after a rollback (no picture or sound needed)
	virtual void advance(const uint16_t input[2], bool resim) = 0;
	// The bytes at a state's start the desync check leaves out (the game's own bookkeeping, not the same on both
	// sides); the rest is hashed in a few parts, on a thread of its own (a whole state at once on the game's thread was
	// a frame's worst cost). Called on the game's thread, as the hash starts
	virtual size_t hash_skip() const { return 0; }
	// The other side's extra (Identity::extra), before begin on both sides: a game's choices that change how its
	// match starts (VF1's: each player's fighter). Empty from a side that sends none
	virtual void peer_extra(const std::string &) {}
	// A watched match's snapshot (watch.h, Snap): what this build's states are (a number its own: another build's, or
	// another layout, never the same), 0 if they can't go to another process; the game's own to go with one (the host's,
	// for its frame: VF2's sound bytes before it); and one from another process loaded (a watcher's, the host's state
	// and extra: load's, unless a game's states hold something of its own process's)
	// A snapshot's state is made by a match's host, any host: its bytes may be anything (its hash proves nothing), so
	// load_snap takes it only if the board would make it (every value used as an index, a size, a shift, a pointer in
	// range, the frame it says the snapshot's frame), else refuses it and leaves the game as it was; and a snapshot's
	// state is read (inflated) only if its length is one this build's states can have (snap_state_bytes: least, most)
	virtual uint32_t snap_format() const { return 0; }
	virtual void snap_extra(uint32_t, std::vector<uint8_t> &out) { out.clear(); }
	virtual bool load_snap(const std::vector<uint8_t> &state, const std::vector<uint8_t> &, uint32_t) { return load(state); }
	virtual std::pair<size_t, size_t> snap_state_bytes() const { return { 0, SIZE_MAX }; }
	// A snapshot packed against what a watcher has anyway (VF3's: its own state after begin, the same on every side, and
	// what the state itself predicts), so less is sent: snap_packer, asked for on the game's thread as the copy starts,
	// is run on the snapshot's own thread after the state's hashed (the state and extra as made: it rewrites both, its
	// state's length unchanged; it holds what it needs, nothing of the game's that changes); a watcher's snap_unpack puts
	// a snapshot of snap_format back as it was made (false: not one this game packed, the state's anyhow). A game whose
	// snapshots aren't packed, none and true. snap_format_old: an older build's plain (unpacked) snapshots' format, which
	// this one still loads as they are (0 none)
	using SnapPacker = std::function<void(std::vector<uint8_t> &state, std::vector<uint8_t> &extra)>;
	virtual SnapPacker snap_packer() { return nullptr; }
	virtual bool snap_unpack(std::vector<uint8_t> &, std::vector<uint8_t> &) { return true; }
	virtual uint32_t snap_format_old() const { return 0; }
	virtual int snap_level() const { return 1; }   // (deflate's level for its snapshots, on the snapshot's own thread)
	virtual ~Game() = default;
};

// Who this side is, as the handshake compares it
struct Identity
{
	std::string game;          // "vf3"
	std::string build;         // the version (git describe): both sides' must be the same
	uint64_t content = 0;      // a hash of the ROM's contents
	std::string name;          // the player's, up to MAX_NAME letters
	std::string extra;         // the game's own, up to MAX_EXTRA printable letters (VF1: the player's fighter), or none
};

struct Config
{
	int delay = 2;             // input delay, frames (0-10)
	int max_rollback = 7;
	int checksum_every = 30;
	double frame_ms = 1000.0 / 57.524160;
	double interrupt_ms = 1000, disconnect_ms = 8000, handshake_ms = 15000;
	size_t max_blob = 4u << 20;   // the largest starting blob a guest takes (VF3's: 128 KB)
	// the host program keeps in time itself, its frames a little slower while stats().lead is over 0 (no frame
	// held back, which shows as a hitch); the session waits a whole frame only when it's this far ahead
	bool soft_sync = false;
	// a match made in a lobby: the session's token, from it (the guest's; a host takes no hello but with it), so
	// only the player who joined with the room's code gets in. 0: the guest picks one, as a direct match's
	uint64_t token = 0;
	double hard_wait_lead = 2.5;
	// the host program's real clock (ms, poll's own): read again as each packet is taken, so the packets after a slow
	// step in a poll (a game starting as its blob lands) aren't dated by the poll's start: dated too early, the hold said
	// with the next answers was too long by the stop, and the other side's round trips far too low. None: poll's time
	double (*clock)() = nullptr;
};

// Why a player left, said with the quit (Session::quit): over the ping a random match's player allows (Online)
enum : uint8_t { QUIT_TOO_FAR = 1 };
constexpr int RTT_MIN_HOLD = 60;

class Session
{
public:
	enum class State { handshake, running, ended };
	enum class End { none, quit, opponent_quit, disconnected, desync, rejected, timeout };
	struct Event
	{
		enum Kind { connected, interrupted, resumed, ended } kind;
		std::string text;      // for the player, in words
	};
	struct Stats
	{
		double rtt_ms = 0;
		uint64_t rtt_samples = 0;   // (the round trips it's from)
		// (the lowest of them: the path's own time, a busy frame at this end never in it. Only of answers made within
		// RTT_MIN_HOLD ms of hearing: a longer hold is often a side that stopped a moment and dated what it heard too early
		// (builds before the clock above), its round trip then far too low. rtt_min_n: how many it's of, 0 none yet)
		double rtt_min_ms = 0;
		int rtt_min_n = 0;
		double jitter_ms = 0;  // how much the round trip varies (its average difference from the average)
		int rollback = 0;      // the last rollback's frames
		int rollback_max = 0;  // the most in the last second
		int ahead = 0;         // frames this side is ahead of the other (time sync)
		double lead = 0;       // the same, not rounded: what soft_sync slows for
		// what this side's steps cost, ms in all (for a log: where a slow machine's time goes); hash_ms: the desync check's
		// on this thread (a hash started and its result taken, and any wait for one a save needed done: the hashing
		// itself is on a thread of its own)
		double save_ms = 0, run_ms = 0, resim_ms = 0, hash_ms = 0, step_max_ms = 0;
		// the same, of late (the fight's, not the menus'): a step's save and frame, and each frame a rollback runs again
		double step_recent_ms = 0, resim_recent_ms = 0;
		int peer_room = -1;    // the frames the other side can run again in a step and still make its frame (-1: not said yet)
		uint64_t steps = 0;
		uint64_t rollbacks = 0, resim_frames = 0, stalls = 0, waits = 0;
		double stalled_ms = 0;   // time frames were held back for the other side (stalls counts each try, a pass's: refresh-rate bound)
		uint64_t lockstep_holds = 0;   // tries a frame waited for the other side's input in lockstep (not stalls: not the delay's to fix)
	};

	// host: the starting blob is this side's; guest: it comes from the host
	Session(Link &link, Game &game, const Identity &me, const Config &cfg, bool host, std::vector<uint8_t> blob = {});

	// Packets in and out; call it often (each frame at least, and while waiting). now: milliseconds, any origin.
	void poll(double now);
	// One frame, with this player's input (bits: the game's own). False if it couldn't run yet: the handshake isn't
	// done, the other side is too far behind (max_rollback), or this side is ahead and waits a frame to keep in
	// time. Call it again next frame with the input as it is then.
	bool step(uint16_t input);
	// leave: the other side is told (and why, a QUIT_ reason: a build that doesn't know it reads a plain quit)
	void quit(uint8_t reason = 0);
	uint8_t opponent_quit_reason() const { return their_quit; }   // (End::opponent_quit: theirs, 0 none said)
	// The input delay from now on (Auto's, once the ping is known): longer repeats the input for the frames between,
	// shorter keeps the inputs already sent and takes new ones once the frames reach them
	void set_delay(int frames) { cfg.delay = std::clamp(frames, 0, MAX_DELAY); }
	int delay() const { return cfg.delay; }
	// Lockstep (a game's menus where a guess shows: VF3's character select): no frame run on a guess, the other side's
	// inputs waited for instead, so a guess put right a few frames later never shows (a face flashing as the other
	// player's cursor moved). This side's inputs then go further ahead (lockstep_delay: the trip one way and its jitter,
	// a frame over, if more than delay), so the other side, if it's in lockstep too, doesn't wait for them; one that
	// isn't (an older version) still plays: it guesses as ever, and waits to keep in time. Each side's own choice: the
	// inputs are the same either way.
	void set_lockstep(bool on);
	bool in_lockstep() const { return lockstep; }
	int delay_now() const { return lockstep ? std::max(cfg.delay, lock_delay) : cfg.delay; }   // (the delay the inputs go with)

	State state() const { return st; }
	bool game_started() const { return began; }   // (in the handshake: the game's start is running or done)
	End end_reason() const { return why; }
	bool interrupted() const { return quiet; }
	int quiet_left_s() const;   // (interrupted) the seconds before the other side's given up for gone
	bool next_event(Event &e);
	int local_player() const { return host ? 0 : 1; }
	const std::string &opponent_name() const { return their_name; }
	const std::string &opponent_extra() const { return their_extra; }   // (their Identity::extra, as it came)
	uint32_t frame() const { return cur; }           // the next frame to run
	uint32_t confirmed() const;                      // frames run with both inputs real
	const Stats &stats() const { return stats_; }
	// stalled_ms with the hold going on now (the frame being held back, so far): what's held back as it happens
	double stalled_now_ms() const
	{
		if (last_stalled == ~0u) return stats_.stalled_ms;
		return stats_.stalled_ms + std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - stalled_since).count();
	}
	void clear_step_max() { stats_.step_max_ms = 0; }   // (a log's: the worst step since it last said)
	// Every frame's inputs so far, both players' (a replay: the blob and these)
	const std::vector<uint16_t> &inputs(int player) const { return player == local_player() ? local : remote; }
	const std::vector<uint8_t> &blob() const { return start_blob; }
	// This side's desync check's hashes of late (frame: the state before it), the confirmed frames' only: what a match's
	// watchers check their own game against (watch.h)
	const std::map<uint32_t, uint64_t> &hashes() const { return my_hash; }
	// The newest confirmed frame whose state (the state before it) this side still keeps: a watched match's snapshot
	// is made from it (watch.h, Snapper), off this thread. Its bytes, nullptr if none; they stay as they are until the
	// step that runs frame + kept_for() (that one may save over them), so they may be read meanwhile
	const std::vector<uint8_t> *kept_state(uint32_t &frame) const;
	uint32_t kept_for() const { return uint32_t(ring.size()); }
	void set_local_flags(uint8_t f) { my_flags = f; }   // e.g. 1: in the menu (shown to the other player)
	// The frames this side can run again in one step and still make its frame (told the other side: its input delay
	// covers what this side can't, so a rollback here never makes a frame late; AutoDelay::rollback_room)
	void set_room(int frames) { my_room = uint8_t(std::clamp(frames, 0, 30)); }
	std::function<void(const std::string &)> trace;   // the handshake's steps, in words (for a log)
	uint8_t remote_flags() const { return their_flags; }

	// (the protocol's version: both sides must have the same)
	static constexpr uint16_t PROTOCOL = 2;

private:
	Link &link;
	Game &game;
	Identity me;
	Config cfg;
	bool host;
	State st = State::handshake;
	End why = End::none;
	uint8_t their_quit = 0;
	std::deque<Event> events;
	std::string their_name, their_extra;
	Stats stats_;
	double now = 0, started = 0, last_heard = 0, last_sent = 0, last_hello = 0;
	bool quiet = false, began = false, restart_clock = false;

	// the starting blob (the host's; the guest's as it comes, in chunks)
	std::vector<uint8_t> start_blob;
	std::vector<bool> chunk_have;
	uint32_t chunks_acked = 0, blob_size = 0, chunk_count = 0;
	// the host's, at random in its welcome: the guest's acks and ready say it back, so the settings (tens of KB)
	// only go to an address that's shown it gets what's sent there (else a hello forged with someone else's address
	// sent them there: 33 KB for a 34-byte packet)
	uint64_t nonce = 0;
	bool proven = false;
	int welcomes = 0;
	void send_welcome();

	// the rollback
	uint32_t cur = 0;                      // the next frame to run
	bool lockstep = false;
	int lock_delay = 0;                    // (lockstep's delay: kept to the most the trip has wanted in it)
	int lockstep_delay() const;            // (what the trip wants now)
	uint32_t last_stalled = ~0u;           // (the frame being held back for the other side, and since when: stalled_ms)
	std::chrono::steady_clock::time_point stalled_since{};
	std::vector<uint16_t> local, remote;   // per frame: this side's inputs (delay frames ahead), the other's as come
	std::vector<uint16_t> guessed;         // per frame: the other side's input it ran with
	uint32_t rollback_from = UINT32_MAX;   // the first frame whose guess was wrong
	uint32_t their_ack = 0;                // how many of this side's inputs the other side has
	std::vector<std::vector<uint8_t>> ring;   // the state before frame f at f % size
	std::vector<uint32_t> ring_frame;          // (which frame's each slot holds: UINT32_MAX none)
	uint32_t their_frame = 0;              // the other side's frame, as last told, and when
	double their_frame_at = 0;
	int their_adv = 0;
	std::deque<int> adv_mine, adv_theirs;  // (the last second's, for time sync)
	int wait_cool = 0;
	std::deque<std::pair<double, int>> recent_rollbacks;

	// checksums: this side's and the other's, by frame
	uint32_t next_check = 0;
	struct { bool on = false; uint32_t frame = 0; int part = 0; uint64_t h = 0; } hashing;   // (one in parts)
	static constexpr int HASH_PARTS = 4;
	// A checkpoint's state hashed whole on a thread of its own, the same parts so the same value (hashing.on while it
	// runs); its ring slot isn't saved over till it's done (hash_wait). Declared after the ring: destroyed, so waited
	// for, first. VFNET_HASH_ON_STEP=1 (hash_async false): a part each step on this thread, as before
	std::future<uint64_t> hash_job;
	bool hash_async = true;
	void hash_wait(uint32_t slot);   // (a slot about to be saved over: its hash, if one's running on it, done first)
	std::map<uint32_t, uint64_t> my_hash, their_hash;

	// round trips: the other's last clock, when it came
	uint32_t their_t = 0;
	double their_t_at = 0;
	bool have_their_t = false;

	uint8_t my_flags = 0, their_flags = 0, my_room = 255;   // (255: not known yet)

	// The session's token: the guest's, chosen at random and sent in its hello; every packet after carries it and
	// one without it is dropped (a third party who can't see the packets can't put one in)
	uint64_t token = 0;
	bool have_token = false;
	std::vector<uint8_t> out(uint8_t type) const;

	void finish(End e, const std::string &text);
	void send_packet(const std::vector<uint8_t> &p);
	void send_hello();
	void send_blob();
	void send_chunks(uint32_t from_chunk, uint32_t to_chunk);
	double blob_moved = 0;   // (when the settings' window last moved on, or went again)
	void send_inputs();
	bool receive(const std::vector<uint8_t> &p);   // false: not this session's
	void handle(const std::vector<uint8_t> &p);    // (this session's: its token checked)
	void guest_failed();
	void got_inputs(uint32_t first, const uint16_t *in, uint32_t n);
	void start_running();
	void run_frame(uint32_t f, bool resim);
	void check_hashes(bool work);   // work: a hash started now, or a part of one done (a step's; a packet's only compares)
	uint16_t remote_input(uint32_t f) const;
};

// Auto's input delay for a connection: as little as keeps the game at its full speed. The frames guessed (the
// one-way trip and its jitter, less the delay) kept within target_rollback, so the game is never held back for the
// other side's inputs at any ping, and never less than floor: the rollback hides the rest, as it's there for, and
// a far opponent costs input delay, not frames.
int auto_delay(double rtt_ms, double jitter_ms, double frame_ms, int target_rollback, int floor);

// Auto's delay through a match: the first as soon as the ping's known (the character select); up once the ping's
// wanted more for half a second, or frames are being held back for the other side (a slowdown: an input held a
// frame longer is the lesser), a frame at a time every 6 (a jump of several, one input held that much longer, is
// felt); down only between rounds (a press dropped otherwise), once a lower one's been enough for 10 s with a
// tenth more ping to spare (no see-saw at a boundary), and not below one the holding back called for, for a minute.
class AutoDelay
{
public:
	bool slow = false;   // this machine: a frame's step past 7 ms (a Steam Deck: each frame run again costs it dear)
	double frame_ms = 1000.0 / 57.524160;
	int want(const Session::Stats &s) const;
	int rollback_room(const Session::Stats &s) const;   // the frames a rollback may run again here without a late step
	// Each frame: the delay to change to now, or -1; why it changed in `why`
	int update(const Session &session, double now_ms, bool between_rounds);
	std::string why;
private:
	bool started = false;
	double checked_at = 0, lower_since = -1, higher_since = -1, floor_until = 0, started_at = 0, lowered_at = -1e9;
	int higher_least = 0;   // (the least the ping's wanted while it's wanted more)
	bool held_before = false;   // (the last 3 s held frames back too)
	bool judging = false;   // (a raise for frames held back being judged: did it hold back fewer?)
	int judged = 0, stalls_useless = 0;
	uint64_t held_at_raise = 0, held_after = 0;
	double stalls_off_until = 0;   // (no raise for frames held back till then: they weren't the delay's)
	uint64_t stalls_at = 0;
	int floor = 0;    // (a delay the holding back called for: kept a while)
	int floor_ping = 0;   // (what the ping wanted then)
	int target = -1;  // (raising to: a frame at a time)
	uint32_t stepped_at = 0;
};

} // namespace vfnet
