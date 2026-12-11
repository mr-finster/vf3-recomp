// previewgpu: Game > Customize's preview drawn on the GPU as the game's window draws it (look_preview's set_gpu, the
// scene through R3dGpu, the backdrop enlarged under it) against the same moment drawn by the preview's own CPU 3D:
// the two pictures and how far apart they are. Not for a release.
//   previewgpu <vf3.zip> OUTDIR [fighter] [stage] [W] [H] [aa] [u0 v0 u1 v1] [distance]
#include "../src/gpu/r3d_gpu.h"
#include "../src/host/look_preview.h"
#include "../src/host/png.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

int main(int argc, char **argv)
{
	if (argc < 3) { fprintf(stderr, "usage: previewgpu <vf3.zip> OUTDIR [fighter] [stage] [W] [H] [aa] [u0 v0 u1 v1] [distance]\n"); return 2; }
	const m3::Profile *prof = getenv("VF3_SET") ? m3::find_profile(getenv("VF3_SET")) : &m3::VF3_REV_D;
	const std::string out = argv[2];
	auto num = [&](int i, double d) { return argc > i ? atof(argv[i]) : d; };
	const int f = int(num(3, 0)), stage = int(num(4, 1)), w = int(num(5, 1440)), h = int(num(6, 900)), aa = int(num(7, 1));
	const float u0 = float(num(8, 0)), v0 = float(num(9, 0.083)), u1 = float(num(10, 1)), v1 = float(num(11, 0.917)), dist = float(num(12, 3.6));
	fighter_look::Look l;
	look_preview pv(prof, argv[1]);
	if (!pv.ok()) { fprintf(stderr, "previewgpu: not the program known\n"); return 1; }
	pv.set_stage(stage);
	pv.across(0.5f, 0);
	pv.shape(float(w) / float(h));
	pv.camera(look_preview::YAW, dist, 0);
	pv.set_view(w, h, aa, u0, v0, u1, v1);
	if (!pv.start(f, l)) { fprintf(stderr, "previewgpu: start failed\n"); return 1; }
	std::vector<uint32_t> cpu(pv.picture());   // (0x00RRGGBB)
	pv.set_gpu(true);
	if (!pv.show(f, l).ok) { fprintf(stderr, "previewgpu: the second show failed\n"); return 1; }
	look_preview::GpuView &g = pv.gpu_view();
	if (!SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "previewgpu: SDL: %s\n", SDL_GetError()); return 1; }
	SDL_GPUDevice *dev = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_MSL, true, nullptr);
	if (!dev) { fprintf(stderr, "previewgpu: no GPU device: %s\n", SDL_GetError()); return 1; }
	std::vector<uint32_t> gp;
	{
		R3dGpu gpu;
		if (!gpu.init(dev)) { fprintf(stderr, "previewgpu: %s\n", gpu.error().c_str()); return 1; }
		video::Raster prep;
		prep.resize(g.w * g.aa, g.h * g.aa, g.w * g.aa, false);
		if (!gpu.output(g.w * g.aa, g.h * g.aa, g.aa)) { fprintf(stderr, "previewgpu: %s\n", gpu.error().c_str()); return 1; }
		prep.prepare(g.scene);
		if (!gpu.render(g.scene, prep, pv.board().tex_ram, pv.board().tex_uploads)) { fprintf(stderr, "previewgpu: %s\n", gpu.error().c_str()); return 1; }
		if (!gpu.read_output(gp) || gp.size() != size_t(g.w) * size_t(g.h)) { fprintf(stderr, "previewgpu: its picture couldn't be read back\n"); return 1; }
		gpu.shutdown();
	}
	// the window's picture: the backdrop's part enlarged (the renderer's linear filter), the 3D (premultiplied) over it
	std::vector<uint32_t> a(gp.size()), b(gp.size());
	long long off = 0, far = 0;
	for (int y = 0; y < g.h; y++)
		for (int x = 0; x < g.w; x++) {
			const float fu = g.src[0] + (float(x) + 0.5f) / float(g.w) * g.src[2] - 0.5f, fv = g.src[1] + (float(y) + 0.5f) / float(g.h) * g.src[3] - 0.5f;
			const int x0 = int(std::floor(fu)), y0 = int(std::floor(fv));
			const float ax = fu - float(x0), ay = fv - float(y0);
			auto at = [&](int xx, int yy) { return g.under[size_t(std::clamp(yy, 0, g.uh - 1)) * size_t(g.uw) + size_t(std::clamp(xx, 0, g.uw - 1))]; };
			const uint32_t q[4] = { at(x0, y0), at(x0 + 1, y0), at(x0, y0 + 1), at(x0 + 1, y0 + 1) };
			const float wt[4] = { (1 - ax) * (1 - ay), ax * (1 - ay), (1 - ax) * ay, ax * ay };
			const uint32_t p = gp[size_t(y) * size_t(g.w) + size_t(x)], c = cpu[size_t(y) * size_t(g.w) + size_t(x)];
			const float al = float(p >> 24) / 255.0f;
			uint32_t o = 0xFF000000u;
			int worst = 0;
			for (int k = 0; k < 3; k++) {
				float t = 0;
				for (int i = 0; i < 4; i++) t += wt[i] * float(q[i] >> (8 * k) & 0xFF);
				const int v = std::min(255, int(float(p >> (8 * k) & 0xFF) + t * (1 - al) + 0.5f));
				o |= uint32_t(v) << (8 * k);
				worst = std::max(worst, std::abs(v - int(c >> (16 - 8 * k) & 0xFF)));
			}
			off += worst > 8, far += worst > 48;
			a[size_t(y) * size_t(g.w) + size_t(x)] = o;
			b[size_t(y) * size_t(g.w) + size_t(x)] = 0xFF000000u | (c & 0xFF) << 16 | (c & 0xFF00) | (c >> 16 & 0xFF);
		}
	write_png((out + "/gpu.png").c_str(), a.data(), g.w, g.h);
	write_png((out + "/cpu.png").c_str(), b.data(), g.w, g.h);
	const double n = double(gp.size());
	printf("%dx%d aa %d, backdrop %dx%d (part %.1f,%.1f %.1fx%.1f): %.2f%% of pixels off by more than 8, %.2f%% by more than 48\n", g.w, g.h, g.aa, g.uw, g.uh,
	       g.src[0], g.src[1], g.src[2], g.src[3], 100 * double(off) / n, 100 * double(far) / n);
	SDL_DestroyGPUDevice(dev);
	SDL_Quit();
	return 0;
}
