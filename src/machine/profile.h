// What's particular to one Virtua Fighter 3 program, in one place: its ROMs, where the boot copies the program
// from, the FREE PLAY notices the PC way hides, where the game keeps its settings and the state the host reads (the
// select, the score, the test menu, the stages' list), the stages' backdrops, the recompiler's map, the data folder
// and the online game. Everything else (the board, the recompiler, the renderers, netplay) is the same for every
// program; it reads these from the board's profile. Revision D (MAME's and Supermodel's "vf3") is the only one so far.
#pragma once
#include <cstddef>
#include <cstdint>

namespace m3 {

// Where a ROM's bytes go, as the Model 3 sees them (romset.cpp lays them out)
enum RomRegion { ROM_CROM, ROM_BANKED, ROM_VROM, ROM_SOUND, ROM_SAMPLES, ROM_REGIONS };

struct RomFile
{
	const char *name;
	uint32_t crc;
	RomRegion region;
	uint32_t offset, stride, chunk;
	bool swap;
};

// Play as Dural (Model3::set_dural, src/machine/dural.cpp): the program's words its patches check and change, and what
// the host needs to draw her spot on the select (src/video/dural_cell.cpp)
struct DuralPatch
{
	const uint32_t (*known)[2];   // program words that must be as listed (the program image's addresses)
	size_t known_count;
	const uint32_t (*patch)[3];   // the patches: address, the word known there, the new word
	size_t patch_count;
	// offline only (set_dural's `offline`): the arcade's Dural boss stages for a player who is Dural (ids 9, 22), as
	// the program's own list for most fighters (Revision D's is always Taka-Arashi's Dural version for her: issue #30)
	const uint32_t (*offline)[3];
	size_t offline_count;
	uint32_t ram_from, ram_to;    // RAM the patched code keeps its copies in (cleared when the patches go)
	// her picture, the FINAL MATCH screen's (the tile generator's pictures: a descriptor (in the fixed CROM) of chunk
	// count, width and height in tiles and the map, then chunks of palette and patterns in the banked CROM)
	uint32_t picture, descriptors, data, data_bank;
	// the patches v0.1.16-alpha applied: the first legacy_count of patch (set_dural's `legacy`: an older version's
	// online match, "+dural2" / Team Battle's "+dural", plays her as it did, the same words on both sides)
	size_t legacy_count;
};

// Practice (src/host/practice.h): where the program keeps what Practice reads and writes, its work RAM and a
// fighter's record (offsets into it); practice.h's Ram says what each is
struct PracticeRam
{
	uint32_t screen;       // a byte: the screen within the mode (18 the select, 105 then 106 fighting, 29-34 a round over)
	uint32_t records;      // two words: each fighter's record
	uint32_t clock;        // a word: the round's clock in frames
	uint32_t stage;        // a byte: the stage's number
	uint32_t select_row;   // a byte: player 1's row at the select (the column the byte after; player 2's 0x80 on)
	uint32_t joined;       // a byte: 0x10 player 1 in, 0x20 player 2
	// a fighter's record: its facing word (0x40 in its first byte: facing left), the impact byte, the energy
	// (halfword), the state word, the phase byte, the move's flags (a word), the move's damage (a byte), the energy
	// bar's (a halfword: the HUD's, eased toward the energy)
	uint32_t facing, impact, energy, state, phase, move_flags, move_damage, bar;
	// the hit's damage routine's (practice.h's Rule): the struck fighter's count of the combo's hits (a byte) and the
	// damage it stored (a halfword); the striker's result flags (a word), its move (a halfword), the move of its last
	// hit (a halfword) and the timer that halves a combo's later hits (a halfword)
	uint32_t hit_count, hit_damage, hit_flags, move, last_move, half_timer;
	uint8_t stage_id[13];  // the stage screen's 13 stages in its order, as the stage's numbers
};

struct Profile
{
	const char *set;     // MAME's set: the zip's name ("vf3" for vf3.zip) and the online game
	const char *title;   // for the player ("Virtua Fighter 3 (Revision D)")
	const char *name;    // the window's and the menu's ("Virtua Fighter 3")
	const char *parent;  // a clone's: the set its other ROMs are in (a split zip takes them from that zip beside it)
	bool online;         // online play (needs the FREE PLAY patch, the select and the score: all known)
	const RomFile *roms;
	size_t rom_count;

	// The boot copies this much of the fixed CROM to RAM 0: the program
	uint32_t program_at, program_size;

