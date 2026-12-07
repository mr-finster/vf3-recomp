// The players' names under the energy bars, in a netplay match: each player's own name (up to 10 letters) where the
// fight's HUD has its fighter's. Drawn into the tile layers' picture as it's made, never into the board: the game's
// state is the same whatever the names, so they can't cause a desync, and a rollback can't leave one half drawn.
//
// The HUD (tile layer A, rows 6 and 7 of its map) has each fighter's name as a picture, 6 tiles by 2: player 1's
// from column 2, player 2's to column 59. Where both are there, unscrolled, each picture is cleared and the name
// drawn in its place, in a font of this project's own in the HUD's style (7 x 10, strokes of 3 with a black
// outline, white to blue): player 1's from the left of its picture, player 2's to the right of its.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace m3 { class Model3; }

namespace video {

// A country's flag beside a name, out from the middle (player 1's to the left of the name, player 2's to the right),
// where it fits short of the round markers: its size in the HUD's pixels, and those pixels (0xAABBGGRR), or none: its
// place left for the host to draw it there, sharper, in its black edge (flag_at)
struct HudFlag { int w = 0, h = 0; std::vector<uint32_t> px; };

// above: the layers above the 3D as TileGen::aligned gives them (W x H). False if the HUD wasn't there. flag_at: each
// player's flag's place, its left and the letters' top (the flag in the middle of their rows), in above's pixels; -1
// for none drawn
bool hud_names(const m3::Model3 &board, std::vector<uint32_t> &above, const std::string names[2], const HudFlag *flags[2] = nullptr,
               int flag_at[2][2] = nullptr);

// A Rooms 2 room's match (played or watched): the room's run of wins ("3 WINS", "1 WIN"; "" none) over its holder's
// energy bar, where the game writes its own CHAMPION n WIN(S), in the game's own letters (its font in the tile
// patterns, two tiles tall: map rows 1 and 2), hard to the bar's outer end: player 1's from column 2, player 2's to
// column 59. The game's own CHAMPION n WIN(S) (its count only of this session's matches) and the CHALLENGER over the
// other bar aren't shown, nor what the game has in the streak's own place; the rest of the line (PRESS START BUTTON)
// is: only those letters' pixels taken out of above.
// The picture only, as hud_names: nothing written to the board. False if the HUD wasn't there
bool hud_streak(const m3::Model3 &board, std::vector<uint32_t> &above, const std::string tags[2]);

// Practice (main.cpp): the round's clock (its box over the middle) and both rows of round markers taken out of the
// picture (their tiles' pixels, the 3D under them shows), the energy bars and names left. False if the HUD wasn't there
bool hud_practice(const m3::Model3 &board, std::vector<uint32_t> &above);

// A line of the game's letters over a bar (' ' where none): the places of its CHAMPION n WIN(S) and CHALLENGER (hud_streak's)
std::vector<bool> hud_words(const std::string &line);

} // namespace video
