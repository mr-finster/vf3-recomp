// datafoldertest: src/host/data_folder's choice and its bringing over, every case (in make test). The same test in
// VF1-VF3 Recomp (the file it tests is the same in each). Real files in a temporary folder; the system's other facts
// (which system, its folders, whether a folder can be written) made up for each case.
//   datafoldertest [folder]   (a temporary one by default, removed after)
#include "../src/host/data_folder.h"

#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using namespace data_folder;

static int failures = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { failures++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static fs::path root;

static std::string read(const fs::path &p)
{
	std::ifstream f(p, std::ios::binary);
	std::stringstream s;
	s << f.rdbuf();
	return s.str();
}
static void write(const fs::path &p, const std::string &text)
{
	fs::create_directories(p.parent_path());
	std::ofstream f(p, std::ios::binary | std::ios::trunc);
	f << text;
}
static std::string u8(const fs::path &p) { const std::u8string s = p.u8string(); return std::string(s.begin(), s.end()); }

// What the game keeps (VF3's names: the test's own copy)
static const Game GAME = {
	"Datafoldertest Recomp", "DFT_DATA", "DFT_SYSTEM_DATA", "dev/roms/dft.zip",
	{ "settings.ini", "backup", "eeprom", "vf3tb/backup", "vf3tb/eeprom", "wide_select.cache", "gamecontrollerdb.txt", "looks.ini" },
	{ "backgrounds" },
	{ "roms_folder" },
	true, "roms/dft_data",
};

// A made-up system: the program's folder and the user data folder real folders under root (unless a path's given)
struct Fake
{
	System s;
	std::map<std::string, std::string> vars;
	int pref_calls = 0, probes = 0;
	bool can_write = true;
	std::string pref_dir;
	Fake(OS os, const std::string &program, const std::string &pref)
	{
		pref_dir = pref;
		s.os = os;
		s.program = program + "/";
		s.here = s.program;
		s.env = [this](const char *n) { auto it = vars.find(n); return it == vars.end() ? std::string() : it->second; };
		s.pref = [this](const char *) { pref_calls++; fs::create_directories(fs::path(pref_dir)); return pref_dir + "/"; };
		s.writable = [this](const std::string &, std::string &why) { probes++; if (!can_write) why = "(the test's: not writable)"; return can_write; };
		s.free_space = [](const std::string &) -> int64_t { return int64_t(1) << 40; };
	}
	Choice run(bool dev_ok = true) { return choose(GAME, s, dev_ok); }
};

static int case_n = 0;
// A fresh pair of folders: the program's ("<n>/Some Folder/VF3") and the user data folder ("<n>/user/Datafoldertest Recomp")
struct Place
{
	fs::path base, program, user;
	Place(const std::string &prog_name = "Some Folder/VF3", const std::string &user_name = "user/Datafoldertest Recomp")
	{
		base = root / std::to_string(++case_n);
		program = base / fs::path(std::u8string(prog_name.begin(), prog_name.end()));
		user = base / fs::path(std::u8string(user_name.begin(), user_name.end()));
		fs::create_directories(program);
		write(program / "VirtuaFighter3.exe", "the program");
	}
	std::string p() const { return u8(program); }
	std::string u() const { return u8(user); }
};

// A player's user data folder as an earlier version left it
static void old_data(const fs::path &user, const std::string &settings = "# settings\nscale = 3\nroms_folder = ../ROMs\nonline_name = Akira\n")
{
	write(user / "settings.ini", settings);
	write(user / "backup", std::string(8192, '\x5A'));
	write(user / "eeprom", std::string(128, '\x01'));
	write(user / "vf3tb/backup", std::string(8192, '\x22'));
	write(user / "vf3tb/eeprom", std::string(128, '\x33'));
	write(user / "wide_select.cache", "cache bytes");
	write(user / "gamecontrollerdb.txt", "03000000,Some Pad,a:b0,\n");
	write(user / "backgrounds/stage_beach.png", "a picture");
	write(user / "backgrounds/stage_snow.jpg", "another");
	write(user / "roms/vf3.zip", std::string(300000, 'Z'));
	write(user / "roms/other.zip", "not the game's");
	write(user / "log.txt", "the last run's log");
	write(user / "log.1.txt", "the one before");
	write(user / "running.pid", "4242");
	write(user / "link.txt", "vf3recomp://vf3/join/ABC");
	write(user / "room2.txt", "a room's seat");
	write(user / "gpu-start.crashed", "1");
	write(user / "Screenshots/vf3-1.png", "a screenshot");
}

static std::map<std::string, std::pair<std::string, fs::file_time_type>> snapshot(const fs::path &dir)
{
	std::map<std::string, std::pair<std::string, fs::file_time_type>> m;
	for (const auto &e : fs::recursive_directory_iterator(dir))
		if (e.is_regular_file()) m[fs::relative(e.path(), dir).generic_string()] = { read(e.path()), e.last_write_time() };
	return m;
}

static bool any_temp(const fs::path &dir)
{
	for (const auto &e : fs::recursive_directory_iterator(dir))
		if (e.path().filename().string().find(".copy-") != std::string::npos) return true;
	return false;
}

static bool has(const Choice &c, const std::string &text)
{
	for (const std::string &l : c.log) if (l.find(text) != std::string::npos) return true;
	return false;
}

static void markers()
{
	// portable.txt and its variants, beside and above; userdata.txt the same; beside wins; portable.txt wins a tie
	struct M { const char *beside, *above; Reason want; const char *said; };
	const M cases[] = {
		{ "portable.txt", nullptr, Reason::portable_marker, "portable.txt beside the program" },
		{ "portable", nullptr, Reason::portable_marker, "portable beside the program" },
		{ "portable.txt.txt", nullptr, Reason::portable_marker, "portable.txt.txt beside the program" },
		{ nullptr, "portable.txt", Reason::portable_marker, "portable.txt in the folder above" },
		{ nullptr, "portable.txt.txt", Reason::portable_marker, "portable.txt.txt in the folder above" },
		{ "userdata.txt", nullptr, Reason::userdata_marker, "userdata.txt beside the program" },
		{ "userdata", nullptr, Reason::userdata_marker, "userdata beside the program" },
		{ "userdata.txt.txt", nullptr, Reason::userdata_marker, "userdata.txt.txt beside the program" },
		{ nullptr, "userdata.txt", Reason::userdata_marker, "userdata.txt in the folder above" },
		{ "userdata.txt", "portable.txt", Reason::userdata_marker, "userdata.txt beside the program" },
		{ "portable.txt", "userdata.txt", Reason::portable_marker, "portable.txt beside the program" },
	};
	for (OS os : { OS::windows, OS::mac, OS::other }) {
		for (const M &m : cases) {
			Place pl;
			if (m.beside) write(pl.program / m.beside, "");
			if (m.above) write(pl.program.parent_path() / m.above, "");
			old_data(pl.user);   // (a marker: nothing brought, whatever's there)
			Fake f(os, pl.p(), pl.u());
			const Choice c = f.run();
			CHECK(c.why == m.want);
			CHECK(c.marker == m.said);
			CHECK(c.folder == (m.want == Reason::portable_marker ? pl.p() : pl.u()));
			CHECK(c.copied.empty() && !c.note && c.keep.empty());
			CHECK(f.probes == 0);
			CHECK(m.want != Reason::portable_marker || f.pref_calls == 0);   // (portable.txt: the user data folder never made)
			CHECK(!fs::exists(pl.program / "settings.ini"));
		}
		// both beside: portable.txt
		Place pl;
		write(pl.program / "userdata.txt", "");
		write(pl.program / "portable", "");
		Fake f(os, pl.p(), pl.u());
		CHECK(f.run().why == Reason::portable_marker);
		// a folder named portable.txt isn't one
		Place p2;
		fs::create_directories(p2.program / "portable.txt");
		Fake f2(os, p2.p(), p2.u());
		CHECK(f2.run().why != Reason::portable_marker);
	}
}

static void linux_and_deck()
{
	// as before: the user data folder; a roms folder beside the program (the Deck's package) keeps everything there,
	// a copy of the zips in the user data folder; the source tree's zip
	{
		Place pl;
		Fake f(OS::other, pl.p(), pl.u());
		const Choice c = f.run();
		CHECK(c.why == Reason::user_default && c.folder == pl.u() && c.keep.empty() && f.probes == 0 && !c.note);
	}
	{
		Place pl;
		old_data(pl.user);
		Fake f(OS::other, pl.p(), pl.u());
		const Choice c = f.run();
		CHECK(c.why == Reason::user_default && c.folder == pl.u() && c.copied.empty());
		CHECK(!fs::exists(pl.program / "settings.ini"));
	}
	{
		Place pl;
		fs::create_directories(pl.program / "roms");
		Fake f(OS::other, pl.p(), pl.u());
		const Choice c = f.run();
		CHECK(c.why == Reason::roms_beside && c.folder == pl.p() && c.keep == pl.u() && c.program());
		Game no_keep = GAME;   // (VF2's: no copy kept, the user data folder not even made)
		no_keep.keep_zips = false;
		const int calls = f.pref_calls;
		const Choice n = choose(no_keep, f.s);
		CHECK(n.why == Reason::roms_beside && n.keep.empty() && f.pref_calls == calls);
		f.vars["DFT_DATA"] = u8(pl.base / "elsewhere");   // (the variable: no copy kept)
		const Choice e = f.run();
		CHECK(e.why == Reason::env && e.folder == u8(pl.base / "elsewhere") && e.keep.empty());
	}
	{
		Place pl;
		fs::create_directories(pl.program / "roms");
		write(pl.program / "userdata.txt", "");
		Fake f(OS::other, pl.p(), pl.u());
		const Choice c = f.run();
		CHECK(c.why == Reason::userdata_marker && c.folder == pl.u() && c.keep.empty());
	}
	{
		Place pl;
		fs::create_directories(pl.program / "roms");
		write(pl.program / "portable.txt", "");
		Fake f(OS::other, pl.p(), pl.u());
		const Choice c = f.run();
		CHECK(c.why == Reason::portable_marker && c.keep.empty() && f.pref_calls == 0);
	}
	// the source tree's zip (from the current folder): after the markers and the roms folder, before the user data folder
	{
		Place pl;
		const fs::path was = fs::current_path();
		fs::current_path(pl.base);
		write(pl.base / "dev/roms/dft.zip", "zip");
		for (OS os : { OS::other, OS::windows, OS::mac }) {   // (a player's own roms folder, no source tree round it: vf2-recomp #48)
			Fake f(os, pl.p(), pl.u());
			CHECK(f.run().why == (os == OS::other ? Reason::user_default : Reason::program_default));
			write(pl.base / "dev/Makefile", "");
			CHECK(f.run().why == (os == OS::other ? Reason::user_default : Reason::program_default));
			fs::remove(pl.base / "dev/Makefile");
		}
		write(pl.base / "dev/Makefile", "");
		fs::create_directories(pl.base / "dev/src/host");
		for (OS os : { OS::other, OS::windows, OS::mac }) {
			Fake f(os, pl.p(), pl.u());
			const Choice c = f.run();
			CHECK(c.why == Reason::dev_zip && c.folder.empty() && f.probes == 0);
			CHECK(f.run(false).why == (os == OS::other ? Reason::user_default : Reason::program_default));   // (a ROM folder given)
			f.vars["DFT_DATA"] = "/somewhere";
			const Choice e = f.run();
			CHECK(e.why == Reason::dev_zip && e.folder == "/somewhere");
		}
		Place p2;
		fs::create_directories(p2.program / "roms");
		Fake f(OS::other, p2.p(), p2.u());
		CHECK(f.run().why == Reason::roms_beside);
		fs::current_path(was);
	}
	{
		Place pl;
		Fake f(OS::android, pl.p(), pl.u());
		const Choice c = f.run();
		CHECK(c.why == Reason::user_default && c.folder == pl.u());
		fs::create_directories(pl.program / "roms");   // (Android: always the app's own folder, whatever's "beside" it)
		write(pl.program / "portable.txt", "");
		const fs::path was = fs::current_path();
		fs::current_path(pl.base);
		write(pl.base / "dev/roms/dft.zip", "zip");
		const Choice a = f.run();
		CHECK(a.why == Reason::user_default && a.folder == pl.u() && a.marker.empty());
		fs::current_path(was);
	}
}

// The data folder of a player taken for the source tree by an earlier version: still theirs, the zips read above it
static void taken_for_source()
{
	const fs::path was_dir = fs::current_path();
	for (OS os : { OS::windows, OS::mac }) {
		Place pl;
		const fs::path was = pl.program / "roms/dft_data";
		write(pl.program / "roms/dft.zip", "zip");
		Fake f(os, pl.p(), pl.u());
		CHECK(f.run().folder == pl.p());   // (none: the program's folder)
		write(was / "settings.ini", "scale = 3\n");
		Choice c = f.run();
		CHECK(c.why == Reason::program_default && c.program() && !c.fallback() && !c.note);
		CHECK(fs::equivalent(c.folder, was) && fs::equivalent(c.old_roms, pl.program / "roms") && c.copied.empty());
		CHECK(!fs::exists(pl.program / "settings.ini"));
		// the first start's settings, in the program's folder, older: the later ones; the program's newer: those
		write(pl.program / "settings.ini", "scale = 2\n");
		fs::last_write_time(pl.program / "settings.ini", fs::last_write_time(was / "settings.ini") - std::chrono::hours(1));
		CHECK(fs::equivalent(f.run().folder, was));
		fs::last_write_time(pl.program / "settings.ini", fs::last_write_time(was / "settings.ini") + std::chrono::hours(1));
		CHECK(f.run().folder == pl.p());
		fs::last_write_time(pl.program / "settings.ini", fs::last_write_time(was / "settings.ini") - std::chrono::hours(1));
		write(pl.program / "portable.txt", "");   // (a marker says)
		CHECK(f.run().folder == pl.p());
	}
	fs::current_path(was_dir);
}

static void windows_mac_default()
{
	for (OS os : { OS::windows, OS::mac }) {
		// a new player: the program's folder; the user data folder made to look in, then taken away (empty)
		{
			Place pl;
			Fake f(os, pl.p(), pl.u());
			const Choice c = f.run();
			CHECK(c.why == Reason::program_default && c.folder == pl.p() && c.program() && !c.fallback());
			CHECK(f.probes == 1 && c.copied.empty() && !c.note && c.keep.empty() && c.old_roms.empty());
			CHECK(!fs::exists(pl.user));
			CHECK(has(c, "the default"));
		}
		// a roms folder beside it changes nothing (no copy kept in the user data folder)
		{
			Place pl;
			fs::create_directories(pl.program / "roms");
			Fake f(os, pl.p(), pl.u());
			const Choice c = f.run();
			CHECK(c.why == Reason::program_default && c.keep.empty());
		}
		// the variable: no test file, nothing looked up or brought
		{
			Place pl;
			old_data(pl.user);
			Fake f(os, pl.p(), pl.u());
			f.vars["DFT_DATA"] = u8(pl.base / "test data/");
			const Choice c = f.run();
			CHECK(c.why == Reason::env && c.folder == u8(pl.base / "test data") && f.probes == 0 && f.pref_calls == 0 && !c.note);
			CHECK(!fs::exists(pl.program / "settings.ini"));
		}
		// not writable: the user data folder, said once (a different reason said again)
		{
			Place pl;
			old_data(pl.user);
			Fake f(os, pl.p(), pl.u());
			f.can_write = false;
			const Choice c = f.run();
			CHECK(c.why == Reason::not_writable && c.folder == pl.u() && c.fallback() && c.note && !c.program());
			CHECK(c.copied.empty() && !fs::exists(pl.program / "settings.ini"));
			CHECK(has(c, "can't be used"));
			noted(c);
			const Choice again = f.run();
			CHECK(again.why == Reason::not_writable && !again.note);
			f.s.system_roots = { pl.p() };
			const Choice other = f.run();
			CHECK(other.why == Reason::system_folder && other.note);
			CHECK(read(pl.user / "data_folder.txt").find("said = not_writable") != std::string::npos);
		}
	}
	// Windows: Program Files and the rest (case and separators aside), WindowsApps, a temp folder, a path too long, a
	// name this Windows can't open
	{
		const std::string user = u8(root / "win-user");
		struct W { const char *program; std::vector<std::string> roots; Reason want; };
		const W cases[] = {
			{ "C:\\Program Files\\VirtuaFighter3", { "C:\\Program Files" }, Reason::system_folder },
			{ "c:\\program files\\VirtuaFighter3\\sub", { "C:\\Program Files\\" }, Reason::system_folder },
			{ "C:/Program Files (x86)/VirtuaFighter3", { "C:\\Program Files", "C:\\Program Files (x86)" }, Reason::system_folder },
			{ "C:\\Windows\\System32", { "C:\\WINDOWS" }, Reason::system_folder },
			{ "D:\\WindowsApps\\Something", {}, Reason::system_folder },
			{ "C:\\Users\\Ann\\AppData\\Local\\Temp\\Temp1_VirtuaFighter3Recomp-windows.zip\\VirtuaFighter3", { "C:\\Users\\Ann\\AppData\\Local\\Temp" }, Reason::system_folder },
			{ "C:\\Program FilesX\\VirtuaFighter3", { "C:\\Program Files" }, Reason::program_default },
			{ "C:\\Users\\Ann\\Downloads\\VirtuaFighter3Recomp-windows\\VirtuaFighter3", { "C:\\Program Files", "C:\\Users\\Ann\\AppData\\Local\\Temp" }, Reason::program_default },
			{ "E:\\", { "C:\\Program Files" }, Reason::program_default },
		};
		for (const W &w : cases) {
			Fake f(OS::windows, w.program, user);
			f.s.program = w.program;
			f.s.system_roots = w.roots;
			f.s.max_folder = 200;
			const Choice c = f.run();
			CHECK(c.why == w.want);
			if (c.why != w.want) fprintf(stderr, "  (%s: %s)\n", w.program, name(c.why));
			CHECK(c.folder == (w.want == Reason::program_default ? (std::string(w.program) == "E:\\" ? std::string("E:\\") : std::string(w.program)) : user));
		}
		Fake f(OS::windows, "C:\\Games\\" + std::string(220, 'x'), user);
		f.s.max_folder = 200;
		CHECK(f.run().why == Reason::not_writable && f.probes == 0);
		Fake g(OS::windows, "C:\\Jeux vidéo\\VirtuaFighter3", user);
		g.s.utf8_names = false;
		CHECK(g.run().why == Reason::not_writable && g.probes == 0);
		Fake h(OS::windows, "C:\\Games\\VirtuaFighter3", user);
		h.s.utf8_names = false;   // (an ASCII name opens anyway)
		CHECK(h.run().why == Reason::program_default);
	}
	// Mac: App Translocation, /Applications or ~/Applications itself, a folder of its own in it
	{
		const std::string user = u8(root / "mac-user");
		struct M { const char *program; Reason want; };
		const M cases[] = {
			{ "/private/var/folders/x1/abc/T/AppTranslocation/1F2E-33/d", Reason::hidden_copy },
			{ "/Applications", Reason::system_folder },
			{ "/applications/", Reason::system_folder },
			{ "/Users/ann/Applications", Reason::system_folder },
			{ "/Applications/Virtua Fighter 3 Recomp", Reason::program_default },
			{ "/Users/ann/Downloads/Virtua Fighter 3 Recomp", Reason::program_default },
			{ "/System/Applications", Reason::system_folder },
			{ "/private/tmp/x", Reason::system_folder },
			{ "/var/folders/x1/abc/T/x", Reason::system_folder },
		};
		for (const M &m : cases) {
			Fake f(OS::mac, m.program, user);
			f.s.program = m.program;
			f.s.system_roots = { "/System", "/Library", "/usr", "/bin", "/sbin", "/private", "/var", "/tmp", "/etc", "/cores" };
			f.s.system_exact = { "/", "/Applications", "/Users", "/Users/ann/Applications" };
			const Choice c = f.run();
			CHECK(c.why == m.want);
			if (c.why != m.want) fprintf(stderr, "  (%s: %s)\n", m.program, name(c.why));
			CHECK(m.want == Reason::program_default || (c.folder == user && c.note));
			CHECK(m.want != Reason::hidden_copy || has(c, "App Translocation"));
		}
		// a read-only volume (a disk image): the test file
		Fake f(OS::mac, "/Volumes/Virtua Fighter 3 Recomp", user);
		f.can_write = false;
		CHECK(f.run().why == Reason::not_writable);
	}
	// the real test file: a folder that's there, one that isn't
	{
		const System real = real_system();
		std::string why;
		Place pl;
		CHECK(real.writable(pl.p(), why));
		CHECK(fs::directory_iterator(pl.program) != fs::directory_iterator() && !fs::exists(pl.program / ".write-test.tmp"));
		size_t n = 0;
		for (auto it = fs::directory_iterator(pl.program); it != fs::directory_iterator(); ++it) n++;
		CHECK(n == 1);   // (the program only: the test file gone)
		CHECK(!real.writable(u8(pl.base / "no such folder"), why) && !why.empty());
	}
}

// The user data folder's variable in SDL_GetPrefPath's place (tests), wherever the user data folder's used
static void system_variable()
{
	Place pl;
	const fs::path sys = pl.base / "system data";
	old_data(sys);
	{
		Fake f(OS::windows, pl.p(), pl.u());
		f.vars["DFT_SYSTEM_DATA"] = u8(sys);
		const Choice c = f.run();
		CHECK(c.why == Reason::program_default && c.user == u8(sys) && f.pref_calls == 0 && fs::exists(pl.program / "settings.ini"));
		CHECK(c.old_roms == u8(sys / "roms"));
	}
	{
		Place p2;
		Fake f(OS::mac, p2.p(), p2.u());
		f.vars["DFT_SYSTEM_DATA"] = u8(p2.base / "made/");
		f.can_write = false;
		const Choice c = f.run();
		CHECK(c.why == Reason::not_writable && c.folder == u8(p2.base / "made") && fs::is_directory(p2.base / "made") && f.pref_calls == 0);
	}
	for (OS os : { OS::other, OS::windows }) {
		Place p3;
		write(p3.program / "userdata.txt", "");
		Fake f(os, p3.p(), p3.u());
		f.vars["DFT_SYSTEM_DATA"] = u8(sys);
		CHECK(f.run().folder == u8(sys) && f.pref_calls == 0);
	}
}

static void bringing_over()
{
	for (OS os : { OS::windows, OS::mac }) {
		// everything the game names, its folders' files and its zips; settings.ini's relative folder made absolute; the
		// originals as they were; nothing else; no temporary file left
		{
			Place pl("Downloads/VF3 Ü 日本", "AppData/Roaming/Datafoldertest Recomp é");
			old_data(pl.user, "# settings\r\nscale = 3\r\nroms_folder = ../ROMs\r\nonline_name = Akira\r\n  roms_folder=\"my roms\"  \r\nroms_folder = ~/ROMs\r\nroms_folder = /abs/ROMs\r\nroms_folder_x = ../no\r\nlanguage = fr");
			const auto before = snapshot(pl.user);
			Fake f(os, pl.p(), pl.u());
			const Choice c = f.run();
			CHECK(c.why == Reason::program_default && c.folder == pl.p() && c.note);
			const std::vector<std::string> want = { "backup", "eeprom", "vf3tb/backup", "vf3tb/eeprom", "wide_select.cache", "gamecontrollerdb.txt",
			                                        "backgrounds/stage_beach.png", "backgrounds/stage_snow.jpg", "settings.ini" };
			CHECK(c.copied == want);
			for (const std::string &r : want)
				if (r != "settings.ini") CHECK(read(pl.program / r) == read(pl.user / r));
			const std::string u = pl.u();
			CHECK(read(pl.program / "settings.ini") == "# settings\r\nscale = 3\r\nroms_folder = " + u + "/../ROMs\r\nonline_name = Akira\r\nroms_folder = " + u +
			                                          "/my roms\r\nroms_folder = ~/ROMs\r\nroms_folder = /abs/ROMs\r\nroms_folder_x = ../no\r\nlanguage = fr");
			for (const char *no : { "log.txt", "log.1.txt", "running.pid", "link.txt", "room2.txt", "gpu-start.crashed", "Screenshots", "roms", "looks.ini", "data_folder.txt" })
				CHECK(!fs::exists(pl.program / no));
			CHECK(c.old_roms == u8(pl.user / "roms"));   // (the ROM copy read where it is, never copied)
			CHECK(!any_temp(pl.program));
			CHECK(snapshot(pl.user) == before);
			CHECK(has(c, "brought from the user data folder") && has(c, "left in the user data folder") && has(c, "Screenshots"));
			// the next start: in use, nothing again
			const Choice next = f.run();
			CHECK(next.why == Reason::program_default && next.copied.empty() && !next.note);
		}
		// in use already (a settings.ini there): nothing brought
		{
			Place pl;
			old_data(pl.user);
			write(pl.program / "settings.ini", "scale = 1\n");
			Fake f(os, pl.p(), pl.u());
			const Choice c = f.run();
			CHECK(c.why == Reason::program_default && c.copied.empty() && !c.note && read(pl.program / "settings.ini") == "scale = 1\n");
			CHECK(!fs::exists(pl.program / "backup"));
		}
		// no settings.ini in the user data folder: nothing brought (its zip kept there alone isn't a player's data)
		{
			Place pl;
			write(pl.user / "roms/vf3.zip", "zip");
			Fake f(os, pl.p(), pl.u());
			const Choice c = f.run();
			CHECK(c.why == Reason::program_default && c.copied.empty() && !fs::exists(pl.program / "roms"));
			CHECK(fs::exists(pl.user / "roms/vf3.zip"));   // (not empty: left)
			CHECK(c.old_roms == u8(pl.user / "roms"));
		}
		// one there already isn't written over
		{
			Place pl;
			old_data(pl.user);
			write(pl.program / "backup", "mine");
			Fake f(os, pl.p(), pl.u());
			const Choice c = f.run();
			CHECK(c.why == Reason::program_default && read(pl.program / "backup") == "mine" && fs::exists(pl.program / "settings.ini"));
			CHECK(has(c, "kept the ones here already: backup"));
		}
		// no room for it all: none of it, the user data folder this start
		{
			Place pl;
			old_data(pl.user);
			const auto before = snapshot(pl.user);
			Fake f(os, pl.p(), pl.u());
			f.s.free_space = [](const std::string &) -> int64_t { return 32ll << 20; };
			const Choice c = f.run();
			CHECK(c.why == Reason::no_room && c.folder == pl.u() && c.note && c.copied.empty());
			CHECK(snapshot(pl.program).size() == 1);   // (the program alone)
			CHECK(snapshot(pl.user) == before);
			f.s.free_space = [](const std::string &) -> int64_t { return -1; };   // (unknown: tried; a full disk fails the copy)
			CHECK(f.run().why == Reason::program_default);
		}
		// an original changed while it was copied (another copy running): none of it, tried again at the next start
		{
			Place pl;
			old_data(pl.user);
			Fake f(os, pl.p(), pl.u());
			const fs::path b = pl.user / "backup";
			f.s.after_copy = [b] { write(b, std::string(8192, '\x5B')); fs::last_write_time(b, fs::last_write_time(b) + std::chrono::seconds(2)); };
			const Choice c = f.run();
			CHECK(c.why == Reason::copy_failed && c.folder == pl.u() && c.copied.empty() && c.note);
			CHECK(snapshot(pl.program).size() == 1 && !any_temp(pl.program));
			f.s.after_copy = nullptr;
			const Choice again = f.run();
			CHECK(again.why == Reason::program_default && read(pl.program / "backup") == std::string(8192, '\x5B'));
		}
		// a write that fails (vf3tb is a file here): none of it, no temporary file left
		{
			Place pl;
			old_data(pl.user);
			write(pl.program / "vf3tb", "a file, not a folder");
			Fake f(os, pl.p(), pl.u());
			const Choice c = f.run();
			CHECK(c.why == Reason::copy_failed && c.folder == pl.u() && !fs::exists(pl.program / "settings.ini") && !any_temp(pl.program));
			CHECK(!fs::exists(pl.program / "backup"));
		}
		// a start that stopped midway: its temporary files gone, its renamed files kept, the rest brought
		{
			Place pl;
			old_data(pl.user);
			write(pl.program / "backup.copy-99999", "half");
			write(pl.program / "eeprom", read(pl.user / "eeprom"));
			Fake f(os, pl.p(), pl.u());
			const Choice c = f.run();
			CHECK(c.why == Reason::program_default && !any_temp(pl.program) && read(pl.program / "backup") == read(pl.user / "backup"));
			CHECK(std::find(c.copied.begin(), c.copied.end(), "eeprom") == c.copied.end() && fs::exists(pl.program / "settings.ini"));
		}
		// settings.ini with nothing relative, no zip, no folders: byte for byte
		{
			Place pl;
			write(pl.user / "settings.ini", "scale = 2\nroms_folder = C:\\ROMs\\vf3\n");
			Fake f(os, pl.p(), pl.u());
			const Choice c = f.run();
			CHECK(c.copied == std::vector<std::string>{ "settings.ini" } && read(pl.program / "settings.ini") == read(pl.user / "settings.ini"));
		}
	}
#ifndef _WIN32
	// two copies of the game started at once: each a whole copy, or the user data folder (never half)
	for (int round = 0; round < 6; round++) {
		Place pl;
		old_data(pl.user);
		write(pl.user / "backgrounds/big.png", std::string(4 << 20, 'T'));
		pid_t kids[2];
		for (pid_t &k : kids) {
			k = fork();
			if (k == 0) {
				Fake f(OS::windows, pl.p(), pl.u());
				const Choice c = f.run();
				_exit(c.why == Reason::program_default ? 10 : c.why == Reason::copy_failed ? 11 : 12);
			}
		}
		int got[2] = {};
		for (int i = 0; i < 2; i++) { int st = 0; waitpid(kids[i], &st, 0); got[i] = WIFEXITED(st) ? WEXITSTATUS(st) : -1; }
		CHECK((got[0] == 10 || got[0] == 11) && (got[1] == 10 || got[1] == 11) && (got[0] == 10 || got[1] == 10));
		for (const char *r : { "settings.ini", "backup", "eeprom", "vf3tb/backup", "wide_select.cache", "backgrounds/stage_beach.png" })
			CHECK(fs::exists(pl.program / r) && (std::string(r) == "settings.ini" || read(pl.program / r) == read(pl.user / r)));
		CHECK(!any_temp(pl.program) && !fs::exists(pl.program / "roms"));
	}
#endif
}

int main(int argc, char **argv)
{
	root = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / ("datafoldertest-" + std::to_string(long(SDL_GetTicksNS() % 1000000007)));
	fs::remove_all(root);
	fs::create_directories(root);
	root = fs::canonical(root);
	markers();
	linux_and_deck();
	taken_for_source();
	windows_mac_default();
	system_variable();
	bringing_over();
	if (argc <= 1) fs::remove_all(root);
	printf("datafoldertest: %d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
