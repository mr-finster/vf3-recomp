// shadertest: the CRT colours shader's DXIL takes what SDL's GPU renderer's vertex shader gives on Direct3D 12, by
// name: TEXCOORD0 (the colour) at register 0, TEXCOORD1 (the texture coordinate) at 1 (src/host/crt_colours.h). With
// COLOR0 the picture was black on Direct3D 12 with CRT colours, brightness or gamma on (18 Dec, as VF4's 1757b3a).
#include "../src/host/crt_colours.h"
#include <string>

static std::string inputs(const uint8_t *b, size_t n)   // (a DXBC container's ISG1 part: each input as NAMEindex@register)
{
	auto u32 = [&](size_t o) { return o + 4 <= n ? uint32_t(b[o] | b[o + 1] << 8 | b[o + 2] << 16 | uint32_t(b[o + 3]) << 24) : 0u; };
	if (n < 32 || std::string((const char *)b, 4) != "DXBC") return "not DXBC";
	std::string out;
	for (uint32_t k = 0, parts = u32(28); k < parts; k++) {
		const size_t o = u32(32 + 4 * k);
		if (o + 8 > n || std::string((const char *)b + o, 4) != "ISG1") continue;
		const size_t d = o + 8;
		for (uint32_t e = 0, cnt = u32(d); e < cnt; e++) {
			const size_t el = d + 8 + 32 * e, name = d + u32(el + 4);
			if (el + 32 > n || name >= n) return "bad ISG1";
			out += (out.empty() ? "" : " ") + std::string((const char *)b + name) + std::to_string(u32(el + 8)) + "@" + std::to_string(u32(el + 20));
		}
	}
	return out;
}

int main()
{
	const std::string got = inputs(crt::crt_colour_dxil, sizeof(crt::crt_colour_dxil)), want = "TEXCOORD0@0 TEXCOORD1@1";
	std::printf("%s the CRT colours shader's DXIL inputs, as SDL's GPU renderer's vertex shader names them (%s)\n", got == want ? "ok  " : "FAIL", got.c_str());
	if (got != want) { std::printf("shadertest: 1 failed\n"); return 1; }
	std::printf("shadertest: all passed\n");
	return 0;
}
