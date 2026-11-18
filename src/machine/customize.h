// Game > Customize in the game (VF3): a player's looks (fighter_look.h) put on their fighters by the game's own code,
// patched as Play as Dural's are (Model3::set_customize: program words checked, then changed; stubs in the erased
// words after the program's data), reading a table of looks in RAM above the 2 MB the game uses. Both are game state:
// the program runs from RAM and the table is RAM, so a save state, a rollback and both sides of an online match have
// them. With no look worn the patches are off and the program is the release's, byte for byte.
//
// What the patches do (Revision D's addresses; Team Battle's the same code moved, customize.cpp):
// - the record fill (0x9CF8, every round's start, each fighter): after the costume's record is taken, a stub looks up
//   the side's look for the fighter (the costume's number less the outfit) when that side is a player's (0x106029's
//   bit: the CPU is always as made), and writes the moves' fighter to +0x71 (the moves, commands, damage, throws: all
//   follow it, docs/VF3-CUSTOMIZE-STUDY.md); and the hit spheres' table by costume (below);
// - the hit spheres (0x126BC: the 28 radii per bone at 0xFFFDC268[+0x71]) read by costume from a table the stub fills
//   with the body's own, so another's moves hit and are hit where the body is drawn.
#pragma once
#include "fighter_look.h"

#include <cstdint>

namespace m3 {

class Model3;

namespace custom {

constexpr uint32_t RAM_AT = 0x7F0000;        // the table's RAM (Play as Dural's is 0x7E0000-0x7E8000)
constexpr uint32_t BODY = RAM_AT + 0x10;     // [costume 26] the body's fighter (what the draw, the loads and the HUD read)
constexpr uint32_t VOICE = RAM_AT + 0x30;    // [costume 26] the voice's fighter
constexpr uint32_t ENTRIES = RAM_AT + 0x100; // [side 2][fighter 16] x 16 bytes
constexpr uint32_t ENTRY = 16;
constexpr uint32_t SPHERES = RAM_AT + 0x400; // [costume 26] the hit spheres' block for each costume (a pointer)
constexpr uint32_t RAM_END = RAM_AT + 0x1000;
constexpr uint32_t STUBS = 0x9E000;          // program words for the stubs (erased in both programs: FFFFFFFF)

// An entry's bytes (offsets): flags (1 on, 2 colours), the moves' fighter (0xFF own), the outfit (0xFF own), the
// voice's fighter (0xFF own), then the colours as 15-bit words (bit 15 set: given)
enum : uint32_t { E_FLAGS = 0, E_MOVES = 1, E_OUTFIT = 2, E_VOICE = 3, E_CLOTHES = 8, E_SKIN = 10, E_HAIR = 12 };

constexpr uint32_t REFS = RAM_AT + 0x80;     // [side 2] x 16: the colours' reference shades (below)

// The colours: a fighter's texture tiles recoloured as the game uploads them (Model3::r3d_upload, every level), for a
// side a player plays whose look has colours. The costume's parts' texture places are read from its models in the ROM
// (the head's: its mesh, face and eyes; the hair's: the head's other pieces; the body's: the 17 parts, joints and
// hands): in the body's, the skin's texels (by their colour) and the clothes' (the rest); in the head's, the skin's; in
// the hair's, all. Each class turned to its colour at its own shading (a texel's brightness against the class's
// reference: the first tile of the costume with enough of it, kept in RAM so a rollback and both sides agree)
struct TexLevel { unsigned x, y, w, h; int shift; };   // a level stored: its place (the sheet's rows) and its scale
void recolour_upload(Model3 &board, unsigned page, unsigned x, unsigned y, const TexLevel *levels, int n);
// A side's tiles recoloured as they are now (they must be as uploaded: the preview's, on a state saved with no
// colours), its look's colours as the table has them
void recolour_side(Model3 &board, int side);

// The looks a player's side wears, by fighter number (0-12); a look as made is no entry. Written into the board's RAM
// (game state); sides 0 and 1 (player 1's and player 2's)
void write_looks(Model3 &board, int side, const fighter_look::Look (&looks)[fighter_look::FIGHTERS]);
void clear_looks(Model3 &board);
// The hit spheres' table as the program has it (each costume its own fighter's): the patched read's before any round
void reset_spheres(Model3 &board);

} // namespace custom
} // namespace m3