	// The FREE PLAY notices (Model3::hide_free_play_text), as the program image's addresses: the fight's top line
	// ("     FREE PLAY       ", 21 characters, between "PRESS START BUTTON   " and "CREDIT"), and the attract's
	// picture (its number in a table) and the call that draws it (a no-op instead); and the game's own 3D the attract's
	// notice covers (issue #19: a red triangle bottom left with the notice hidden), two one-triangle models in the
	// video ROM, left out of the picture while the running program's draw call is the no-op (video::SceneBuilder)
	struct FreePlayText
	{
		uint32_t press_start, free_play, credit;
		uint32_t picture_table, picture;
		uint32_t draw_call, draw_word;
		uint32_t marker[2];
	} free_play_text;

	// Backup RAM (offsets into Model3::backup, as the code has always used them)
	struct Coin { uint32_t setting, credits, free_play; } coin;   // (Model3::coin_setting)
	// The test menu's GAME ASSIGNMENTS (main.cpp's Arcade settings), a byte each from `at` on, the energies 32-bit
	struct Settings
	{
		uint32_t at;
		int rounds_cpu, rounds_vs, difficulty, demo_sound, energy_cpu, energy_vs, stage_select, country;
		int team_mode;   // Team Battle's default mode, 1 the 1 vs 1 (Up + Start the other), 0 3 vs 3 (Down + Start the other); 0: none here
	} settings;

	// RAM (offsets into Model3::ram, the game's own addresses)
	int boot_frames;          // the boot, up to the SEGA logo
	uint32_t test_menu;       // a byte: 4 while the arcade's test menu is up
	uint32_t versus_count;    // a word: the matches between two players since power-on (vf3_netplay.h)
	uint32_t scene;           // a byte: 5 on the character select (vf3_netplay.h)
	uint32_t rounds_p1, rounds_p2, playing;   // the score's bytes (vf3_netplay.h's Score)
	uint32_t select_cursor;   // a byte: player 1's column on the character select (player 2's 0x80 on; the row the byte before)
	uint32_t mode;            // a byte: the game's mode, 5 from Start through the select (the stage select too)
	// (within mode 5 the byte at mode + 8, 0x102010 in both programs, tells them apart: 18 the character select, 19
	// then 20 the stage screen, 22 the VS screen; logged through a challenge and its rematch with the stage select on.
	// The stage then is the byte at 0x10607C: the dojo 14, its Dural version 30, the picker's Start held till the
	// screen's timer ran out (only the picker's counts); 46 with Start held and the stage chosen by a button)

	// The stages' backdrops (tilegen.cpp): the stage's number at r13 minus this, the backdrops' descriptors (a word
	// per stage), the bank table (128 halfwords) and the backdrop's place (+4, +8)
	struct Backdrops { uint32_t stage_below_r13, descriptors, banks, place; } backdrops;

	// The recompiler's address map (src/rec: entry points from the coverage runs)
	const uint32_t *map;
	size_t map_count;

	// The player's data (backup, eeprom) in this folder under the data folder ("": the data folder itself)
	const char *data_folder;

	const DuralPatch *dural;   // Play as Dural's (none: not known for this program)

	// RAM: the seed of the random numbers the game draws from (a word; 0: not known): Team Battle's CPU teams and
	// their stages, the attract's fights (Revision D's 1P order is its own, the same whatever the seed: checked). The
	// boot leaves it the same every time (Revision D 0, Team Battle a constant at frame 789), so offline, the PC way
	// skipping the boot, the same teams came but for when Start was pressed: the host sets it at random after the
	// boot (an arcade on all day had it anywhere)
	uint32_t random_seed;

	// RAM: a byte 0 through the boot and the region's notices, 16 from the SEGA logo's first frame on (0: not known).
	// The notices before the logo are the Country setting's (Japan's warning, the US's FBI screen, Team Battle's
	// parental advisory, none for Export and Asia), so the logo comes from frame 300 to 948: the PC way's unseen boot
	// stops at it (issue #7), not at boot_frames (Revision D's Japan's: its logo + 12), which online's boot keeps
	uint32_t sega_logo;

	// RAM: the debug mode's word (0: not known). The arcade's secret code (Service held, then player 1's Left, P, G,
	// Right, Right, Left, K, Right, P, K, Right, Right, K: Revision D's table at 0x76D74, checked at 0x28580) sets its
	// 0x200000; with it, the DIP switches 7 and 8 on (0x4280) let the game read all eight, which turn on its displays
	// (Model3::debug_mode)
	uint32_t debug_flags;

	const PracticeRam *practice;   // Practice's addresses (none: not known for this program, no Practice)
};

extern const Profile VF3_REV_D, VF3_TB;
extern const DuralPatch REV_D_DURAL, TB_DURAL;
extern const PracticeRam REV_D_PRACTICE, TB_PRACTICE;
extern const Profile *const PROFILES[];   // every program known, Revision D first; nullptr after the last
const Profile *find_profile(const char *set);   // by MAME's set name ("vf3", "vf3tb"); nullptr if none

} // namespace m3
