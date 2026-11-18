// crttest: CRT colours, brightness and gamma (src/host/crt_colours.h) on the renderer SDL picks or SDL_RENDER_DRIVER
// names (gpu, opengl, opengles2), checked pixel by pixel against the same arithmetic on the CPU. A picture of every
// level of red and many of green and blue goes through each preset and some brightness and gamma settings:
//   1:1 into the window (as VF3's and VF4's picture: the window's size, drawn whole),
//   letterboxed and scaled 2x by SDL's logical presentation (as VF1's and VF2's), bars each side,
//   and from a BGRA texture (SDL's GL ES renderer keeps those with red and blue swapped).
// Its top-left corner is marked, so a picture upside down fails too. Exit 0: every pixel within 2 of the CPU's (4 on
// GL ES: Mesa's llvmpipe works out pow a little less precisely there, 3 out at most, where a preset's matrix all but
// cancels, a dark red beside a bright green).
//   SDL_VIDEO_DRIVER=offscreen SDL_RENDER_DRIVER=opengles2 build/bin/crttest
#include "../src/host/crt_colours.h"
#include <SDL3/SDL.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

static double from_srgb(double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }
static double to_srgb(double c) { return c <= 0.0031308 ? c * 12.92 : 1.055 * std::pow(c, 1 / 2.4) - 0.055; }
static double sat(double c) { return c < 0 ? 0 : c > 1 ? 1 : c; }

// The colours as the shader works them out (crt::Colours::draw's uniforms, FS_COLOUR's arithmetic)
static void expect(const uint8_t in[3], int preset_i, int bright, int gamma, uint8_t out[3])
{
	if (preset_i <= 0 && bright == 100 && gamma == 100) { out[0] = in[0], out[1] = in[1], out[2] = in[2]; return; }
	const crt::preset &p = crt::PRESETS[preset_i];
	const double k = std::pow(bright / 100.0, 2.2), gm = gamma / 100.0;
	double g = p.gamma;
	if (gamma != 100) g = (g > 0 ? g : 2.2) / gm;
	double c[3];
	for (int i = 0; i < 3; i++) c[i] = g > 0 ? std::pow(in[i] / 255.0, g) : from_srgb(in[i] / 255.0);
	for (int r = 0; r < 3; r++) {
		const double v = sat(k * (p.m[r * 3] * c[0] + p.m[r * 3 + 1] * c[1] + p.m[r * 3 + 2] * c[2]));
		out[r] = (uint8_t)std::lround(to_srgb(v) * 255);
	}
}

// The test picture, w x h: x the red level and y the green, blue in eight bands across; the top-left 8x8 white, the
// bottom-left 8x8 black (upside down: the white at the bottom)
static void pixel(int x, int y, int w, int h, uint8_t q[4])
{
	q[0] = (uint8_t)(x & 255), q[1] = (uint8_t)(y * 255 / (h - 1)), q[2] = (uint8_t)(((x / 32) & 7) * 255 / 7), q[3] = 255;
	if (x < 8 && y < 8) q[0] = q[1] = q[2] = 255;
	if (x < 8 && y >= h - 8) q[0] = q[1] = q[2] = 0;
	(void)w;
}

