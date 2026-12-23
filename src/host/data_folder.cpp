// The data folder (data_folder.h): the same file in VF1-VF4 Recomp.
#include "data_folder.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <set>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace data_folder {

const char *name(Reason r)
{
	static const char *const NAMES[] = { "env", "portable_marker", "userdata_marker", "program_default", "roms_beside", "dev_zip",
	                                     "user_default", "hidden_copy", "system_folder", "not_writable", "no_room", "copy_failed" };
	return NAMES[int(r)];
}

namespace {

constexpr int64_t MARGIN = 64ll << 20;        // free beside the program after the copy, for what the game writes there
const char *const SAID_FILE = "data_folder.txt";

long own_pid()
{
#ifdef _WIN32
	return long(GetCurrentProcessId());
#else
	return long(getpid());
#endif
}

bool is_sep(char c) { return c == '/' || c == '\\'; }

// (no separator at the end, but a root's: "/", "C:\")
std::string trimmed(std::string f)
{
	while (f.size() > 1 && is_sep(f.back()) && !(f.size() == 3 && f[1] == ':')) f.pop_back();
	return f;
}

std::string join(const std::string &dir, std::string rel, char sep)
{
	if (sep != '/') std::replace(rel.begin(), rel.end(), '/', sep);
	if (dir.empty()) return rel;
	return is_sep(dir.back()) ? dir + rel : dir + sep + rel;
}

std::string parent(const std::string &p)
{
	const size_t cut = p.find_last_of("/\\");
	return cut == std::string::npos ? std::string() : p.substr(0, cut);
}

bool path_info(const std::string &p, SDL_PathInfo &i) { return SDL_GetPathInfo(p.c_str(), &i); }
bool is_file(const std::string &p) { SDL_PathInfo i; return path_info(p, i) && i.type == SDL_PATHTYPE_FILE; }
bool is_dir(const std::string &p) { SDL_PathInfo i; return path_info(p, i) && i.type == SDL_PATHTYPE_DIRECTORY; }
bool exists(const std::string &p) { SDL_PathInfo i; return path_info(p, i); }
bool file_stat(const std::string &p, uint64_t &size, SDL_Time &time)
{
	SDL_PathInfo i;
	if (!path_info(p, i) || i.type != SDL_PATHTYPE_FILE) return false;
	size = i.size;
	time = i.modify_time;
	return true;
}

// A folder's own entries' names (files: true, folders: false)
std::vector<std::pair<std::string, bool>> entries(const std::string &dir)
{
	std::vector<std::pair<std::string, bool>> out;
	struct ctx { const std::string *dir; std::vector<std::pair<std::string, bool>> *out; } x{ &dir, &out };
	SDL_EnumerateDirectory(dir.c_str(), [](void *ud, const char *d, const char *name) -> SDL_EnumerationResult {
		auto *x = static_cast<ctx *>(ud);
		SDL_PathInfo i;
		if (SDL_GetPathInfo((std::string(d) + name).c_str(), &i)) x->out->push_back({ name, i.type == SDL_PATHTYPE_FILE });
		return SDL_ENUM_CONTINUE;
	}, &x);
	std::sort(out.begin(), out.end());
	return out;
}

std::string mb(uint64_t n)
{
	char b[32];
	snprintf(b, sizeof b, "%.1f MB", double(n) / (1 << 20));
	return b;
}

// ---- the markers ----
struct Marker { Reason kind = Reason::user_default; std::string said; };

// Beside the program, then in the folder above; at each place portable.txt first
Marker find_marker(std::string folder)
{
	Marker m;
	if (folder.empty()) return m;
	if (!is_sep(folder.back())) folder += '/';
	std::string up = folder;
	while (!up.empty() && is_sep(up.back())) up.pop_back();
	const size_t cut = up.find_last_of("/\\");
	up = cut == std::string::npos ? std::string() : up.substr(0, cut + 1);
	static const char *const BASES[] = { "portable", "userdata" };
	static const char *const ENDS[] = { ".txt", "", ".txt.txt" };
	for (int above = 0; above < 2; above++) {
		const std::string &dir = above ? up : folder;
		if (dir.empty()) continue;
		for (int b = 0; b < 2; b++)
			for (const char *end : ENDS)
				if (is_file(dir + BASES[b] + end)) {
					m.kind = b == 0 ? Reason::portable_marker : Reason::userdata_marker;
					m.said = std::string(BASES[b]) + end + (above ? " in the folder above" : " beside the program");
					return m;
				}
	}
	return m;
}

// ---- system folders ----
// (compared as a Windows or a Mac file system does: case and separators aside)
std::string folded(std::string p)
{
	for (char &c : p) {
		if (c == '\\') c = '/';
		else if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
	}
	while (p.size() > 1 && p.back() == '/' && !(p.size() == 3 && p[1] == ':')) p.pop_back();
	return p;
}

bool within(const std::string &f, const std::string &root)
{
	if (root.empty()) return false;
	if (f == root) return true;
	const std::string r = root.back() == '/' ? root : root + '/';
	return f.compare(0, r.size(), r) == 0;
}

// The system folder the program's is in (or is), else ""
std::string system_folder(const std::string &program, const System &s)
{
	const std::string f = folded(program);
	for (const std::string &r : s.system_roots)
		if (within(f, folded(r))) return r;
	for (const std::string &e : s.system_exact)
		if (!e.empty() && f == folded(e)) return e;
	if (s.os == OS::windows && (f.find("/windowsapps/") != std::string::npos || (f.size() >= 12 && f.compare(f.size() - 12, 12, "/windowsapps") == 0)))
		return "WindowsApps";
	return "";
}

bool ascii(const std::string &s)
{
	for (unsigned char c : s) if (c >= 0x80) return false;
	return true;
}

// ---- what was said ----
std::string load(const std::string &path, bool &ok)
{
	size_t n = 0;
	void *p = SDL_LoadFile(path.c_str(), &n);
	ok = p != nullptr;
	std::string s = p ? std::string(static_cast<const char *>(p), n) : std::string();
	SDL_free(p);
	return s;
}

bool said_before(const std::string &folder, Reason r, char sep)
{
	bool ok = false;
	const std::string text = load(join(folder, SAID_FILE, sep), ok);
	return ok && text.find(std::string("said = ") + name(r) + "\n") != std::string::npos;
}

// ---- bringing the user data folder's files over ----
bool relative(const std::string &p)
{
	if (p.empty() || p[0] == '~' || is_sep(p[0])) return false;
	return !(p.size() >= 2 && p[1] == ':' && ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')));
}

// settings.ini with each of `keys`' relative folders made absolute, from the folder it was relative to (`from`); the
// rest byte for byte (its line ends too)
std::string absolute_folders(const std::string &text, const std::vector<std::string> &keys, const std::string &from, char sep,
                             std::vector<std::string> &log)
{
	std::string out;
	size_t at = 0;
	while (at < text.size()) {
		const size_t nl = text.find('\n', at);
		const size_t end = nl == std::string::npos ? text.size() : nl;
		std::string body = text.substr(at, end - at);
		at = nl == std::string::npos ? text.size() : nl + 1;
		const bool cr = !body.empty() && body.back() == '\r';
		if (cr) body.pop_back();
		// (read as the games read it: " %63[a-z0-9_] = %1023[^\r\n]")
		size_t i = 0;
		while (i < body.size() && (body[i] == ' ' || body[i] == '\t')) i++;
		size_t k = i;
		while (k < body.size() && ((body[k] >= 'a' && body[k] <= 'z') || (body[k] >= '0' && body[k] <= '9') || body[k] == '_')) k++;
		const std::string key = body.substr(i, k - i);
		size_t e = k;
		while (e < body.size() && (body[e] == ' ' || body[e] == '\t')) e++;
		if (!key.empty() && e < body.size() && body[e] == '=' && std::find(keys.begin(), keys.end(), key) != keys.end()) {
			size_t v = e + 1;
			while (v < body.size() && (body[v] == ' ' || body[v] == '\t')) v++;
			std::string val = body.substr(v);
			while (!val.empty() && (val.back() == ' ' || val.back() == '\t')) val.pop_back();
			std::string bare = val;
			if (bare.size() >= 2 && (bare[0] == '"' || bare[0] == '\'') && bare.back() == bare[0]) bare = bare.substr(1, bare.size() - 2);
			if (relative(bare)) {
				const std::string now = join(from, bare, sep);
				log.push_back("  settings.ini's " + key + " = " + val + " was from the user data folder: now " + now);
				body = key + " = " + now;
			}
		}
		out += body;
		if (cr) out += '\r';
		if (nl != std::string::npos) out += '\n';
	}
	return out;
}

struct Item
{
	std::string rel, from, to, tmp;
	uint64_t size = 0;
	SDL_Time time = 0;
	bool settings = false;
	std::string text;   // (settings.ini's, as written)
};

// Another start's temporary files for `to` (<name>.copy-<its process>): a start that stopped midway left them. Only
// those a minute old (older_s 60) before the copy, so two copies of the game started at once don't take each other's;
// all of them once it's in place (one still copying then fails, safely: that start uses the user data folder)
void remove_others(const std::string &to, const std::string &mine, int older_s)
{
	const std::string dir = parent(to);
	if (dir.empty() || !is_dir(dir)) return;
	const char sep = to[dir.size()];
	const std::string base = to.substr(dir.size() + 1) + ".copy-";
	SDL_Time now = 0;
	SDL_GetCurrentTime(&now);
	for (const auto &[n, file] : entries(dir)) {
		const std::string p = dir + sep + n;
		if (!file || n.compare(0, base.size(), base) != 0 || p == mine) continue;
		SDL_PathInfo i;
		if (older_s > 0 && (!path_info(p, i) || now - i.modify_time < SDL_Time(SDL_SECONDS_TO_NS(older_s)))) continue;
		SDL_RemovePath(p.c_str());
	}
}

// One file to its temporary name, flushed to the disk (SDL_FlushIO: FlushFileBuffers, fdatasync); false: none left
bool copy_one(const Item &it, std::string &why)
{
	SDL_IOStream *out = SDL_IOFromFile(it.tmp.c_str(), "wb");
	if (!out) { why = "couldn't write " + it.tmp + ": " + SDL_GetError(); return false; }
	bool ok = true;
	if (it.settings) ok = SDL_WriteIO(out, it.text.data(), it.text.size()) == it.text.size();
	else if (SDL_IOStream *in = SDL_IOFromFile(it.from.c_str(), "rb")) {
		std::vector<char> buf(1 << 20);
		uint64_t total = 0;
		for (;;) {
			const size_t n = SDL_ReadIO(in, buf.data(), buf.size());
			if (n == 0) { ok = SDL_GetIOStatus(in) == SDL_IO_STATUS_EOF; break; }
			if (SDL_WriteIO(out, buf.data(), n) != n) { ok = false; break; }
			total += n;
		}
		SDL_CloseIO(in);
		ok = ok && total == it.size;
	} else {
		ok = false;
		why = "couldn't read " + it.from + ": " + SDL_GetError();
	}
	if (ok && !SDL_FlushIO(out)) ok = false;
	if (!SDL_CloseIO(out)) ok = false;
	if (!ok) {
		if (why.empty()) why = "couldn't copy " + it.from + " to " + it.tmp + ": " + SDL_GetError();
		SDL_RemovePath(it.tmp.c_str());
	}
	return ok;
}

// The first start in a portable folder: the user data folder's files brought over, all or none. program_default when
// done (or nothing to do), else no_room or copy_failed (nothing brought; why in the log)
Reason bring_over(const Game &g, const System &s, const std::string &program, const std::string &user, Choice &c,
                  std::vector<std::string> &log)
{
	const char sep = s.sep;
	if (exists(join(program, "settings.ini", sep))) return Reason::program_default;   // (in use already)
	if (!is_file(join(user, "settings.ini", sep))) return Reason::program_default;    // (nothing of a player's there)
	std::vector<Item> items;
	std::set<std::string> named, kept;
	auto add = [&](const std::string &rel) {
		if (rel.empty() || !named.insert(rel).second) return;
		Item it;
		it.rel = rel;
		it.from = join(user, rel, sep);
		it.to = join(program, rel, sep);
		if (!file_stat(it.from, it.size, it.time)) return;   // (not there)
		if (exists(it.to)) { kept.insert(rel); return; }    // (never over one that's there)
		it.tmp = it.to + ".copy-" + std::to_string(own_pid());
		it.settings = rel == "settings.ini";
		items.push_back(std::move(it));
	};
	add("settings.ini");
	for (const std::string &f : g.files) add(f);
	for (const std::string &d : g.folders)
		for (const auto &[n, file] : entries(join(user, d, sep)))
			if (file && n.find(".copy-") == std::string::npos && (n.size() < 4 || n.compare(n.size() - 4, 4, ".tmp") != 0)) add(d + "/" + n);
	uint64_t total = 0;
	for (const Item &it : items) total += it.size;
	const int64_t free = s.free_space ? s.free_space(program) : -1;
	if (free >= 0 && int64_t(total) + MARGIN > free) {
		log.push_back("  " + mb(total) + " to bring from " + user + " and " + mb(MARGIN) + " to spare, " + mb(uint64_t(free)) + " free beside the program");
		return Reason::no_room;
	}
	auto undo = [&] { for (const Item &it : items) SDL_RemovePath(it.tmp.c_str()); };
	auto failed = [&](const std::string &why) { log.push_back("  " + why); undo(); c.copied.clear(); return Reason::copy_failed; };
	for (Item &it : items) {
		if (!it.settings) continue;
		bool ok = false;
		it.text = load(it.from, ok);
		if (!ok || it.text.size() != it.size) return failed("couldn't read " + it.from);
		it.text = absolute_folders(it.text, g.path_keys, user, sep, log);
	}
	for (const Item &it : items) {
		const std::string dir = parent(it.to);
		if (!dir.empty() && !is_dir(dir) && !SDL_CreateDirectory(dir.c_str())) return failed("couldn't make " + dir + ": " + SDL_GetError());
		remove_others(it.to, it.tmp, 60);
		std::string why;
		if (!copy_one(it, why)) return failed(why);
	}
	if (s.after_copy) s.after_copy();
	// (each original as it was before its copy: another copy of the game may be running from that folder)
	for (const Item &it : items) {
		uint64_t size = 0, tmp_size = 0;
		SDL_Time time = 0, tmp_time = 0;
		if (!file_stat(it.from, size, time) || size != it.size || time != it.time) return failed(it.from + " changed while it was copied");
		if (!file_stat(it.tmp, tmp_size, tmp_time) || tmp_size != (it.settings ? it.text.size() : it.size)) return failed(it.tmp + " isn't whole");
	}
	// in place, settings.ini last: a start that stops before it finds no settings.ini and brings the rest again
	std::stable_partition(items.begin(), items.end(), [](const Item &it) { return !it.settings; });
	for (const Item &it : items) {
		if (exists(it.to)) {   // (another copy of the game, started with this one, brought it first)
			SDL_RemovePath(it.tmp.c_str());
			if (it.settings) { log.push_back("  another copy of the game brought them meanwhile"); c.copied.clear(); return Reason::program_default; }
			kept.insert(it.rel);
			continue;
		}
		if (!SDL_RenamePath(it.tmp.c_str(), it.to.c_str())) return failed("couldn't rename " + it.tmp + ": " + SDL_GetError());
		c.copied.push_back(it.rel);
	}
	for (const Item &it : items) remove_others(it.to, it.tmp, 0);
	std::string list;
	for (const std::string &r : c.copied) list += (list.empty() ? "" : ", ") + r;
	log.push_back("  brought from the user data folder " + user + " (" + mb(total) + ", its own left as they were): " + list);
	if (!kept.empty()) {
		std::string k;
		for (const std::string &r : kept) k += (k.empty() ? "" : ", ") + r;
		log.push_back("  kept the ones here already: " + k);
	}
	std::string left;
	std::set<std::string> tops;
	for (const std::string &r : named) tops.insert(r.substr(0, r.find('/')));
	for (const std::string &d : g.folders) tops.insert(d);
	for (const auto &[n, file] : entries(user))
		if (!tops.count(n) && n != SAID_FILE) left += (left.empty() ? "" : ", ") + n;
	if (!left.empty()) log.push_back("  left in the user data folder (not brought: the ROM copies, read there; a copy running's, logs, screenshots, others): " + left);
	return Reason::program_default;
}

// (the folder above the zip's roms: a download has none of these)
bool source_tree(const std::string &zip)
{
	const std::string top = parent(parent(zip)), in = top.empty() ? "" : top + "/";
	return is_file(in + "Makefile") && is_dir(in + "src/host");
}

const char *program_text(const System &s) { return s.os == OS::mac ? "the folder the app is in" : "the program's folder"; }

} // namespace

Choice choose(const Game &g, const System &s, bool dev_ok)
{
	Choice c;
	const std::string var = g.data_env ? s.env(g.data_env) : std::string();
	const std::string program = trimmed(s.program);
	const bool by_default = s.os == OS::windows || s.os == OS::mac;
	// (Android: the app's own folder, as ever; SDL takes a relative path there as the app's storage's, so "./roms" would
	// be its own data folder's)
	const Marker m = s.os == OS::android ? Marker() : find_marker(s.program);
	// the user data folder: SDL_GetPrefPath's (which makes it), or the one the system's variable names (tests)
	auto user_folder = [&]() -> std::string {
		const std::string v = g.system_env ? s.env(g.system_env) : std::string();
		if (v.empty()) return trimmed(s.pref ? s.pref(g.app) : std::string());
		if (!is_dir(v)) SDL_CreateDirectory(v.c_str());
		return trimmed(v);
	};
	auto pref = [&]() -> std::string {
		if (c.user.empty()) c.user = user_folder();
		return c.user.empty() ? "." : c.user;
	};
	if (s.os == OS::android) c.why = Reason::user_default;
	else if (m.kind != Reason::user_default) c.why = m.kind, c.marker = m.said;
	else if (!by_default && !s.here.empty() && is_dir(join(s.here, "roms", s.sep))) c.why = Reason::roms_beside;
	else if (dev_ok && g.dev_zip && is_file(g.dev_zip) && source_tree(g.dev_zip)) c.why = Reason::dev_zip;
	else if (by_default && !program.empty()) c.why = Reason::program_default;
	else c.why = Reason::user_default;
	// the variable (tests): the folder it names, nothing looked up, made or brought
	if (!var.empty()) {
		c.folder = trimmed(var);
		if (c.why != Reason::dev_zip) c.why = Reason::env;
		c.log.push_back("data folder: " + c.folder + " (" + g.data_env + (m.said.empty() ? std::string() : ", " + m.said + " not used") + ")");
		return c;
	}
	switch (c.why) {
	case Reason::portable_marker:
		c.folder = program;
		c.log.push_back("portable (" + m.said + "): everything in " + c.folder);
		return c;
	case Reason::userdata_marker:
		c.folder = pref();
		c.log.push_back("data folder: " + c.folder + ", the user data folder (" + m.said + ")");
		return c;
	case Reason::roms_beside:
		c.folder = trimmed(s.here);
		if (g.keep_zips) c.keep = c.user = user_folder();
		c.log.push_back("data folder: " + c.folder + ", the program's (a roms folder beside it)" + (c.keep.empty() ? "" : "; a copy of the zips kept in " + c.keep));
		return c;
	case Reason::dev_zip:
		return c;
	case Reason::user_default:
		c.folder = pref();
		c.log.push_back("data folder: " + c.folder + ", the user data folder");
		return c;
	default:
		break;
	}
	// Windows, Mac: the program's folder, unless it can't be
	std::string why;
	if (g.dev_data && !program.empty()) {   // (a player's folder of before, taken for the source tree's: kept)
		const std::string was = join(program, g.dev_data, s.sep);
		uint64_t size = 0;
		SDL_Time then = 0, now = 0;
		const bool there = file_stat(join(was, "settings.ini", s.sep), size, then);
		const bool newer = !file_stat(join(program, "settings.ini", s.sep), size, now) || then > now;
		if (there && newer && (!s.writable || s.writable(was, why))) {
			c.folder = was;
			c.old_roms = parent(was);
			c.log.push_back("data folder: " + c.folder + ", an earlier version's, kept; the zips read in " + c.old_roms);
			return c;
		}
		why.clear();
	}
	std::vector<std::string> more;
	Reason r = Reason::program_default;
	if (s.os == OS::mac && program.find("/AppTranslocation/") != std::string::npos)
		r = Reason::hidden_copy, why = "macOS runs this app from a hidden copy (App Translocation) until it's moved with the Finder";
	else if (const std::string sys = system_folder(program, s); !sys.empty())
		r = Reason::system_folder, why = "it's in a system folder (" + sys + ")";
	else if (s.max_folder && program.size() > s.max_folder)
		r = Reason::not_writable, why = "its path is too long for Windows (" + std::to_string(program.size()) + " bytes, over " + std::to_string(s.max_folder) + ")";
	else if (!s.utf8_names && !ascii(program))
		r = Reason::not_writable, why = "its name has characters this Windows can't open (no UTF-8 code page)";
	else if (s.writable && !s.writable(program, why))
		r = Reason::not_writable;
	if (r == Reason::program_default) {
		const std::string user = user_folder();   // (made, if it wasn't: taken away below if empty)
		c.user = user;
		if (!user.empty()) {
			r = bring_over(g, s, program, user, c, more);
			if (r == Reason::no_room) why = "there isn't room beside the program to bring the user data folder's files";
			else if (r == Reason::copy_failed) why = "the user data folder's files couldn't be brought beside the program (the next start tries again)";
			else if (c.copied.empty()) SDL_RemovePath(user.c_str());   // (an empty folder only: none made for nothing)
		}
	}
	if (r == Reason::program_default) {
		c.folder = program;
		c.note = !c.copied.empty();
		c.log.push_back("data folder: " + c.folder + ", " + program_text(s) + " (the default: a userdata.txt beside it keeps everything in the user data folder instead)");
	} else {
		c.why = r;
		c.folder = pref();
		c.note = !said_before(c.folder, r, s.sep);
		c.log.push_back("data folder: " + c.folder + ", the user data folder: " + program_text(s) + " (" + program + ") can't be used: " + why);
	}
	c.log.insert(c.log.end(), more.begin(), more.end());
	// (an earlier version's ROM copy read where it is, never copied: its zips are large, and it's the player's own)
	if (r == Reason::program_default && !c.user.empty() && is_dir(join(c.user, "roms", s.sep))) {
		c.old_roms = join(c.user, "roms", s.sep);
		c.log.push_back("  the user data folder's roms looked in too (read there) when this folder's has no set: " + c.old_roms);
	}
	return c;
}

void noted(const Choice &c)
{
	if (!c.fallback() || c.folder.empty()) return;
	const std::string text = std::string("# Where the game keeps its data: the note on screen about it, said once (remove this file to see it again)\nsaid = ") + name(c.why) + "\n";
	const char sep = c.folder.find('\\') != std::string::npos ? '\\' : '/';
	if (SDL_IOStream *f = SDL_IOFromFile(join(c.folder, SAID_FILE, sep).c_str(), "wb")) {
		SDL_WriteIO(f, text.data(), text.size());
		SDL_CloseIO(f);
	}
}

namespace {
bool probe(const std::string &folder, char sep, std::string &why)
{
	// (with fopen, as the game writes: a name Windows can't open without the UTF-8 code page fails here too)
	const std::string f = join(folder, ".write-test-" + std::to_string(own_pid()) + ".tmp", sep);
	FILE *fp = fopen(f.c_str(), "wb");
	if (!fp) { why = std::string("a test file couldn't be made there (") + strerror(errno) + ")"; return false; }
	const bool wrote = fputs("ok\n", fp) >= 0 && fflush(fp) == 0;
	const bool closed = fclose(fp) == 0;
	const bool gone = remove(f.c_str()) == 0;
	if (!wrote || !closed) { why = "a test file couldn't be written there"; return false; }
	if (!gone) { why = "a test file couldn't be removed there"; return false; }
	return true;
}

int64_t free_bytes(const std::string &folder)
{
	std::error_code ec;
	const std::filesystem::space_info sp = std::filesystem::space(std::filesystem::path(std::u8string(folder.begin(), folder.end())), ec);
	return ec ? -1 : int64_t(sp.available);
}
} // namespace

System real_system()
{
	System s;
#if defined(SDL_PLATFORM_WINDOWS)
	s.os = OS::windows;
	s.sep = '\\';
#elif defined(SDL_PLATFORM_MACOS)
	s.os = OS::mac;
#elif defined(SDL_PLATFORM_ANDROID)
	s.os = OS::android;
#endif
	if (const char *o = getenv("VF_DATA_OS"); o && *o) {   // (tests: another system's rules, this one's files)
		if (!strcmp(o, "windows")) s.os = OS::windows;
		else if (!strcmp(o, "mac")) s.os = OS::mac;
		else if (!strcmp(o, "other")) s.os = OS::other;
	}
	const char *base = SDL_GetBasePath();
	s.here = base ? base : "";
	s.program = s.here;
	const std::string in_app = ".app/Contents/Resources/";   // (a Mac app's: the folder the .app is in)
	if (s.program.size() > in_app.size() && s.program.compare(s.program.size() - in_app.size(), in_app.size(), in_app) == 0) {
		s.program.resize(s.program.size() - in_app.size());
		s.program.resize(s.program.find_last_of('/') + 1);
	}
	s.env = [](const char *n) { const char *v = getenv(n); return std::string(v ? v : ""); };
	s.pref = [](const char *app) {
		char *p = SDL_GetPrefPath(nullptr, app);
		std::string r = p ? p : "";
		SDL_free(p);
		return r;
	};
	const char sep = s.sep;
	s.writable = [sep](const std::string &folder, std::string &why) { return probe(folder, sep, why); };
	s.free_space = free_bytes;
	if (s.os == OS::windows) {
		for (const char *v : { "ProgramFiles", "ProgramFiles(x86)", "ProgramW6432", "SystemRoot", "windir", "ProgramData", "TEMP", "TMP" })
			if (const char *e = getenv(v); e && *e) s.system_roots.push_back(e);
		s.max_folder = 200;   // (MAX_PATH, 260, less the longest name the games write under it, about 50, and a margin)
#ifdef _WIN32
		s.utf8_names = GetACP() == CP_UTF8;
#endif
	} else if (s.os == OS::mac) {
		s.system_roots = { "/System", "/Library", "/usr", "/bin", "/sbin", "/private", "/var", "/tmp", "/etc", "/cores" };
		if (const char *t = getenv("TMPDIR"); t && *t) s.system_roots.push_back(t);
		s.system_exact = { "/", "/Applications", "/Users" };
		if (const char *h = getenv("HOME"); h && *h) s.system_exact.push_back(std::string(h) + "/Applications");
	}
	return s;
}

Choice choose(const Game &g, bool dev_ok) { return choose(g, real_system(), dev_ok); }

} // namespace data_folder
