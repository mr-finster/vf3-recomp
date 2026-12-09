// Game > Customize: a screen of its own (VF4 Recomp's customise.h, ported through VF1 Recomp's: one family,
// docs/CUSTOMIZE-FAMILY.md in the private repo), the fighter's look on the left (the fighter, the profile and its looks,
// a category, its list or colour chips) and the fighter on the right, live (customise_preview.h, drawn by the host
// into the box with id "picture"). assets/ui/customise.rcss lays it out. VF3's looks (looks.h): colours (clothes, skin,
// hair), the outfit (the game's own second) and moves (any fighter's whole moveset).
#pragma once
#include "menu.h"
#include "looks.h"
#include "../machine/customize.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace customise {

// The picture's own camera distance (VF4's units, look_preview's: 2.8 the whole fighter): nearer than this, the 3D camera
// stays here and the picture's enlarged instead, so a close view keeps the head and the shoes there to be seen; from
// this far there's room over the tallest head for the head views to put every fighter's eyes at one height (VF4
// Recomp's 3.6)
inline constexpr float PICTURE_AT = 3.6f;
// The preview's own measures (look_preview::draw), in a fighter's spans (their parts' places' height, 5th to 95th of a
// hundred, from their lowest: about the ankles): the point it puts at the box's middle, MIDDLE over the lowest; and the
// picture's whole height at a camera distance of 1 with all of it shown, SPAN_VIEW spans (measured in its pictures:
// from PICTURE_AT a 16:9 window shows 2.14 spans, the middle 0.46 over the ankles)
inline constexpr float MIDDLE = 0.46f, SPAN_VIEW = 0.446f;

struct Host
{
	game_menu &menu;
	looks::Book &book;                                             // (the profiles' looks: the one edited, chosen on the screen)
	std::function<void()> changed;                                // a look changed: saved, and the game's
	std::function<void(int fighter, const looks::Look &look)> show;   // what the picture's to show (a fighter number)
	std::function<int()> status;                                  // the picture: 0 none yet, 1 loading, 2 showing, 3 none to be had
	std::function<void(SDL_Renderer *, const SDL_FRect &)> picture;
	// the picture's camera (customise_preview.h): nearer than PICTURE_AT the 3D camera stays there and the picture's
	// enlarged PICTURE_AT / distance; height: the point of the picture at the box's middle, 0 its top, 1 its foot
	std::function<void(float yaw, float distance, float height)> camera;
	std::function<float()> shown;    // the part of the picture's height the box shows, unenlarged
	std::function<float()> seen;     // the part of the picture's height the window shows, unenlarged (its 4:3 covers a wider one)
	std::function<float()> middle;   // where the fighter's middle (MIDDLE over their lowest) is in the picture, 0 its top, 1 its foot
	// the stage behind the fighter (the game's stage numbers; empty: none to choose), the one shown, and a change to it
	std::vector<int> stages;
	int stage = 0;
	std::function<void(int stage)> stage_changed;
	std::function<std::string(int stage)> stage_name;
	// (the moves' row the cursor rests on: the picture shows the moveset, these inputs given to the fighter shown, over
	// and over (customise_preview.h's demo: 0x40 forward, 0x80 back, 0x20 up, 0x10 down, 1 P, 2 K, 4 G, each for its
	// frames); none: standing)
	struct DemoStep { uint8_t in; int frames; };
	std::function<void(const std::vector<DemoStep> &steps)> demo;
	std::function<uint64_t()> now;   // (the screen's clock in ns, a recording's own (VF3_RECORD_MENU); none: SDL's)
	// Whether a look's parts from other costumes (0-25, -1 the body's own) go on a body, and why not (empty: they do;
	// custom::parts_refusal_of: the reason's code and the fighter it names, said in the menus' language)
	std::function<m3::custom::Refusal(int body, int head, int upper, int lower)> parts_refusal;
};

// A look's parts as the match wears them on a fighter's outfit (0 or 1): a part that won't go on that body with the
// others (a share code or looks.ini from a build that allowed it) taken off as custom::donors_for does (the head kept
// first, then the upper body); how many parts came off
int fit_parts(const Host &host, int fighter, int outfit, looks::Look &look);
// Every saved look of the book's taken that way (looks.ini as it's loaded); how many parts came off in all
int fit_book(const Host &host);

// The screen (a page to push: menu.push(customise::page(host)))
menu_page page(Host &host);

// The fighters in the select's order (the fighter row's), their numbers; and a fighter's name as the game's own
// screens print it ("Akira Yuki"), by number
constexpr int ORDER_N = 13;
extern const int ORDER[ORDER_N];
const char *fighter_name(int number);

// (tests: the fighter (a number) and the category shown, so a screen can be pictured at each)
void test_show(int fighter, int category);

} // namespace customise
