// The data folder: where the game keeps its settings, saves, screenshots, log.txt and the copy of the player's ROM.
// One file for VF1-VF4 Recomp, the same in each game (each hands it its own names: data_folder::Game); the private
// repo's docs/PORTABLE.md has the why of each rule and each file's verdict.
//
// Where it is (choose), in this order:
//  1. A marker beside the program, else in the folder above it (the download unzips into a folder of its own): a file
//     named portable.txt (or "portable", or Windows' portable.txt.txt: a New Text Document renamed with its extension
//     hidden) keeps everything in the program's folder; userdata.txt (userdata, userdata.txt.txt) in the user data
//     folder (SDL_GetPrefPath's: %APPDATA%, ~/Library/Application Support, ~/.local/share). Beside wins over above;
//     both in one place, portable.txt. A Mac app's program folder is the folder the .app is in.
//  2. Linux (the Steam Deck too) and the rest, as before: a roms folder beside the program keeps everything there (the
//     Deck's package; VF1's and VF3's keep a copy of the zips in the user data folder too: keep_zips), else the source
//     tree's zip from the current folder (the game's own folder beside it), else the user data folder. Android: the user
//     data folder (the app's own), no marker looked for.
//  3. Windows and Mac: the source tree's zip (its Makefile and src there too: a player's own roms folder made beside the
//     program isn't one), else the program's folder (portable by default) unless it can't be:
//     a Mac app run from macOS's hidden copy (App Translocation, until it's moved with the Finder); a system folder
//     (Program Files, Windows, ProgramData, a temp folder; a Mac's /Applications or ~/Applications itself, /System,
//     /Library, /private...); a folder a test file can't be made in (read-only, no permission, a path too long for
//     Windows, a name with characters Windows can't open without the UTF-8 code page); or, the first time, the user
//     data folder's files can't be brought over (no room, or a copy failed). Then the user data folder, as before,
//     said in the log every start and on screen once (the reason kept in data_folder.txt there).
//     Up to VF1 v1.10.1, VF2 v1.0.1 and VF3 v1.0.1 a roms folder a player made beside the program was taken for the
//     source tree's (vf2-recomp #48: no Virtua Fighter Kids), its settings and saves in roms/vf2_data: a folder like
//     that with settings in it (newer than any in the program's folder) is still the data folder, nothing of a player's left behind, the zips read beside it.
// The data folder's variable (VF3_DATA...) names it over all of this (tests): no test file, nothing brought.
//
// Brought over (the first start in a portable folder: it has no settings.ini and the user data folder has one): each
// file the game names (settings.ini, the NVRAM, looks.ini, its caches) and its folders' files (one level), each copied
// to a temporary name, checked (flushed to the disk; the original the same size and time after it as before), then
// renamed in, settings.ini last; never over a file that's there, never the originals touched; a relative folder in
// settings.ini (roms_folder) made absolute from the user data folder. All or nothing: no room for it, or any failure,
// and nothing's brought and this start uses the user data folder (the next tries again). The ROM zips are never copied:
// the user data folder's roms is looked in (read there) when the program's own has no set (old_roms), as VF4's. Never
// brought: log.txt, the screenshots, running.pid / link.txt / room2.txt (a copy running's own), or anything the game
// doesn't name.
//
// The user data folder's variable (VF3_SYSTEM_DATA...) stands in for SDL_GetPrefPath's (tests: SDL's Mac one ignores HOME).
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace data_folder {

// What a game keeps, and its names
struct Game
{
	const char *app;        // the user data folder's name (SDL_GetPrefPath's app): "Virtua Fighter 3 Recomp"
	const char *data_env;   // the variable that names the data folder (tests): "VF3_DATA"
	const char *system_env; // the variable that names the user data folder in SDL_GetPrefPath's place (tests): "VF3_SYSTEM_DATA"
	const char *dev_zip;    // the source tree's zip, from the current folder ("roms/vf3.zip"); null: none
	std::vector<std::string> files;       // brought over, relative to the data folder with '/' ("settings.ini", "vf3tb/backup")
	std::vector<std::string> folders;     // folders whose own files are brought too ("backgrounds")
	std::vector<std::string> path_keys;   // settings.ini's keys that name a folder ("roms_folder")
	bool keep_zips = false;   // Linux's roms_beside (the Steam Deck package): a copy of the zips kept in the user data folder
	const char *dev_data = nullptr;   // the source tree's zip's data folder ("roms/vf3_data"): a player's of before (above)
};

enum class Reason
{
	env,               // the data folder's variable
	portable_marker,   // portable.txt (the program's folder)
	userdata_marker,   // userdata.txt (the user data folder)
	program_default,   // Windows, Mac: the program's folder
	roms_beside,       // Linux: a roms folder beside the program (the program's folder)
	dev_zip,           // the source tree's zip (the game's own folder beside it)
	user_default,      // Linux and the rest: the user data folder
	// Windows, Mac: the program's folder couldn't be used (the user data folder)
	hidden_copy,       // App Translocation
	system_folder,     // inside a system folder
	not_writable,      // a test file couldn't be made there (or its path can't be)
	no_room,           // the user data folder's files wouldn't fit beside the program
	copy_failed,       // they couldn't be copied (changed meanwhile, a read or write failed)
};
const char *name(Reason r);   // ("not_writable": data_folder.txt's)

struct Choice
{
	Reason why = Reason::user_default;
	std::string folder;     // no separator at the end (a drive's root keeps its own); "" for dev_zip without the variable
	std::string keep;       // roms_beside with keep_zips: the user data folder, where a copy of the zips is kept ("" none)
	std::string marker;     // the marker found, as the log says it ("portable.txt beside the program")
	std::string user;       // the user data folder, if it was looked up
	std::string old_roms;   // program_default: the user data folder's roms, where an earlier version's zips are read (never
	                        // copied) when the data folder's own roms has none ("" none)
	std::vector<std::string> copied;   // what was brought from the user data folder (relative names)
	std::vector<std::string> log;      // for the log once it's open (English)
	bool note = false;      // something to say on screen once: a fallback (not said before) or what was brought
	bool program() const { return why == Reason::portable_marker || why == Reason::program_default || why == Reason::roms_beside; }
	bool fallback() const { return why >= Reason::hidden_copy; }
};

// Where this run's data goes (and the first time a portable folder is used, the user data folder's brought over).
// dev_ok: the source tree's zip may be used (no ROM folder of the player's given)
Choice choose(const Game &g, bool dev_ok = true);
// The note was said on screen: a fallback's isn't said again for the same reason (data_folder.txt in the folder)
void noted(const Choice &c);

// ---- the system, as choose sees it (tests make their own) ----
enum class OS { windows, mac, other, android };
struct System
{
	OS os = OS::other;
	std::string program;   // the program's folder, with its separator at the end (a Mac app's: the .app's folder)
	std::string here;      // SDL_GetBasePath (Linux's roms folder beside it)
	std::function<std::string(const char *)> env;              // a variable ("" unset)
	std::function<std::string(const char *app)> pref;          // SDL_GetPrefPath (makes the folder)
	std::function<bool(const std::string &folder, std::string &why)> writable;   // a file made there and removed
	std::function<int64_t(const std::string &folder)> free_space;                // bytes (-1 unknown)
	std::vector<std::string> system_roots;   // folders everything inside is a system folder
	std::vector<std::string> system_exact;   // folders that are one themselves (a Mac's /Applications)
	bool utf8_names = true;   // Windows: fopen takes UTF-8 (the manifest's code page)
	size_t max_folder = 0;    // Windows: the longest folder the game's files fit under (MAX_PATH less the longest name)
	char sep = '/';
	std::function<void()> after_copy;   // tests: between the copies and their check
};
System real_system();   // (VF_DATA_OS=windows|mac|other: another system's rules here, for tests)
Choice choose(const Game &g, const System &s, bool dev_ok = true);

} // namespace data_folder
