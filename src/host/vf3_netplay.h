// VF3 in a netplay session (src/net): the board as the session's Game. What both sides start from (the host's
// backup RAM and EEPROM, so the same arcade settings and rankings), how they start (the PC way on both: free play,
// the FREE PLAY notices hidden, the boot run unseen), each player's switches as an input word, and the MIDI
// bytes for the sound board under rollback.
#pragma once
#include "../machine/model3.h"
#include "../net/session.h"
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace vf3net {

// The online version: what the handshake and the lobby compare (vfnet::Identity::build), not the release's. Two builds
// with the same one must run a match identically, so it changes only with what a match depends on: the game's code
// (the board, the recompiler, their compiler flags), this adapter (the start, the inputs, the settings it forces), the
// match's settings (online.cpp's config(): the desync check's frames and the rest) or src/net's protocol. A release
// that changes only the picture, the menus, the GPU or the packaging keeps it, and its players still play everyone on
// the release before. It stays the online preview's tag for now: v0.1.8 runs the same game as the preview's hotfix 3
// (220c2e7), whose builds send exactly this. (A wrong one ends a match as a desync: vf3soak --hashes against the last
// release's file says whether the game changed. A new one is named after the release that brings it.)
inline constexpr const char *NET_VERSION = "v0.1.7-online-preview";
// Dural on the select's flag on the online version, Revision D's and Team Battle's: "+dural3" since her patches
// changed again (issue #23: each Dural's half of her reflection redone in turn, so two on screen both get theirs;
// before it Revision D's "+dural2", her reflection's place by her side, and Team Battle's "+dural"), so a match never mixes
// them (the program's words are in RAM, in the desync check's state: a "+dural" build of v0.1.15 or before and this
// one would go out of step at the first check)
inline constexpr const char *DURAL_FLAG = "+dural3";
// Game > Customize's looks: this flag on a Customize build's online version, "+looks1" from Customize's first release on
// (the unreleased builds' "looks1" to "looks10", as heads and bodies changed what a look draws, never went out); a flag
// of its own each time two builds would draw or play a look differently (their looks then never meet: both sides play
// as made, never refused), so the other side knows whether to send its look and play both (Adapter's extras); a
// watched looks match's terms carry it, so a game without looks says it's another version's
inline constexpr const char *LOOKS_FLAG = "+looks1";
// The one switch for Customize, the whole of it: false, and this build has none: no Customize row or preview, no
// looks worn offline (looks.ini beside settings.ini never read or written, so a test build's looks stay in it), and
// online just as v0.1.23-alpha, the last release without it: no "+looks1" on the version or among the flags taken, no
// look sent in the hello, a looks match's terms another version's, the room's rule as that release's. true brings all
// of it back as it was (nothing removed, only passed by).
inline constexpr bool CUSTOMIZE_ON = false;
// (a looks match's watch blob: the start blob, then this section: magic, each player's extra, a byte its length first)
std::vector<uint8_t> watch_blob_looks(const std::vector<uint8_t> &blob, const std::string &p1, const std::string &p2);
// And the flag v0.1.16-alpha has (Revision D's "+dural2", Team Battle's "+dural"): a match on it plays her as that
// version does, its patches without issue #23's fix (Model3::set_dural's `legacy`), so a newer build still plays an
// older one with Dural on (the reflection's old glitch with two Durals, gold 1P and chrome 2P, as there)
inline const char *legacy_dural_flag(bool tb) { return tb ? "+dural" : "+dural2"; }
// The online version a build plays as: NET_VERSION for a release (its version a release's name, as the release kit
// builds it, or a build at a tag: "v0.1.8-alpha"), else the build's own version (git describe's "v0.1.8-alpha-3-gabc1234"
// between releases, a bare commit, "dev"), so a test build, which may carry a change to the game, never meets the
// release's players: only the same build
std::string online_version(const std::string &build);
// Random and room matches across settings (issues #25, #32): a build that has these sends the lobby, besides its own
// online version, a pool (the online version with HOST_TERMS_FLAG: everyone on it plays the host's settings) and the
// flags it can play an older build's way (its accepts). The lobby answers with the match's terms ("as"): the pool, a
// match on the host's stage select, Dural and Team Battle mode (the start blob's trailer, below), or one side's own
// online version, played exactly as a build of that version plays it (its flags). The handshake compares the terms.
// A change to what a pool match plays (Dural's patches, the trailer) is a new flag here ("+host2")
inline constexpr const char *HOST_TERMS_FLAG = "+host1";
std::string pool_version(const std::string &online);   // (online's base, before any "+", with HOST_TERMS_FLAG)
// What a build plays a match as, from the lobby's terms: host_terms (the pool's), else that version's flags (a
// version with another base, or a flag this build hasn't got: false, not played)
// (host_terms with dural: the pool's marked "+dural3" (both games), either player's Play as Dural)
// (team_one: Team Battle's mode an older version's terms play, 1 vs 1 with "+1v1", else 3 vs 3; -1 the host's own, a pool's)
// (dural_legacy: Dural on an older version's flag, legacy_dural_flag: v0.1.16-alpha's patches)
struct Terms { bool host_terms = false, dural = false, dural_legacy = false, stage = false, looks = false; int team_one = -1; };
bool terms_of(const std::string &terms, const std::string &own, const std::string &pool, bool tb, Terms &out);

// The addresses below are Revision D's, kept in the board's profile (src/machine/profile.h): the boot, unseen, up
// to the SEGA logo (as the PC way's, main.cpp): 960 frames, the profile's boot_frames; the arcade's VS stage
// select in its backup RAM (found by changing it): 0x1E017, its settings' at + stage_select. Its test menu names
// 0 CHALLENGER and 1 OFF (Revision D, 2 on not a value); Team Battle's 2 VARIABLE and 3 FULL too.
inline size_t stage_select(const m3::Model3 &board) { return board.profile->settings.at + size_t(board.profile->settings.stage_select); }
// The game's count of the matches between two players since it was switched on (a word of RAM, r13 - 0x1f80: the
// profile's versus_count, 0x106080): each one's stage is the next of a list of 16 in its program (0x76fd6, at
// (count + 1) % 16), the stage select off. An
// arcade's ran all day, so a challenge's stage was anyone's guess; a game just booted has 0, and its first match
// between two players is always on the same stage (the lava's). Set after the boot: where in the list it starts.
void set_versus_count(m3::Model3 &board, uint32_t count);
uint32_t random_versus_count();   // (0 to 15, a fresh one each call)
// The game's random numbers' seed (the profile's random_seed): offline only, after the boot (online, both sides boot
// the same and the seed stays the boot's)
void set_random_seed(m3::Model3 &board, uint32_t seed);

// A player's switches as the session's input word (coin, start, the stick, the four buttons; never test or
// service), and back
uint16_t pack(const m3::Controls &c, int player);
void unpack(uint16_t bits, int player, m3::Controls &c);

// The select in lockstep (Session::set_lockstep) or not: off for VF3, which plays the select on guesses as every
// public release has. On (hotfix 2, never released), a match against an older build or a far opponent through a
// relay waited for the other side's inputs in the select and after blips of its byte mid-match, and a player saw fights
// drop to 40 fps (28 Oct, v0.1.11-alpha's check, 180 ms to Japan) where v0.1.10-alpha held 57.5. VF1 and VF2, whose
// online play every player gets with lockstep from its first release, keep it.
constexpr bool SELECT_LOCKSTEP = false;


// A hash of the ROM's contents as loaded (the FREE PLAY notices as they are in the ROM, hidden or not)
uint64_t content_hash(m3::Model3 &board);
// Every online match first to 3 rounds: the blob's copy of the host's backup RAM has Rounds to win (vs player) (the
// profile's settings.rounds_vs, a plain byte: no checksum, the Arcade settings menu writes it as it is) at this, the
// host's own setting untouched. A guest plays the blob's backup RAM as it is (Adapter::begin), so a guest of any
// version plays it, in step; an older host's blob has its own setting
inline constexpr int ONLINE_VS_ROUNDS = 3;
// The host's starting blob: its backup RAM (Rounds to win (vs player) ONLINE_VS_ROUNDS) and EEPROM, and where the
// stages' list starts (random_versus_count)
std::vector<uint8_t> start_blob(const m3::Model3 &board);
constexpr uint16_t START_BUTTON = 256;   // (the input word's Start: pack's)
// The character select on screen: a byte of RAM (the profile's scene, 0xe4046) 5 from the first frame after Start
// to the VS screen, and never elsewhere (0 at the boot, the title and the attract, 4 at the VS screens and fights, 7 between a 1P run's
// fights; found by probing every byte of RAM over two 9,000-frame runs, a 1P and a 2P). A match plays it in
// lockstep (vfnet::Session::set_lockstep): no frame on a guess, so a face never flashes as a guess is put right.
inline int scene_byte(const m3::Model3 &board) { const size_t a = board.profile->scene; return a && board.ram.size() > a ? board.ram[a ^ 3] : -1; }
inline bool in_select(const m3::Model3 &board) { return scene_byte(board) == 5; }
// Who's pressed Start into the game, from that press on (the select, before any fight: the score's playing byte is set
// only once a fight starts, so a lone player shows there only against the computer): the byte at 0x10009F in both
// programs, bit 0x10 player 1, 0x20 player 2 (found by RAM diffs, Revision D and Team Battle: 0x01 nobody, 0x11 player 1,
// 0x31 both, 0x22 player 2 alone, 0x32 then player 1 too). Bit 0 player 1, bit 1 player 2
inline uint8_t joined(const m3::Model3 &board) { return uint8_t((board.ram[0x10009F ^ 3] >> 4) & 3); }

// The score between the two players, read from the game's own RAM after each frame (as Fightcade's detectors do,
// tools/vf3detect.cpp found where; the profile's rounds_p1, rounds_p2 and playing): each player's rounds won in the
// match on now (0x10601a, 0x10601b: both back to 0 when it's over), and which players are playing (0x106029: bit 0
// player 1, bit 1 player 2; a side not playing is the CPU's). A match counts only if both were playing at each round it was won (not the winner's
// fights against the CPU after it, nor one a challenger broke into); each reading only once it's held 30 frames,
// longer than any rollback, so a guessed frame never scores.
struct Score
{
	int matches[2] = {}, rounds[2] = {};   // between the two players: matches won, and rounds won in them
	void frame(const m3::Model3 &board);
	// (the same from bytes read before: a frame's rounds and who's in, the adapter's as each frame ran (Online's held reading
	// from frames run for good only); bytes: those of the board as it is now, false not known for this program
	void feed(const uint8_t r[3]);
	static bool bytes(const m3::Model3 &board, uint8_t r[3]);
	int players() const { return playing; }
	uint8_t players_now() const { return now[2]; }   // (as the RAM has it this frame, not yet held: when one went out)
	uint8_t rounds_now(int p) const { return now[p]; }   // (a player's rounds won in this match, as the RAM has it this frame)
	int round_ends = 0;   // (each round's end, any players': a moment no one's in control, ~2 s while the game shows who won)   // (who's in the game, as held: bit 0 player 1, bit 1 player 2)
private:
	uint8_t seen[2] = {}, now[3] = {}, playing = 0;
	int held = 0;
	bool versus = false;   // (the match on now: both playing at every round so far)
};

class Adapter : public vfnet::Game
{
public:
	std::function<void(uint32_t f)> after_frame;   // (each frame as it runs, a guess or again: its number; the board as it left it)
	explicit Adapter(m3::Model3 &board) : board(board) {}

	// Set by the host program:
	// one frame (the controls are set): resim, a frame run again (no picture, no sound needed). Default:
	// board.run_frame(). Whatever takes the frame's MIDI bytes for the sound board calls take_midi (else the
	// adapter does after the frame, and gives them to midi_out).
	std::function<void(bool resim)> run;
	std::function<void()> program_changed;     // the CROM changed (the recompiled code must be made again)
	// Dural on the select (Cheats) in this match: both sides the same (their online versions match, "+dural"
	// on it: the host program sets both), her patches applied at the start (Model3::set_dural)
	bool dural = false;
	bool dural_legacy = false;   // (her patches v0.1.16-alpha's: the match's terms on its flag, both sides the same)
	bool dural_refused = false;  // (begin: the host's blob had Dural otherwise than the terms: refused, said in the log)
	// The arcade's stage select in this match (Online > Settings: "+stage" on the online version, both sides the
	// same): on, CHALLENGER (0), the challenger picks and so the loser on every rematch; off (as every build before
	// it), OFF (1)
	bool stage_select_on = false;
	// The match plays the host's settings (the pool's terms): the host's blob with its stage select and Dural after
	// it (host_blob), the guest's own dural and stage_select_on set from it at the start; off, the blob as ever
	bool host_terms = false;
	// Team Battle's mode in the host's blob: an older version's terms' (1 vs 1 with "+1v1", 0 for 3 vs 3), as that
	// version's host sends it; -1 the host's own (a pool match, or no Team Battle)
	int team_one = -1;
	// Game > Customize's looks (one a side, looks::online_extra's form: "C" none, "C..." a look): this side's own extra
	// and the other's (peer_extra), and whether the match plays them: both sides' extras a look's form, so both games
	// know looks (the lobby's word: LOOKS_FLAG in the other's version); then both looks put on both boards from the
	// cold start (Customize's patches and its table: customize.h), each side's on its fighter. Otherwise every fighter
	// as made, Customize's patches off: a release's game, the same on both sides. extras[0] player 1's (the host's)
	std::string own_extra, their_extra, extras[2];
	bool hosting = false, looks_match = false;   // (looks_match: both games know looks and either side wears one)
	// (a watcher's: both players' extras from the watched match's start blob, its looks section)
	bool watch_looks = false;
	void peer_extra(const std::string &e) override { their_extra = e; }
	std::vector<uint8_t> host_blob() const;
	std::function<void()> settle;              // before a save or load: anything running alongside the board waits
	std::function<void(const std::vector<uint8_t> &)> midi_out;   // bytes for the sound board
	std::function<void()> on_begin;            // a match's start, before the board is set up for it (keep the player's NVRAM)
	std::function<void()> booting;             // now and then in the match's boot (seconds of frames: the window's events)
	// (a watcher catching up from the match's start, unseen: the frames' sound bytes not played as they run, a burst,
	// but given to midi_unheard, a frame's at a time (none too), for the sound board to run through unheard, in time,
	// as a from-the-start watcher's ran them: dropped, as before, a watcher heard no music till the next round's song.
	// Only what's heard, never the game)
	bool mute = false;
	std::function<void(const std::vector<uint8_t> &)> midi_unheard;   // (none: they're dropped)
	// (and how many of them the sound board has still to run: a watcher catching up waits for it past UNHEARD_AHEAD
	// (Online::step), so its board is a from-the-start watcher's when the picture's up; 0 none waiting)
	std::function<size_t()> midi_unheard_waiting;
	std::function<void(bool)> dsp_skip;   // (6b: a catch-up far from the live point: the sound board's DSP skipped, the host's scsp)
	static constexpr size_t UNHEARD_AHEAD = 120;

	bool begin(const std::vector<uint8_t> &blob) override;
	void save(std::vector<uint8_t> &state) override;
	bool load(const std::vector<uint8_t> &state) override;
	void advance(const uint16_t input[2], bool resim) override;
	// (the state's hash without its header: that's this board's own bookkeeping, not the game's)
	uint64_t hash(const std::vector<uint8_t> &state);
	// (tests, VF3_TEST_DESYNC_AT=F: in this process's first match, from its frame F the hash skips a byte more, so the
	// two sides' desync check disagrees, as a real desync's would; the game itself the same)
	size_t hash_skip() const override { return m3::Model3::STATE_HEADER + (test_desync_from && frame >= test_desync_from ? 1 : 0); }
	uint32_t test_desync_from = 0;
	// (a watched match's snapshot: this build's states, as its online version and the state's own version and layout
	// make them; another number for any other)
	uint32_t snap_format() const override;
	// (a snapshot's state, any host's: refused unless the board would make it (Model3::state_sane, the reader's checks)
	// and its frame is the snapshot's; refused, the board and this as they were)
	bool load_snap(const std::vector<uint8_t> &state, const std::vector<uint8_t> &extra, uint32_t frame) override;
	std::pair<size_t, size_t> snap_state_bytes() const override;
	// (packed against the match's state after begin, which a watcher makes too, from the start blob: snap_pack, below;
	// an older build's plain ones still taken)
	SnapPacker snap_packer() override;
	bool snap_unpack(std::vector<uint8_t> &state, std::vector<uint8_t> &extra) override;
	uint32_t snap_format_old() const override;
	// (6: packed, 3.0-3.9 MB a snapshot in 0.4-0.6 s of a thread of its own on a slow machine; 9 only 0.5% less, in 2.5 times that)
	int snap_level() const override { return 6; }
	// The MIDI bytes to send the sound board now, after a frame (board.midi emptied). The sound board can't go back, so
	// under rollback (issue: a player's sound out of step at 228 ms, nearly every frame run again) each frame's sound
	// commands (A0, request, value) go as:
	// - the game's effects, voices and announcer (requests 0x11-0x14, docs/step4-game.md): at once the first time a
	//   frame runs, a guess's as much as a certain one's (no hit's sound waits for the other side's input);
	// - every other command (the music, its volume and fades, the sound program's state) and a frame's bytes that
	//   aren't all commands: only once the frame is run for good (both players' inputs here, `known`), in the frames'
	//   order, so the music is always the straight run's; a frame after one waiting with them waits too (its effects
	//   never before the music's command the game made first);
	// - once a frame is run for good, its effects that went with no guess (the guess made none, or another) go then,
	//   late (a late sound beats a missing one); one a guess sent within SOUND_NEAR frames of it counts as its own (sent
	//   early or late by those frames, never twice); one a guess sent that the game never made stays heard (a stray).
	// Without `known` (a watcher, a straight run: every frame for good at once) the bytes go as the frames make them.
	void take_midi(std::vector<uint8_t> &out);
	uint32_t frame_now() const { return frame; }   // (the frame running now, or the next: tests' logs)
	// The frames whose inputs are all here, both players' (the session's other player's inputs come: a frame before
	// this, run, is run for good); unset or UINT32_MAX, all of them
	std::function<uint32_t()> known;
	static constexpr uint32_t SOUND_NEAR = 4;
	// what take_midi did, since the match's start (the log's): effects sent once their frame was run for good (none
	// went with a guess), effects a guess sent that the game never made, music commands held for their frame's inputs
	// (and how many frames it was behind then at most), frames held behind one
	struct SoundStats { uint64_t late = 0, stray = 0, held = 0, waited = 0; uint32_t held_most = 0; };
	SoundStats sound_stats;

	// tests: the state's hash after each frame a multiple of this, the last time it ran (0: none kept)
	uint32_t checkpoint_every = 0;
	std::map<uint32_t, uint64_t> checkpoints;

private:
	std::shared_ptr<const std::vector<uint8_t>> snap_base;   // (the state after begin: what a snapshot's packed against)
	bool packs() const;   // (snapshots packed: snap_format's, snap_packer's; without, plain ones of snap_format_old's)

	m3::Model3 &board;
	uint32_t frame = 0;   // the session's frame the board is at
	// per frame (those not yet run for good, and SOUND_NEAR before them): its MIDI bytes as its last run made them,
	// whether they hold anything but effects (its first run: nothing sent then), whether its first run was a guess, the effects a guess sent for it not
	// yet matched with a frame's own
	struct SoundFrame { std::vector<uint8_t> bytes; std::vector<uint16_t> guessed; bool held = false, guess = false; };
	std::map<uint32_t, SoundFrame> sound;
	uint32_t sound_final = 0;   // (the frames before it settled: their sound sent)
	void settle_sound(uint32_t f, std::vector<uint8_t> &out);
	bool take_guessed(uint32_t f, uint16_t command);
	std::vector<uint8_t> check_buf;
	std::vector<uint16_t> scratch_cmds;
	bool midi_taken = false;
};

// A watched match's snapshot, packed (Adapter::snap_packer; 28 MB deflated was 5.6-5.9 MB, packed 3.0-3.9): each 64-byte
// block of the state after its header as the difference (exclusive or) from a guess the watcher makes too, the guess's
// kind a byte a block (`kinds`, the snapshot's extra): the match's state after begin at the same place (`base`, the same
// on every side: a watcher begins it from the start blob; most of the memories as they were, the culling RAM a few bytes
// off), nothing (new data: an unrelated block's bytes cost more as a difference than as they are), or in the texture RAM
// a mipmap's level made from the level above it, as the arcade's own mostly are (each colour of 2 x 2 texels averaged,
// rounded down: that level's rows put back before it); the texture RAM's differences then in 64 x 64 squares. Exact
// whatever the guess (only the size depends on it); the header as it is. tex_at: the texture RAM's place in the state
// (2048 x 2048 16-bit texels). What's left is mostly the textures' own (level 0: 2.1-2.6 MB), which only the game's own
// unpacking of its ROM makes
void snap_pack(const std::vector<uint8_t> &base, size_t tex_at, std::vector<uint8_t> &state, std::vector<uint8_t> &kinds);
bool snap_unpack(const std::vector<uint8_t> &base, size_t tex_at, std::vector<uint8_t> &state, const std::vector<uint8_t> &kinds);

} // namespace vf3net
