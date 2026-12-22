// log.txt written by a thread of its own on Windows (VF4's log_off_thread; the same file in VF1, VF2 and VF3). The C
// library there writes stderr a character at a time, each a write to the drive by whichever thread says something, the
// game's own among them, so a drive that kept one waiting held the picture and the sound up. What's said goes to a pipe in
// memory now, and this thread writes it to the file. Elsewhere it does nothing.
#pragma once
#ifdef _WIN32
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <chrono>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <string>

// A line said in one write, not one a character: MinGW's fprintf comes here (tools/win/build.sh's
// --wrap=__mingw_vfprintf; without that flag nothing calls it). It matters more with the thread than without: a character
// at a time into the pipe, a line took 9 ms under Wine.
extern "C" __attribute__((used)) inline int __wrap___mingw_vfprintf(FILE *f, const char *format, va_list a)
{
	char b[1024];
	va_list again;
	va_copy(again, a);
	const int n = vsnprintf(b, sizeof b, format, a);
	if (n > 0 && size_t(n) < sizeof b) fwrite(b, 1, size_t(n), f);
	else if (n > 0) {
		std::string s(size_t(n) + 1, '\0');
		vsnprintf(s.data(), s.size(), format, again);
		fwrite(s.data(), 1, size_t(n), f);
	}
	va_end(again);
	return n;
}
#endif

namespace log_thread {
#ifdef _WIN32
inline int file = -1;                                 // (the log's own file: the thread's)
inline HANDLE pipe_end = nullptr, told = nullptr;     // (the end it reads; set as it comes to a mark)
inline volatile LONG asked = 0, seen = 0;             // (marks put in, and come to)
inline LPTOP_LEVEL_EXCEPTION_FILTER before = nullptr;
constexpr char MARK = '\x01';

inline DWORD WINAPI pump(void *)
{
	static char in[65536], out[65536];
	const char *const slow = getenv("VF_TEST_SLOW_LOG_MS");   // (tests: a drive that takes so long for each write)
	int said = 0;
	for (DWORD got = 0; ReadFile(pipe_end, in, sizeof in, &got, nullptr);) {
		unsigned n = 0;
		LONG marks = 0;
		for (DWORD i = 0; i < got; i++) if (in[i] == MARK) marks++; else out[n++] = in[i];
		if (n) {
			const auto t0 = std::chrono::steady_clock::now();
			if (slow) Sleep(DWORD(atoi(slow)));
			_write(file, out, n);
			const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
			if (ms >= 15 && out[n - 1] == '\n' && said < 50) {   // (each was the game's own wait before)
				said++;
				char b[96];
				_write(file, b, unsigned(snprintf(b, sizeof b, "log: the drive took %.0f ms to write the lines above (the game didn't wait)\n", ms)));
			}
		}
		if (marks) { InterlockedExchangeAdd(&seen, marks); SetEvent(told); }
	}
	return 0;
}
// All that's been said is in the file, or 2 s have gone: before the program ends, a crash too
inline void drain()
{
	if (!pipe_end) return;
	const LONG mine = InterlockedIncrement(&asked);
	if (_write(_fileno(stderr), &MARK, 1) != 1) { InterlockedIncrement(&seen); return; }
	for (const ULONGLONG end = GetTickCount64() + 2000; seen - mine < 0 && GetTickCount64() < end;) {
		ResetEvent(told);
		if (seen - mine < 0) WaitForSingleObject(told, 50);
	}
}
inline LONG WINAPI on_crash(EXCEPTION_POINTERS *e) { drain(); return before ? before(e) : EXCEPTION_CONTINUE_SEARCH; }

// Called once, with stderr on the log's file already. Anything failing: the log's written as before.
inline void start()
{
	const int f = _dup(_fileno(stderr));
	if (f < 0) return;
	int ends[2];
	if (_pipe(ends, 1 << 20, _O_BINARY | _O_NOINHERIT) != 0) { _close(f); return; }
	file = f;
	pipe_end = reinterpret_cast<HANDLE>(_get_osfhandle(ends[0]));
	told = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	HANDLE t = told ? CreateThread(nullptr, 0, pump, nullptr, CREATE_SUSPENDED, nullptr) : nullptr;
	if (!t || _dup2(ends[1], _fileno(stderr)) != 0) {
		if (t) { TerminateThread(t, 0); CloseHandle(t); }   // (never begun)
		pipe_end = nullptr;
		_close(ends[0]); _close(ends[1]); _close(f);
		return;
	}
	_close(ends[1]);
	_setmode(f, _O_TEXT);   // (its line ends as Windows' own, as before)
	ResumeThread(t);
	CloseHandle(t);
	atexit(drain);
	before = SetUnhandledExceptionFilter(on_crash);
	signal(SIGABRT, [](int) { drain(); });   // (std::terminate's and abort's; it ends the program after this)
}
#else
inline void start() {}
#endif
} // namespace log_thread
