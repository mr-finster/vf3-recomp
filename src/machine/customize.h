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
#include <string>
#include <vector>

namespace m3 {

class Model3;

namespace custom {

constexpr uint32_t RAM_AT = 0x7F0000;        // the table's RAM (Play as Dural's is 0x7E0000-0x7E8000)
constexpr uint32_t BODY = RAM_AT + 0x10;     // [costume 26] the body's fighter (what the draw, the loads and the HUD read)
constexpr uint32_t VOICE = RAM_AT + 0x30;    // [costume 26] the voice's fighter
constexpr uint32_t ENTRIES = RAM_AT + 0x100; // [side 2][fighter 16] x 16 bytes
constexpr uint32_t ENTRY = 16;
constexpr uint32_t SPHERES = RAM_AT + 0x400; // [costume 26] the hit spheres' block for each costume (a pointer)
// Heads (another costume's head on a body: its mesh, eyes, face and assembly loaded with the body's, their textures in
// the side's free tiles): the head's costume by costume (the eyes' reads: the record stub's), the ROM's load lists by
// costume (the loader's when no head look), each side's head blocks by costume (a pointer: the look's donor, record,
// lists and models; written by write_looks; the loader and the record stub each choose by them alike), and what the
// record stub decided for the side's textures
constexpr uint32_t HEADC = RAM_AT + 0x50;    // [costume 26] the costume whose head is drawn (the eyes')
constexpr uint32_t DEF_A = RAM_AT + 0x600;   // [costume 27] list A's pointer, the ROM's
constexpr uint32_t DEF_B = RAM_AT + 0x680;   // [costume 27] list B's
constexpr uint32_t HB = RAM_AT + 0x700;      // [side 2][costume 32] a block's pointer (0 none): the head's costume, the
                                             // record, lists A and B, the models, the donors' mask, the upper body's and
                                             // the lower body's costumes
constexpr uint32_t HEADST = RAM_AT + 0x808;  // [side 2] the donor's costume + 1 this round (0 none), then [side 2] its tiles in
// (each side's looks as staged by write_looks, taken at its pick by the pick stub: a fighter keeps the look it was
// picked with till its next pick, however the looks change meanwhile. Its blocks are built for the fighter picked
// alone, at the next frame's start (build_picks): a block for every fighter's looks filled a side's buffer at about
// twelve costumes, and the rest went without. The heap and models two buffers a side, the one written the one not taken)
constexpr uint32_t ENTRIES_STAGE = RAM_AT + 0xA00;   // [side 2][fighter 16] x 16, as ENTRIES
constexpr uint32_t HB_STAGE = RAM_AT + 0xC00;        // [side 2][costume 32], as HB (no longer written: an older state's)
constexpr uint32_t STAGE_BUF = RAM_AT + 0xD00;       // [side 2] (no longer written), then [side 2] the buffer taken
constexpr uint32_t PICKED = RAM_AT + 0xE00;          // [side 2] the fighter the side's pick took + 1, its blocks to build (0 none)
constexpr uint32_t RAM_END = RAM_AT + 0x8000;
// a side's buffer (two a side): its blocks, lists and records (the first 0x20000), then the donors' models with their
// texture places moved; RAM the game never touches (above 2 MB)
constexpr uint32_t HEAP = 0x200000;
constexpr uint32_t HEAP_END = 0x7C0000;
constexpr uint32_t MODELS = HEAP, MODELS_END = HEAP_END;
constexpr uint32_t BUF_SIZE = 0x170000, BUF_HEAP = 0x20000;
constexpr uint32_t DURAL_LO = 0x7E0000, DURAL_HI = 0x7E8000;   // (Play as Dural's: never Customize's)
constexpr uint32_t CUSTOM_LO = MODELS;       // (all of it game state: a reset puts it back from the board's copy)
constexpr uint32_t STUBS = 0x9E000;          // program words for the stubs (erased in both programs: FFFFFFFF)

// An entry's bytes (offsets): flags (1 on, 2 colours), the moves' fighter (0xFF own), the outfit (0xFF own), the
// voice's fighter (0xFF own), then the colours as 15-bit words (bit 15 set: given)
enum : uint32_t { E_FLAGS = 0, E_MOVES = 1, E_OUTFIT = 2, E_VOICE = 3, E_HEAD = 4, E_UPPER = 5, E_LOWER = 6, E_CLOTHES = 8, E_SKIN = 10, E_HAIR = 12 };

constexpr uint32_t REFS = RAM_AT + 0x80;     // [side 2] x 16: the colours' reference shades (below)

// The colours: a fighter's texture tiles recoloured as the game uploads them (Model3::r3d_upload, every level), for a
// side a player plays whose look has colours. The costume's parts' texture places are read from its models in the ROM
// (the head's: its mesh, face and eyes; the hair's: the head's other pieces; the body's: the 17 parts, joints and
// hands): in the body's, the skin's texels (by their colour) and the clothes' (the rest); in the head's, the skin's; in
// the hair's, all. Each class turned to its colour at its own shading (a texel's brightness against the class's
// reference: the first tile of the costume with enough of it, kept in RAM so a rollback and both sides agree)
struct TexLevel { unsigned x, y, w, h; int shift; };   // a level stored: its place (the sheet's rows) and its scale
void recolour_upload(Model3 &board, unsigned page, unsigned x, unsigned y, const TexLevel *levels, int n);
// A head look's textures: the donor's head tiles (from the ROM, as the game's loader unpacks them) into the side's free
// tiles (row 2 or 3, tiles 4-7), once the side's own start coming in this round (Model3::r3d_upload)
void head_upload(Model3 &board, unsigned page, unsigned x, unsigned y);
// (the preview's: a fighter's tile as the game uploads it, kept by costume and header for recolour_side)
void keep_upload(Model3 &board, uint32_t header, const uint16_t *data, size_t avail);
// Whether a costume's head can go on another's body, and why not ("" fits)
std::string head_refusal(const Model3 &board, int body_costume, int head_costume);
std::vector<std::string> head_pieces_list(const Model3 &board, int costume, const std::vector<uint16_t> *ids = nullptr);   // (tests)
std::vector<uint16_t> load_lists(const Model3 &board, int costume);
// (the picture's builder: a model drawn straight from the ROM whose flat colours are a look's hair: a key, 0 none, and
// a colour of it turned)
uint32_t rom_model_tint(const Model3 &board, uint32_t addr);
void rom_tint_colour(const Model3 &board, uint32_t key, uint8_t colour[3]);
bool head_classes_dump(const Model3 &board, int costume, const char *path);   // (tests: a costume's head's hair/skin classes, first band: 2048 x 256 bytes, then its texels)
std::vector<std::string> rect_groups(const Model3 &board, int costume);   // (tests: the colours' texture places by group, logical: x y w h group)   // (tests: the costume's lists A and B, as the ROM has them)
// The same for a whole look's parts from other costumes (-1 the body's own): its head, upper body and lower body
std::string parts_refusal(const Model3 &board, int body_costume, int head, int upper, int lower);
// ... and the reason as a code, with the fighter it names (a costume, 0-25: 13 on the second outfit; -1 none), for the
// menus' own words (customise.cpp's refusal_text); why: the English, for the log and the tests
enum Why { WHY_NONE, WHY_OTHER, WHY_PROGRAM, WHY_COSTUME, WHY_NO_OWN_HEAD, WHY_HEAD_ONE, WHY_CHROME, WHY_NO_ROOM, WHY_TOO_BIG,
           WHY_KNEE_GAP, WHY_FRAME_BIG, WHY_FRAME_SMALL, WHY_OWN_CODE_UPPER, WHY_OWN_CODE_LEGS, WHY_JOINTS_ARMS, WHY_JOINTS_LEGS,
           WHY_HAIR_ROM, WHY_BELT_APRON, WHY_HIPS_PIECE, WHY_LEG_JOINTS, WHY_SHINE };
struct Refusal { std::string why; Why code = WHY_NONE; int fighter = -1; bool empty() const { return why.empty(); } };
Refusal parts_refusal_of(const Model3 &board, int body_costume, int head, int upper, int lower);
// A side's tiles recoloured as they are now (they must be as uploaded: the preview's, on a state saved with no
// colours), its look's colours as the table has them
void recolour_side(Model3 &board, int side);
// (the preview's: the side's block's model copies put where its loads put them: a look's skin and hair on its polygons)
void place_block_models(Model3 &board, int side);

// The looks a player's side wears, by fighter number (0-12); a look as made is no entry. Written into the board's RAM
// (game state); sides 0 and 1 (player 1's and player 2's)
// Staged: taken by the side's next pick (a fighter held keeps the look it was picked with); now: worn at once too (a state
// loaded at a round's start, the preview's; nothing held there)
void write_looks(Model3 &board, int side, const fighter_look::Look (&looks)[fighter_look::FIGHTERS], bool now = false);
void clear_looks(Model3 &board);
// A side's pick's blocks (the fighter's two outfits' looks as taken), built at the start of the frame after it (Model3:
// from RAM alone, so a rollback and both sides of a match build the same)
void build_picks(Model3 &board);
// The hit spheres' table as the program has it (each costume its own fighter's): the patched read's before any round
void reset_spheres(Model3 &board);
// Customize's RAM (all but Play as Dural's, inside it): its two pieces, from the board's copy (a reset) or cleared
void restore_ram(Model3 &board);
void clear_ram(Model3 &board);
// A loaded state's looks tables within what write_looks and the stubs make (a crafted one refused: Model3::state_sane)
bool state_sane(const Model3 &board);

} // namespace custom
} // namespace m3
