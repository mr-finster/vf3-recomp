// log_thread.h on Windows (built by hand with MinGW and -Wl,--wrap=__mingw_vfprintf, run under Wine or Windows): "logthreadtest FILE HOW [direct]" says 600
// lines from three threads, then ends HOW: end, crash (a bad address), abort, throw. Every line should be in FILE.
#include "../src/host/log_thread.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <thread>
#include <vector>
int main(int c, char **v)
{
	if (c < 3 || !freopen(v[1], "w", stderr)) return 2;
	setvbuf(stderr, nullptr, _IONBF, 0);
	if (c < 4) log_thread::start();
	std::vector<double> took[3];
	std::vector<std::thread> ts;
	for (int t = 0; t < 3; t++) ts.emplace_back([&took, t] {
		for (int i = 0; i < 200; i++) {
			const auto t0 = std::chrono::steady_clock::now();
			fprintf(stderr, "thread %d line %03d, as long as the lines the games say while they're being played\n", t, i);
			const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
			took[t].push_back(ms);
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
	});
	for (auto &t : ts) t.join();
	for (int t = 1; t < 3; t++) took[0].insert(took[0].end(), took[t].begin(), took[t].end());
	std::sort(took[0].begin(), took[0].end());
	printf("a line took %.3f ms (the middle one), 1 in 100 over %.2f, the longest %.2f\n", took[0][300], took[0][594], took[0][599]); fflush(stdout);
	fprintf(stderr, "a long one: %s.\n", std::string(5000, 'x').c_str());
	fprintf(stderr, "the last line\n");
	volatile uintptr_t bad = 8;
	if (!strcmp(v[2], "crash")) *reinterpret_cast<volatile int *>(bad) = 1;
	if (!strcmp(v[2], "abort")) abort();
	if (!strcmp(v[2], "throw")) throw std::runtime_error("thrown");
}