int main()
{
	if (!SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); return 2; }
	const int W = 256, H = 192, BX = 32, BY = 16;   // the letterboxed picture, and its bars (each side, at 2x)
	const int WW = 2 * W + 2 * BX, WH = 2 * H + 2 * BY;
	SDL_Window *win = SDL_CreateWindow("crttest", WW, WH, SDL_WINDOW_HIDDEN);
	SDL_Renderer *ren = win ? SDL_CreateRenderer(win, getenv("SDL_RENDER_DRIVER")) : nullptr;
	if (!ren) { fprintf(stderr, "no renderer: %s\n", SDL_GetError()); return 2; }
	int ow = 0, oh = 0;
	SDL_GetCurrentRenderOutputSize(ren, &ow, &oh);
	printf("renderer %s, window %dx%d pixels\n", SDL_GetRendererName(ren), ow, oh);
	if (ow != WW || oh != WH) { fprintf(stderr, "the window isn't %dx%d pixels (a high-density display?)\n", WW, WH); return 2; }

	auto make = [&](SDL_PixelFormat fmt, int w, int h, int scale) {   // (each of the picture's pixels scale x scale)
		std::vector<uint8_t> px((size_t)w * h * 4);
		for (int y = 0; y < h; y++)
			for (int x = 0; x < w; x++) {
				uint8_t *q = &px[((size_t)y * w + x) * 4];
				pixel(x / scale, y / scale, w / scale, h / scale, q);
				if (fmt == SDL_PIXELFORMAT_BGRA32) std::swap(q[0], q[2]);
			}
		SDL_Texture *t = SDL_CreateTexture(ren, fmt, SDL_TEXTUREACCESS_STATIC, w, h);
		SDL_UpdateTexture(t, nullptr, px.data(), w * 4);
		SDL_SetTextureScaleMode(t, SDL_SCALEMODE_NEAREST);
		SDL_SetTextureBlendMode(t, SDL_BLENDMODE_NONE);
		return t;
	};

	crt::Colours colours;
	struct Case { const char *name; int preset, bright, gamma; };
	const Case settings[] = { { "off", 0, 100, 100 }, { "Sega arcade", 1, 100, 100 }, { "PVM", 2, 100, 100 },
		{ "NTSC J", 3, 100, 100 }, { "NTSC US", 4, 100, 100 }, { "PAL", 5, 100, 100 }, { "brightness 150", 0, 150, 100 },
		{ "brightness 50", 0, 50, 100 }, { "gamma 200", 0, 100, 200 }, { "gamma 50", 0, 100, 50 },
		{ "Sega arcade, brightness 120, gamma 80", 1, 120, 80 } };
	struct Way { const char *name; SDL_PixelFormat fmt; bool letterbox; };
	const Way ways[] = { { "1:1", SDL_PIXELFORMAT_RGBA32, false }, { "letterboxed 2x", SDL_PIXELFORMAT_RGBA32, true },
		{ "BGRA, 1:1", SDL_PIXELFORMAT_BGRA32, false } };
	const uint8_t BG[3] = { 1, 2, 3 };   // (the clear: what the bars keep)
	const int within = SDL_strcmp(SDL_GetRendererName(ren), "opengles2") == 0 ? 4 : 2;
	int bad = 0;
	for (const Way &way : ways) {
		SDL_Texture *t = way.letterbox ? make(way.fmt, W, H, 1) : make(way.fmt, ow, oh, 2);
		for (const Case &cs : settings) {
			if (way.letterbox) SDL_SetRenderLogicalPresentation(ren, W, H, SDL_LOGICAL_PRESENTATION_INTEGER_SCALE);
			SDL_SetRenderDrawColor(ren, BG[0], BG[1], BG[2], 255);
			SDL_RenderClear(ren);
			const bool through = colours.draw(ren, t, nullptr, cs.preset, cs.bright, cs.gamma);
			if (way.letterbox) SDL_SetRenderLogicalPresentation(ren, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
			SDL_Surface *s = SDL_RenderReadPixels(ren, nullptr);
			SDL_Surface *r = s ? SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGBA32) : nullptr;
			if (!r) { fprintf(stderr, "read back: %s\n", SDL_GetError()); return 2; }
			int worst = 0, wx = 0, wy = 0;
			uint8_t wgot[3] = {}, wwant[3] = {};
			for (int y = 0; y < oh; y++)
				for (int x = 0; x < ow; x++) {
					const uint8_t *got = (const uint8_t *)r->pixels + (size_t)y * r->pitch + x * 4;
					uint8_t want[3], q[4];
					if (way.letterbox) {
						const int px = x - BX, py = y - BY;
						if (px < 0 || py < 0 || px >= 2 * W || py >= 2 * H) { want[0] = BG[0], want[1] = BG[1], want[2] = BG[2]; }
						else { pixel(px / 2, py / 2, W, H, q); expect(q, cs.preset, cs.bright, cs.gamma, want); }
					} else { pixel(x / 2, y / 2, ow / 2, oh / 2, q); expect(q, cs.preset, cs.bright, cs.gamma, want); }
					for (int c = 0; c < 3; c++) {
						const int d = std::abs(got[c] - want[c]);
						if (d > worst) {
							worst = d, wx = x, wy = y;
							for (int k = 0; k < 3; k++) wgot[k] = got[k], wwant[k] = want[k];
						}
					}
				}
			static bool saved = false;
			if (getenv("CRTTEST_BMP") && worst > within && !saved) {   // (the first picture that's wrong, to look at)
				SDL_SaveBMP(r, getenv("CRTTEST_BMP"));
				saved = true;
			}
			const bool ok = worst <= within && (through || (cs.preset == 0 && cs.bright == 100 && cs.gamma == 100));
			printf("%-15s %-38s %s  worst %d (at %d,%d", way.name, cs.name, ok ? "ok  " : "BAD ", worst, wx, wy);
			if (worst) printf(": %d,%d,%d for %d,%d,%d", wgot[0], wgot[1], wgot[2], wwant[0], wwant[1], wwant[2]);
			printf(")%s\n", through ? "" : ", drawn plainly");
			bad += !ok;
			SDL_DestroySurface(r);
			SDL_DestroySurface(s);
			SDL_RenderPresent(ren);
		}
		SDL_DestroyTexture(t);
	}
	colours.release();
	SDL_DestroyRenderer(ren);
	SDL_DestroyWindow(win);
	SDL_Quit();
	printf("%s\n", bad ? "FAILED" : "all ok");
	return bad ? 1 : 0;
}
