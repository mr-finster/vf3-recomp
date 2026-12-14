#include "vf3_netplay.h"
#include "looks.h"
#include "../machine/customize.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <random>

namespace vf3net {

namespace {

// The switches' places in the input word
enum : uint16_t { UP = 1, DOWN = 2, LEFT = 4, RIGHT = 8, PUNCH = 16, KICK = 32, GUARD = 64, ESCAPE = 128, START = 256, COIN = 512 };
static_assert(START == START_BUTTON);

constexpr uint32_t BLOB_MAGIC = 0x42334656;   // "VF3B"
constexpr uint32_t TERMS_MAGIC = 0x48334656;   // "VF3H": the host's settings after the blob (a pool match's)
constexpr size_t TERMS_SIZE = 8;               // (magic, then: 1, stage select, Dural, 0)

} // namespace

uint16_t pack(const m3::Controls &c, int p)
{
	return uint16_t((c.up[p] ? UP : 0) | (c.down[p] ? DOWN : 0) | (c.left[p] ? LEFT : 0) | (c.right[p] ? RIGHT : 0) |
	                (c.punch[p] ? PUNCH : 0) | (c.kick[p] ? KICK : 0) | (c.guard[p] ? GUARD : 0) | (c.escape[p] ? ESCAPE : 0) |
	                (c.start[p] ? START : 0) | (c.coin[p] ? COIN : 0));
}

void unpack(uint16_t b, int p, m3::Controls &c)
{
	c.up[p] = b & UP; c.down[p] = b & DOWN; c.left[p] = b & LEFT; c.right[p] = b & RIGHT;
	c.punch[p] = b & PUNCH; c.kick[p] = b & KICK; c.guard[p] = b & GUARD; c.escape[p] = b & ESCAPE;
	c.start[p] = b & START; c.coin[p] = b & COIN;
	c.test[p] = c.service[p] = false;
}

std::string online_version(const std::string &b)
{
	// a release's name: v, three numbers, and maybe a word after them (-alpha, -online-preview), not git describe's
	// -<commits>-g<commit> (a build between releases)
	size_t i = 0;
	auto number = [&] { const size_t at = i; while (i < b.size() && isdigit((unsigned char)b[i])) i++; return i > at; };
	bool release = !b.empty() && b[i++] == 'v' && number() && i < b.size() && b[i++] == '.' && number() && i < b.size() && b[i++] == '.' && number();
	if (release && i < b.size()) {
		release = b[i] == '-' && i + 1 < b.size() && islower((unsigned char)b[i + 1]);
		for (size_t k = i + 1; release && k < b.size(); k++)
			release = islower((unsigned char)b[k]) || isdigit((unsigned char)b[k]) || b[k] == '-';
		// (a name's last parts "-<n>-g<hex>": git describe's between releases)
		const size_t g = b.rfind("-g");
		if (release && g != std::string::npos && g > i && g + 2 < b.size()) {
			size_t d = b.rfind('-', g - 1);
			const std::string n = b.substr(d + 1, g - d - 1), h = b.substr(g + 2);
			const bool num = !n.empty() && n.find_first_not_of("0123456789") == std::string::npos;
			const bool hex = h.find_first_not_of("0123456789abcdef") == std::string::npos;
			if (num && hex) release = false;
		}
	}
	return release ? NET_VERSION : b;
}

uint64_t content_hash(m3::Model3 &b)
{
	const bool hidden = !b.free_play_text.empty(), dural = b.dural_on(), offline = b.dural_offline, legacy = b.dural_legacy;
	if (hidden) b.show_free_play_text();
	if (dural) b.set_dural(false);   // (Play as Dural's patches aside: online plays without them)
	const bool looks = b.customize_on();
	if (looks) b.customize_crom(false);   // (Customize's too: its looks only between games that both know them)
	uint64_t h = 0;
	for (const std::vector<uint8_t> *v : { &b.crom, &b.banked, &b.vrom, &b.sound_rom, &b.samples })
		h = h * 0x100000001B3ull ^ vfnet::hash64(v->data(), v->size());
	if (hidden) b.hide_free_play_text();
	if (dural) b.set_dural(true, offline, legacy);
	if (looks) b.customize_crom(true);
	return h;
}

void set_versus_count(m3::Model3 &b, uint32_t count)
{
	if (b.profile->versus_count) memcpy(b.ram.data() + b.profile->versus_count, &count, 4);   // (0: not known for this program)   // (the RAM's words in the host's order)
}

void set_random_seed(m3::Model3 &b, uint32_t seed)
{
	if (b.profile->random_seed) memcpy(b.ram.data() + b.profile->random_seed, &seed, 4);   // (the RAM's words in the host's order)
}

uint32_t random_versus_count()
{
	return std::random_device{}() % 16;
}

std::vector<uint8_t> start_blob(const m3::Model3 &b)
{
	std::vector<uint8_t> out(4);
	memcpy(out.data(), &BLOB_MAGIC, 4);
	out.insert(out.end(), b.backup.begin(), b.backup.end());
	// (Rounds to win (vs player) ONLINE_VS_ROUNDS in the blob's copy, when the game has written its settings: 2-5 there)
	if (const m3::Profile::Settings &set = b.profile->settings; set.at && set.at + size_t(set.rounds_vs) < b.backup.size()) {
		uint8_t &rounds = out[4 + set.at + size_t(set.rounds_vs)];
		// (tests: VF3_TEST_VS_ROUNDS=n, shorter matches for a run with many of them; the host's, which both play)
		static const int test_rounds = getenv("VF3_TEST_VS_ROUNDS") ? std::clamp(atoi(getenv("VF3_TEST_VS_ROUNDS")), 1, 5) : 0;
		if (rounds >= 2 && rounds <= 5) rounds = uint8_t(test_rounds ? test_rounds : ONLINE_VS_ROUNDS);
	}
	const uint8_t *e = reinterpret_cast<const uint8_t *>(b.eeprom.regs);
	out.insert(out.end(), e, e + sizeof b.eeprom.regs);
	out.push_back(uint8_t(random_versus_count()));
	return out;
}

std::string pool_version(const std::string &online)
{
	return online.substr(0, online.find('+')) + HOST_TERMS_FLAG;
}

bool terms_of(const std::string &terms, const std::string &own, const std::string &pool, bool tb, Terms &out)
{
	out = {};
	// (the pool's: the host's settings, Dural on the select when the lobby marks it, either player having her on)
	// (a watched looks match's terms: its own with Customize's flag after them)
	if (CUSTOMIZE_ON && terms.size() > strlen(LOOKS_FLAG) && terms.compare(terms.size() - strlen(LOOKS_FLAG), std::string::npos, LOOKS_FLAG) == 0) {
		if (!terms_of(terms.substr(0, terms.size() - strlen(LOOKS_FLAG)), own, pool, tb, out)) return false;
		out.looks = true;
		return true;
	}
	if (terms == pool) { out.host_terms = true; return true; }
	if (terms == pool + DURAL_FLAG) { out.host_terms = out.dural = true; return true; }
	if (terms == pool + legacy_dural_flag(tb)) { out.host_terms = out.dural = out.dural_legacy = true; return true; }   // (an older version's)
	const std::string base = own.substr(0, own.find('+'));
	if (terms.compare(0, base.size(), base) != 0 || (terms.size() > base.size() && terms[base.size()] != '+')) return false;
	for (size_t at = base.size(); at < terms.size();) {   // (each "+flag": only those a build of this one's has)
		const size_t next = terms.find('+', at + 1);
		const std::string f = terms.substr(at, next == std::string::npos ? std::string::npos : next - at);
		if (f == DURAL_FLAG && !out.dural) out.dural = true;
		else if (f == legacy_dural_flag(tb) && !out.dural) out.dural = out.dural_legacy = true;
		else if (f == "+stage" && !out.stage) out.stage = true;
		else if (tb && f == "+1v1" && out.team_one < 0) out.team_one = 1;   // (Team Battle's 1 vs 1: the host's blob sets it)
		else if (CUSTOMIZE_ON && f == LOOKS_FLAG && !out.looks) out.looks = true;   // (Customize's looks: the extras say whose)
		else return false;
		at = next == std::string::npos ? terms.size() : next;
	}
	if (tb && out.team_one < 0) out.team_one = 0;   // (without "+1v1": 3 vs 3, as that version's host has it)
	return true;
}

std::vector<uint8_t> Adapter::host_blob() const
{
	std::vector<uint8_t> out = start_blob(board);
	// (an older version's terms: its Team Battle mode, as its host's NVRAM has it, whatever this host's own)
	if (const m3::Profile::Settings &set = board.profile->settings; team_one >= 0 && set.team_mode && set.at &&
		set.at + size_t(set.team_mode) < board.backup.size())
		out[4 + set.at + size_t(set.team_mode)] = uint8_t(team_one);
	// (Team Battle 3 vs 3 is never one round: its VS screen waits for ever with 1 (the room spec's ROM checks). No setting
	// gives it online (the Arcade settings 2-5, the blob's ONLINE_VS_ROUNDS), but a test's VF3_TEST_VS_ROUNDS=1 or a host's
	// backup RAM with 1 would: ONLINE_VS_ROUNDS then)
	if (const m3::Profile::Settings &set = board.profile->settings; set.team_mode && set.at &&
	    set.at + size_t(std::max(set.team_mode, set.rounds_vs)) < board.backup.size() && out[4 + set.at + size_t(set.team_mode)] == 0 &&
	    out[4 + set.at + size_t(set.rounds_vs)] == 1)
		out[4 + set.at + size_t(set.rounds_vs)] = uint8_t(ONLINE_VS_ROUNDS);
	if (!host_terms) return out;
	const size_t n = out.size();
	out.resize(n + TERMS_SIZE);
	memcpy(out.data() + n, &TERMS_MAGIC, 4);
	out[n + 4] = 1;
	out[n + 5] = stage_select_on ? 1 : 0;
	out[n + 6] = dural ? 1 : 0;
	out[n + 7] = 0;
	return out;
}

namespace {

// A frame's MIDI bytes as sound commands (A0, request, value: the request and value), false if they're not all that
bool sound_commands(const std::vector<uint8_t> &b, std::vector<uint16_t> &out)
{
	out.clear();
	if (b.size() % 3) return false;
	for (size_t i = 0; i < b.size(); i += 3) {
		if (b[i] != 0xA0 || b[i + 1] >= 0x80 || b[i + 2] >= 0x80) return false;
		out.push_back(uint16_t(b[i + 1] << 8 | b[i + 2]));
	}
	return true;
}

bool is_effect(uint16_t c) { return (c >> 8) >= 0x11 && (c >> 8) <= 0x14; }

void put_command(std::vector<uint8_t> &out, uint16_t c)
{
	out.push_back(0xA0);
	out.push_back(uint8_t(c >> 8));
	out.push_back(uint8_t(c));
}

} // namespace

void Adapter::take_midi(std::vector<uint8_t> &out)
{
	midi_taken = true;
	out.clear();
	const uint32_t f = frame, k = known ? known() : UINT32_MAX;
	const bool first = !sound.count(f);
	SoundFrame &s = sound[f];
	s.bytes.assign(board.midi.begin(), board.midi.end());
	board.midi.clear();
	std::vector<uint16_t> &cmds = scratch_cmds;
	const bool parsed = sound_commands(s.bytes, cmds);
	s.held = !parsed || std::any_of(cmds.begin(), cmds.end(), [](uint16_t c) { return !is_effect(c); });
	if (first) s.guess = f >= k;
	// the frames run for good now, in order: what no guess sent (first: one this call makes final isn't behind this frame's
	// guess, and its late effects go before this frame's)
	for (const uint32_t upto = std::min(f + 1, k); sound_final < upto; sound_final++) settle_sound(sound_final, out);
	if (first && f >= k && !s.bytes.empty()) {   // (a guess, run the first time: its effects now, unless music waits)
		bool behind = false;
		for (auto it = sound.lower_bound(sound_final); it != sound.end() && it->first < f && !behind; ++it) behind = it->second.held;
		if (!s.held && !behind) {
			out.insert(out.end(), s.bytes.begin(), s.bytes.end());
			sound_commands(s.bytes, s.guessed);   // (its commands, all effects: settle_sound used the scratch meanwhile)
		} else if (s.held) {
			sound_stats.held++;
			sound_stats.held_most = std::max(sound_stats.held_most, f + 1 - std::max(k, sound_final));
		} else
			sound_stats.waited++;
	}
	while (!sound.empty() && sound.begin()->first + 2 * SOUND_NEAR < sound_final) sound.erase(sound.begin());
}

bool Adapter::take_guessed(uint32_t f, uint16_t c)
{
	for (uint32_t d = 0; d <= SOUND_NEAR; d++)   // (its own frame's first, then the nearest)
		for (const uint32_t g : { f - d, f + d }) {
			if ((d && g == f) || (d > f && g == f - d)) continue;
			const auto it = sound.find(g);
			if (it == sound.end()) continue;
			std::vector<uint16_t> &v = it->second.guessed;
			const auto at = std::find(v.begin(), v.end(), c);
			if (at == v.end()) continue;
			v.erase(at);
			return true;
		}
	return false;
}

void Adapter::settle_sound(uint32_t f, std::vector<uint8_t> &out)
{
	const auto it = sound.find(f);
	if (it == sound.end()) return;
	SoundFrame &s = it->second;
	std::vector<uint16_t> &cmds = scratch_cmds;
	if (!sound_commands(s.bytes, cmds)) {   // (not all commands: as they are, in order; a guess never sent them)
		out.insert(out.end(), s.bytes.begin(), s.bytes.end());
		return;
	}
	for (const uint16_t c : cmds) {
		if (is_effect(c)) {
			if (take_guessed(f, c)) continue;   // (a guess sent it, on this frame or one near it)
			if (s.guess) sound_stats.late++;   // (none went with its guess)
		}
		put_command(out, c);
	}
	// (SOUND_NEAR frames on, what a guess sent for this one and no frame made: a stray, heard)
	if (const auto old = sound.find(f - std::min(f, SOUND_NEAR)); old != sound.end() && f >= SOUND_NEAR) {
		sound_stats.stray += old->second.guessed.size();
		old->second.guessed.clear();
	}
}

namespace {
constexpr uint32_t LOOKS_MAGIC = 0x314B4C43;   // "CLK1"
}

std::vector<uint8_t> watch_blob_looks(const std::vector<uint8_t> &blob, const std::string &p1, const std::string &p2)
{
	std::vector<uint8_t> out = blob;
	const size_t n = out.size();
	out.resize(n + 4);
	memcpy(out.data() + n, &LOOKS_MAGIC, 4);
	for (const std::string *e : { &p1, &p2 }) {
		out.push_back(uint8_t(std::min<size_t>(e->size(), 255)));
		out.insert(out.end(), e->begin(), e->begin() + long(std::min<size_t>(e->size(), 255)));
	}
	return out;
}

bool Adapter::begin(const std::vector<uint8_t> &in)
{
	dural_refused = false;
	uint32_t magic = 0;
	const size_t base = 4 + board.backup.size() + sizeof board.eeprom.regs + 1;
	// (a looks match's watch blob: its looks section after the rest, both players' extras)
	std::vector<uint8_t> blob = in;
	if (watch_looks) {
		const size_t at = base + (host_terms ? TERMS_SIZE : 0);
		if (blob.size() < at + 6) return false;
		memcpy(&magic, blob.data() + at, 4);
		if (magic != LOOKS_MAGIC) return false;
		size_t k = at + 4;
		for (std::string &e : extras) {
			if (k >= blob.size() || k + 1 + blob[k] > blob.size()) return false;
			e.assign(reinterpret_cast<const char *>(blob.data() + k + 1), blob[k]);
			k += 1 + blob[k];
		}
		if (k != blob.size()) return false;
		blob.resize(at);
	} else {
		extras[hosting ? 0 : 1] = own_extra;
		extras[hosting ? 1 : 0] = their_extra;
	}
	if (blob.size() != base + (host_terms ? TERMS_SIZE : 0)) return false;
	memcpy(&magic, blob.data(), 4);
	if (magic != BLOB_MAGIC) return false;
	if (host_terms) {   // (the host's stage select and Dural, this side's own aside for the match)
		memcpy(&magic, blob.data() + base, 4);
		if (magic != TERMS_MAGIC || blob[base + 4] != 1 || blob[base + 5] > 1 || blob[base + 6] > 1) return false;
		stage_select_on = blob[base + 5] != 0;
		// (Dural: the terms' (use_terms, the lobby's, the same on both sides: every host since pools came writes exactly them);
		// a blob that says otherwise is no match to play: a modified host giving her in a room with Dural off)
		if ((blob[base + 6] != 0) != dural) { dural_refused = true; return false; }
		if (dural && !board.profile->dural) return false;
	}
	if (settle) settle();
	if (on_begin) on_begin();
	board.debug_mode = false;   // (Arcade settings > Debug mode: never online, the match's boot neither)
	memcpy(board.backup.data(), blob.data() + 4, board.backup.size());
	memcpy(board.eeprom.regs, blob.data() + 4 + board.backup.size(), sizeof board.eeprom.regs);
	// the PC way on both sides, whatever each plays offline: the FREE PLAY notices hidden in the CROM the boot
	// copies the program from, free play in the settings, the boot run unseen, the same clock
	// Customize's looks: both sides' extras a look's form (both games know them), each look on its side's fighter, from
	// the cold start; else a release's program on both sides
	int lf[2] = { -1, -1 };
	looks::Look ll[2];
	// (a looks match only when a look is worn on either side: else a release's match, its watchers' terms and blob a
	// release's too, so a release can watch two Customize games playing as made)
	looks_match = CUSTOMIZE_ON && looks::read_online_extra(extras[0], lf[0], ll[0]) && looks::read_online_extra(extras[1], lf[1], ll[1]) && (lf[0] >= 0 || lf[1] >= 0);
	board.set_customize(false);
	if (looks_match) {
		if (board.set_customize(true) == 0) return false;
		for (int sd = 0; sd < 2; sd++) {
			fighter_look::Look a[fighter_look::FIGHTERS];
			if (lf[sd] >= 0) a[lf[sd]] = ll[sd];
			m3::custom::write_looks(board, sd, a);
		}
	}
	if (!dural) board.set_dural(false);   // (Dural on the select: the match's, the same on both sides)
	else if (board.set_dural(true, false, dural_legacy) == 0) return false;   // (without the offline patches: the arcade's own boss stages; an older version's terms, its set)
	if (board.hide_free_play_text() != 2) return false;
	if (program_changed) program_changed();
	board.rtc_time = 0;
	board.power_on();
	for (int i = 0; i < 300 && board.coin_setting() < 0; i++) {
		board.run_frame();
		if (booting && i % 60 == 59) booting();
	}
	if (board.coin_setting() < 0 || (!board.set_coin_setting(m3::Model3::COIN_FREE_PLAY) && !board.free_play())) return false;
	// and its stage select off, as most arcades had it (no stage screen: the game's own next stage), or CHALLENGER
	// if both chose it (the stage screen for the challenger, the loser on a rematch), starting at the host's random
	// place in the stages' list, as an arcade on all day would be
	board.backup[stage_select(board)] = stage_select_on ? 0 : 1;
	board.power_on();
	for (int i = 0; i < board.profile->boot_frames; i++) {
		board.run_frame();
		if (booting && i % 60 == 59) booting();
	}
	set_versus_count(board, blob[base - 1] % 16);
	board.midi.clear();
	frame = 0;
	sound.clear();
	sound_final = 0;
	sound_stats = {};
	checkpoints.clear();
	// (the match's state at its start, as a watcher begins it from the same blob: what its snapshots are packed against)
	auto b = std::make_shared<std::vector<uint8_t>>();
	save(*b);
	snap_base = std::move(b);
	return true;
}

uint64_t Adapter::hash(const std::vector<uint8_t> &state)
{
	const size_t skip = std::min(state.size(), m3::Model3::STATE_HEADER);
	return vfnet::hash64(state.data() + skip, state.size() - skip);
}

namespace {
uint32_t format_of(const std::string &k)
{
	uint32_t h = 2166136261u;
	for (const char c : k) h = (h ^ uint8_t(c)) * 16777619u;
	return h ? h : 1;
}
} // namespace

uint32_t Adapter::snap_format_old() const
{
	// (v0.1.23-alpha's: the state as it is, deflated)
	return format_of(std::string("vf3|") + NET_VERSION + "|" + board.profile->set + "|" + std::to_string(m3::Model3::STATE_VERSION) + "|" +
	                 std::to_string(board.ram.size()) + "|" + std::to_string(board.backup.size()) + "|" + std::to_string(sizeof(void *)));
}

bool Adapter::packs() const { return snap_base && board.tex_ram.size() == 2048 * 2048; }

uint32_t Adapter::snap_format() const
{
	if (!packs()) return snap_format_old();   // (no state after begin to pack against: a plain one, as an older build's)
	// (packed: snap_pack's first way, the texture RAM's size and the state's layout in its key)
	return format_of(std::string("vf3|") + NET_VERSION + "|" + board.profile->set + "|" + std::to_string(m3::Model3::STATE_VERSION) + "|" +
	                 std::to_string(board.ram.size()) + "|" + std::to_string(board.backup.size()) + "|" + std::to_string(sizeof(void *)) +
	                 "|pack1|" + std::to_string(board.tex_ram.size()) + "|" + std::to_string(board.fixed_state_size()));
}

vfnet::Game::SnapPacker Adapter::snap_packer()
{
	if (!packs()) return nullptr;
	const size_t tex_at = board.fixed_state_size() - board.tex_ram.size() * 2;
	return [base = snap_base, tex_at](std::vector<uint8_t> &state, std::vector<uint8_t> &extra) {
		std::vector<uint8_t> kinds;
		snap_pack(*base, tex_at, state, kinds);
		extra = std::move(kinds);   // (VF3's snapshots have no extra of their own)
	};
}

bool Adapter::snap_unpack(std::vector<uint8_t> &state, std::vector<uint8_t> &extra)
{
	if (!packs()) return false;
	if (!vf3net::snap_unpack(*snap_base, board.fixed_state_size() - board.tex_ram.size() * 2, state, extra)) return false;
	extra.clear();
	return true;
}

// ---- a snapshot packed (snap_pack) ----

namespace {

constexpr size_t BLOCK = 64;   // (bytes: 32 texels of a texture RAM row)
enum : uint8_t { AS_BASE = 0, AS_NEW = 1, AS_MIP = 2 };   // (AS_MIP + k - 1: mipmap level k, 1 to 10)
constexpr int MIP_LEVELS = 10;
const int MIP_X[] = { 0, 1024, 1536, 1792, 1920, 1984, 2016, 2032, 2040, 2044, 2046, 2047 };   // (Model3::r3d_upload's)
const int MIP_Y[] = { 0, 512, 768, 896, 960, 992, 1008, 1016, 1020, 1022, 1023 };

// The block at `at` (from the state's start) in the texture RAM: its row's first texel's place in its sheet. False
// for none (another part of the state, or not a whole block)
bool tex_block(size_t at, size_t tex_at, size_t n, unsigned &sheet, unsigned &x, unsigned &y)
{
	if (at < tex_at || at + BLOCK > tex_at + 2048 * 2048 * 2 || at + BLOCK > n || (at - tex_at) % BLOCK) return false;
	const size_t t = (at - tex_at) / 2;
	x = unsigned(t % 2048);
	y = unsigned(t / 2048) % 1024;
	sheet = unsigned(t / 2048 / 1024);
	return true;
}

// Mipmap level k's 32 texels at (x, y) of a sheet as the level above makes them: false if not in level k's place, or
// its texels there not all in rows before this one
bool mip_guess(const uint8_t *tex, unsigned sheet, unsigned x, unsigned y, int k, uint8_t out[BLOCK])
{
	if (k < 1 || k > MIP_LEVELS || int(x) < MIP_X[k] || int(y) < MIP_Y[k]) return false;
	const unsigned sx = unsigned(MIP_X[k - 1] + 2 * (int(x) - MIP_X[k])), sy = unsigned(MIP_Y[k - 1] + 2 * (int(y) - MIP_Y[k]));
	if (sy + 1 >= y || sx + 2 * (BLOCK / 2) > 2048) return false;   // (its 2 rows before this one, its 64 texels in the sheet)
	const uint8_t *r0 = tex + (size_t(sheet) * 1024 + sy) * 4096 + sx * 2, *r1 = r0 + 4096;
	for (unsigned i = 0; i < BLOCK / 2; i++) {
		uint16_t a, b, c, d;
		memcpy(&a, r0 + 4 * i, 2);
		memcpy(&b, r0 + 4 * i + 2, 2);
		memcpy(&c, r1 + 4 * i, 2);
		memcpy(&d, r1 + 4 * i + 2, 2);
		auto avg = [&](int shift, unsigned mask) { return ((((a >> shift) & mask) + ((b >> shift) & mask) + ((c >> shift) & mask) + ((d >> shift) & mask)) / 4) << shift; };
		const uint16_t v = uint16_t(avg(15, 1) | avg(10, 31) | avg(5, 31) | avg(0, 31));
		memcpy(out + 2 * i, &v, 2);
	}
	return true;
}

// The guess of a kind for the block at `at` (len bytes): false if it can't be made there
bool guess(const std::vector<uint8_t> &base, size_t tex_at, const uint8_t *st, size_t n, size_t at, size_t len, uint8_t kind, uint8_t out[BLOCK])
{
	if (kind == AS_NEW) { memset(out, 0, len); return true; }
	if (kind == AS_BASE) {
		const size_t have = at < base.size() ? std::min(len, base.size() - at) : 0;
		if (have) memcpy(out, base.data() + at, have);
		memset(out + have, 0, len - have);
		return true;
	}
	unsigned sheet, x, y;
	if (kind > AS_MIP + MIP_LEVELS - 1 || len != BLOCK || !tex_block(at, tex_at, n, sheet, x, y)) return false;
	return mip_guess(st + tex_at, sheet, x, y, kind - AS_MIP + 1, out);
}

// The texture RAM's bytes (the differences) in 64 x 64 texel squares, one after another, each's rows in order, not the
// sheets' rows (deflate finds more alike within a texture than along a row of many: 2.4 MB to 2.1 a snapshot), or back
void tex_squares(uint8_t *tex, bool to_squares)
{
	constexpr size_t SQ = 64, ROW = SQ * 2;   // (a square's texels a side; a row of it, bytes)
	std::vector<uint8_t> was(tex, tex + 2048 * 2048 * 2);
	size_t k = 0;
	for (size_t ty = 0; ty < 2048 / SQ; ty++)
		for (size_t tx = 0; tx < 2048 / SQ; tx++)
			for (size_t yy = 0; yy < SQ; yy++, k++) {
				const size_t sheet_at = ((ty * SQ + yy) * 2048 + tx * SQ) * 2, square_at = k * ROW;
				if (to_squares) memcpy(tex + square_at, was.data() + sheet_at, ROW);
				else memcpy(tex + sheet_at, was.data() + square_at, ROW);
			}
}

size_t differ(const uint8_t *a, const uint8_t *b, size_t n)
{
	size_t d = 0;
	for (size_t i = 0; i < n; i++) d += a[i] != b[i];
	return d;
}

} // namespace

void snap_pack(const std::vector<uint8_t> &base, size_t tex_at, std::vector<uint8_t> &state, std::vector<uint8_t> &kinds)
{
	const size_t head = m3::Model3::STATE_HEADER, n = state.size();
	kinds.assign(n > head ? (n - head + BLOCK - 1) / BLOCK : 0, AS_BASE);
	uint8_t *st = state.data();
	// (from the last block to the first: a mipmap's guess reads rows before its own, still the state's own bytes)
	for (size_t i = kinds.size(); i-- > 0;) {
		const size_t at = head + i * BLOCK, len = std::min(BLOCK, n - at);
		uint8_t best[BLOCK], g[BLOCK];
		guess(base, tex_at, st, n, at, len, AS_BASE, best);
		size_t least = differ(st + at, best, len);
		uint8_t kind = AS_BASE;
		if (least) {   // (another's bytes than base's: as new unless base's are much nearer, else an unrelated block's bytes (exclusive or) cost more than its own)
			uint8_t z[BLOCK];
			guess(base, tex_at, st, n, at, len, AS_NEW, z);
			const size_t d = differ(st + at, z, len);
			if (d <= 2 * least) { least = d; kind = AS_NEW; memcpy(best, z, len); }
			else least = 0;   // (base's)
		}
		if (least) {
			unsigned sheet, x, y;
			const bool tex = tex_block(at, tex_at, n, sheet, x, y);
			for (uint8_t k = AS_MIP; tex && k < AS_MIP + MIP_LEVELS && least; k++) {
				if (!guess(base, tex_at, st, n, at, len, k, g)) continue;
				const size_t d = differ(st + at, g, len);
				if (d < least) { least = d; kind = k; memcpy(best, g, len); }
			}
		}
		kinds[i] = kind;
		for (size_t j = 0; j < len; j++) st[at + j] ^= best[j];
	}
	if (tex_at + 2048 * 2048 * 2 <= n) tex_squares(st + tex_at, true);
}

bool snap_unpack(const std::vector<uint8_t> &base, size_t tex_at, std::vector<uint8_t> &state, const std::vector<uint8_t> &kinds)
{
	const size_t head = m3::Model3::STATE_HEADER, n = state.size();
	if (n <= head || kinds.size() != (n - head + BLOCK - 1) / BLOCK || tex_at + 2048 * 2048 * 2 > n) return false;
	uint8_t *st = state.data();
	tex_squares(st + tex_at, false);
	for (size_t i = 0; i < kinds.size(); i++) {   // (in order: a mipmap's guess reads the rows before it, put back already)
		const size_t at = head + i * BLOCK, len = std::min(BLOCK, n - at);
		uint8_t g[BLOCK];
		if (!guess(base, tex_at, st, n, at, len, kinds[i], g)) return false;
		for (size_t j = 0; j < len; j++) st[at + j] ^= g[j];
	}
	return true;
}

std::pair<size_t, size_t> Adapter::snap_state_bytes() const
{
	// (the memories, then the small parts (the CPU, the board's registers, the writes and texture words waiting: tens of MB
	// at most), then the frame)
	const size_t fixed = board.fixed_state_size();
	return { fixed + 4, fixed + (32u << 20) };
}

bool Adapter::load_snap(const std::vector<uint8_t> &state, const std::vector<uint8_t> &, uint32_t snap_frame)
{
	const auto [least, most] = snap_state_bytes();
	if (state.size() < least || state.size() > most) return false;
	std::vector<uint8_t> was;   // (refused, the game as it was: its own state back, every part of it, not half another's)
	save(was);
	if (load(state) && frame == snap_frame) {
		sound.clear();   // (a watcher's: its sound from here)
		sound_final = frame;
		return true;
	}
	load(was);
	return false;
}

void Adapter::save(std::vector<uint8_t> &state)
{
	if (settle) settle();
	board.save_state(state);
	// (the frame number with it: a load puts the adapter back at that frame)
	const size_t n = state.size();
	state.resize(n + 4);
	memcpy(state.data() + n, &frame, 4);
}

bool Adapter::load(const std::vector<uint8_t> &state)
{
	if (state.size() < 4) return false;
	if (settle) settle();
	memcpy(&frame, state.data() + state.size() - 4, 4);
	return board.load_state(state.data(), state.size() - 4);
}

void Adapter::advance(const uint16_t input[2], bool resim)
{
	unpack(input[0], 0, board.controls);
	unpack(input[1], 1, board.controls);
	board.debug_mode = false;   // (Arcade settings > Debug mode: never online)
	midi_taken = false;
	if (run) run(resim);
	else board.run_frame();
	if (!midi_taken) {
		std::vector<uint8_t> out;
		take_midi(out);
		if (mute) {   // (a watcher catching up: unheard, in time)
			if (midi_unheard) midi_unheard(out);
		} else if (!out.empty() && midi_out)
			midi_out(out);
	}
	if (after_frame) after_frame(frame);
	frame++;
	if (checkpoint_every && frame % checkpoint_every == 0) {
		board.save_state(check_buf);
		checkpoints[frame] = hash(check_buf);
	}
}

bool Score::bytes(const m3::Model3 &board, uint8_t r_out[3])
{
	auto byte = [&](uint32_t a) { return board.ram[a ^ 3]; };   // (the RAM's host-order words: the game's byte)
	const m3::Profile &p = *board.profile;
	if (!p.rounds_p1) return false;   // (not known for this program)
	const uint8_t r[3] = { byte(p.rounds_p1), byte(p.rounds_p2), uint8_t(byte(p.playing) & 3) };
	memcpy(r_out, r, 3);
	return true;
}

void Score::frame(const m3::Model3 &board)
{
	uint8_t r[3];
	if (bytes(board, r)) feed(r);
}

void Score::feed(const uint8_t r[3])
{
	if (memcmp(r, now, 3) != 0) { memcpy(now, r, 3); held = 0; return; }
	if (++held != 30) return;   // (once, when it's held long enough)
	playing = r[2];
	for (int p = 0; p < 2; p++)
		if (r[p] == seen[p] + 1) {
			round_ends++;
			if (seen[0] + seen[1] == 0) versus = playing == 3;   // (the match's first round)
			if (playing != 3) versus = false;
			if (versus) rounds[p]++;
		}
	if (r[0] == 0 && r[1] == 0 && seen[0] + seen[1] > 0) {   // (the match over: whoever had more won it)
		if (versus && seen[0] != seen[1]) matches[seen[0] > seen[1] ? 0 : 1]++;
		versus = false;
	}
	seen[0] = r[0];
	seen[1] = r[1];
}

} // namespace vf3net
