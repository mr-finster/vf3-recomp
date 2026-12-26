// The graphics driver giving up in play ("device lost": a driver crash or reset, vf3-recomp#62), the same file in VF1,
// VF2 and VF3. SDL's gpu renderer goes on with the dead device, says nothing (its SDL_EVENT_RENDER_DEVICE_LOST never
// comes) and its next present may wait for a picture for good: the game stood still till it was ended by hand, nothing
// saved. So: seen in SDL's error as soon as anything says it, no present after that, everything saved, and the game
// starts again by itself: on Windows on the other driver (Direct3D 12 for Vulkan, Vulkan for Direct3D 12) that once, or
// for good for this build where a driver's been lost twice; a second loss in a row (or both drivers' two), on the CPU's
// 3D and SDL's usual renderer. Kept in gpu-lost.txt in the data folder: the build, the losses in a row, the drivers.
#pragma once
#include <SDL3/SDL.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace gpu_lost {
inline std::atomic<bool> lost { false };
inline std::string by;                     // the driver of the device that said so, where its own code knows it ("": the window's)
inline std::string avoided;                // the driver the start before this one passed over that once ("": none)
inline std::string path, build, drivers;   // (drivers: each loss's under this build, " vulkan direct3d12": the last is the newest)
inline int row = 0;                        // losses in a row before this start (0: an ordinary start)

// Does an error say so? Vulkan's by its name; Direct3D 12's by its code (the words are the system's own language):
// removed, hung, reset, the driver's own error
inline bool says(const char *e)
{
	if (!e || !*e) return false;
	for (const char *w : { "VK_ERROR_DEVICE_LOST", "887A0005", "887A0006", "887A0007", "887A0020", "887a0005", "887a0006", "887a0007", "887a0020" })
		if (strstr(e, w)) return true;
	return false;
}
// Looked at wherever the GPU says no, on the thread it said it to (SDL's errors are each thread's own)
inline bool check(const char *e = SDL_GetError(), SDL_GPUDevice *on = nullptr)
{
	if (!lost && says(e)) {
		if (const char *d = on ? SDL_GetGPUDeviceDriver(on) : nullptr) by = d;
		lost = true;
		fprintf(stderr, "the graphics driver stopped working (%s)\n", e);
	}
	return lost;
}
// At the start, the device that said so gone and another one in its place: nothing's lost
inline void fresh() { lost = false; by.clear(); SDL_ClearError(); }
inline int times(const std::string &d)
{
	int n = 0;
	for (size_t at = 0; (at = (drivers + " ").find(" " + d + " ", at)) != std::string::npos; at++) n++;
	return n;
}
inline void write(int in_a_row, const std::string &passed_over = "")
{
	if (path.empty()) return;
	if (!in_a_row && drivers.empty()) { SDL_RemovePath(path.c_str()); return; }
	const std::string s = build + "\n" + std::to_string(in_a_row) + (passed_over.empty() ? "" : " " + passed_over) + "\n" + drivers + "\n";
	SDL_SaveFile(path.c_str(), s.data(), s.size());
}
// Windows: this start passes the driver over
inline bool avoid(const char *d)
{
#ifdef _WIN32
	if (times("vulkan") >= 2 && times("direct3d12") >= 2) return false;   // (both: use_cpu)
	const size_t at = drivers.rfind(' ');
	return times(d) >= 2 || (row == 1 && at != std::string::npos && drivers.substr(at + 1) == d);
#else
	(void)d;
	return false;
#endif
}
// At a start, before the renderer: what the last run left
inline void begin(const std::string &data, const char *this_build)
{
	path = data + "/gpu-lost.txt"; build = this_build; drivers.clear(); avoided.clear(); row = 0;
	size_t n = 0;
	void *d = SDL_GetPathInfo(path.c_str(), nullptr) ? SDL_LoadFile(path.c_str(), &n) : nullptr;
	if (!d) return;
	const std::string s(static_cast<const char *>(d), n);
	SDL_free(d);
	const size_t a = s.find('\n'), b = a == std::string::npos ? a : s.find('\n', a + 1);
	if (b == std::string::npos) { write(0); return; }
	row = SDL_clamp(atoi(s.c_str() + a + 1), 0, 9);
	if (s.substr(0, a) == build) { drivers = s.substr(b + 1); while (!drivers.empty() && drivers.back() == '\n') drivers.pop_back(); }
	if (row) fprintf(stderr, "the graphics driver stopped working in the last run, %d in a row; lost by this build:%s\n", row, drivers.empty() ? " (another build)" : drivers.c_str());
	if (const size_t sp = s.find(' ', a + 1); s.substr(0, a) == build && sp < b) avoided = s.substr(sp + 1, b - sp - 1);
	// (the next start's an ordinary one, whatever becomes of this; it's told which driver this one passed over, so that
	// this one closing as it starts is put down to the driver it was on)
	write(0, row == 1 && avoid("vulkan") ? "vulkan" : row == 1 && avoid("direct3d12") ? "direct3d12" : "");
}
inline bool no_driver() { return times("vulkan") >= 2 && times("direct3d12") >= 2; }   // (none left for this build, till one's chosen by hand)
inline bool use_cpu() { return row >= 2 || no_driver(); }
// Started again by itself (not for ever, with a GPU that dies whatever draws on it: 3 starts in a row)
inline int in_a_row() { return (SDL_GetTicks() > 600000 ? 0 : row) + 1; }   // (this one too; ten minutes' play before it: a new row)
inline bool again() { return in_a_row() <= 3; }
// (Display's 3D renderer or Graphics driver chosen by hand: every driver as new)
inline void forget() { drivers.clear(); avoided.clear(); row = 0; write(0); }
// As it closes: kept for the next start
inline void note(SDL_Renderer *ren)
{
	SDL_GPUDevice *gd = ren ? SDL_GetGPURendererDevice(ren) : nullptr;
	const char *d = !by.empty() ? by.c_str() : gd ? SDL_GetGPUDeviceDriver(gd) : nullptr;
	drivers += std::string(" ") + (d ? d : "?");
	write(in_a_row());
}
// The process ended at once (Windows: the new one's started): SDL's own clearing up would wait on the dead device
[[noreturn]] inline void leave()
{
	fflush(nullptr);
#ifdef _WIN32
	TerminateProcess(GetCurrentProcess(), 0);
	for (;;) Sleep(1000);
#else
	_exit(0);
#endif
}
}
