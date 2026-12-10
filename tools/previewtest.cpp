// previewtest: Game > Customize's preview engine (src/host/look_preview.h) headless: a look shown, its timings, its
// pictures at the camera's angles. Not for a release.
//   previewtest <vf3.zip> OUTDIR [fighter] [moves] [outfit] [clothes] [stage]   (VF3_SET=vf3tb: Team Battle)
#include "../src/host/look_preview.h"
#include "../src/host/customise_preview.h"
#include "../src/host/png.h"
#include "../src/video/r3d_scene.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

int main(int argc, char **argv)
{
	if (argc < 3) { fprintf(stderr, "usage: previewtest <vf3.zip> OUTDIR [fighter] [moves] [outfit] [clothes RRGGBB] [stage]\n"); return 2; }
	const m3::Profile *prof = getenv("VF3_SET") ? m3::find_profile(getenv("VF3_SET")) : &m3::VF3_REV_D;
	const std::string out = argv[2];
	const int f = argc > 3 ? atoi(argv[3]) : 0;
	fighter_look::Look l;
	if (argc > 4 && atoi(argv[4]) >= 0) l.moves = int8_t(atoi(argv[4]));
	if (argc > 5 && atoi(argv[5]) >= 0) l.outfit = int8_t(atoi(argv[5]));
	if (argc > 6 && argv[6][0] != '-') l.clothes = fighter_look::rgb15(uint32_t(strtoul(argv[6], nullptr, 16)));
	// (PT_HEAD / PT_UPPER / PT_LOWER: parts from other costumes; PT_SKIN / PT_HAIR: colours RRGGBB)
	if (const char *v = getenv("PT_HEAD")) l.head = int8_t(atoi(v));
	if (const char *v = getenv("PT_UPPER")) l.upper = int8_t(atoi(v));
	if (const char *v = getenv("PT_LOWER")) l.lower = int8_t(atoi(v));
	if (const char *v = getenv("PT_SKIN")) l.skin = fighter_look::rgb15(uint32_t(strtoul(v, nullptr, 16)));
	if (const char *v = getenv("PT_HAIR")) l.hair = fighter_look::rgb15(uint32_t(strtoul(v, nullptr, 16)));
	const auto t0 = std::chrono::steady_clock::now();
	if (getenv("QUITTEST")) {   // (the screen's preview closed while it boots, and while it replays: how long the close takes)
		auto ms = [](auto a) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count(); };
		for (int when : { 300, 0 }) {
			auto p = std::make_unique<customise_preview::Preview>();
			p->open(prof, argv[1]);
			p->want(f, l);
			if (when) std::this_thread::sleep_for(std::chrono::milliseconds(when));
			else {   // (booted, then a change that replays from the select)
				for (int i = 0; i < 600 && p->state() != customise_preview::Preview::State::showing; i++) std::this_thread::sleep_for(std::chrono::milliseconds(50));
				fighter_look::Look o = l;
				o.outfit = 1;
				p->want(f, o);
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
			}
			const auto c0 = std::chrono::steady_clock::now();
			const bool was_loading = p->state() != customise_preview::Preview::State::showing;
			p.reset();
			printf("closed %s: %.0f ms\n", when ? "during its boot" : (was_loading ? "during a replay" : "while showing"), ms(c0));
		}
		return 0;
	}
	look_preview pv(prof, argv[1]);
	if (!pv.ok()) { fprintf(stderr, "previewtest: not the program known\n"); return 1; }
	if (argc > 7) pv.set_stage(atoi(argv[7]));
	pv.across(0.5f, 0);
	if (!pv.start(f, l)) { fprintf(stderr, "previewtest: start failed\n"); return 1; }
	printf("start %.0f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
	auto shot = [&](const std::string &name) {
		std::vector<uint32_t> px(pv.picture());
		for (uint32_t &p : px) p = 0xFF000000u | (p & 0xFF) << 16 | (p & 0xFF00) | (p >> 16 & 0xFF);
		write_png((out + "/" + name + ".png").c_str(), px.data(), pv.width(), pv.height());
	};
	if (const char *mf = getenv("PT_MODELS")) {   // (the preview board's models now: viewport, address, textures, as vf3study's models)
		video::SceneBuilder bld;
		video::Scene sc;
		bld.build(pv.board(), sc);
		if (FILE *f = fopen(mf, "w")) {
			for (size_t v = 0; v < sc.viewports.size(); v++)
				for (auto &m : sc.viewports[v].models) {
					fprintf(f, "%zu %06X |", v, m.addr);
					for (auto &me : *m.meshes)
						if (me.textured) fprintf(f, " t%d,%d,%dx%d,p%d", me.x, me.y, me.width, me.height, me.page ^ m.page);
						else fprintf(f, " c%02X%02X%02X", me.verts[0].colour[0], me.verts[0].colour[1], me.verts[0].colour[2]);
					fprintf(f, "\n");
				}
			fclose(f);
		}
	}
	if (getenv("LIGHTCMP")) {   // (the light, preview against match: the round's first frame, shown again for each picture
		// so the pose is the same; the game's own picture of that frame (both fighters, the game's camera) as match.png;
		// the preview's from the game camera's direction (VF3_PREVIEW_NOTURN) as same.png, and at 135 degrees as
		// yaw135.png; each with the light as before (VF3_PREVIEW_OLD_LIGHT) too, _old)
		float dist = 1.4f, rise = 0.4f;
		sscanf(getenv("LIGHTCMP"), "%f,%f", &dist, &rise);
		for (int old = 0; old < 2; old++) {
			if (old) setenv("VF3_PREVIEW_OLD_LIGHT", "1", 1);
			else unsetenv("VF3_PREVIEW_OLD_LIGHT");
			const std::string sfx = old ? "_old" : "";
			setenv("VF3_PREVIEW_NOTURN", "1", 1);
			pv.camera(135, dist, rise);
			pv.show(f, l);
			shot("same" + sfx);
			unsetenv("VF3_PREVIEW_NOTURN");
			pv.show(f, l);
			shot("yaw135" + sfx);
		}
		video::SceneBuilder bld;
		video::Raster ras;
		ras.resize(video::W * 4, video::H * 4);
		video::Scene sc;
		bld.build(pv.board(), sc);
		ras.render(sc, pv.board().tex_ram.data());
		std::vector<uint32_t> under(size_t(ras.width()) * size_t(ras.height()), 0xFF404040u), px(under.size());
		ras.compose(under.data(), px.data());
		for (uint32_t &p : px) p |= 0xFF000000u;
		write_png((out + "/match.png").c_str(), px.data(), ras.width(), ras.height());
		return 0;
	}
	if (const char *list = getenv("SHEET")) {   // (SHEET=FILE: lines "fighter outfit head name": each look shown in turn, a close picture at CLOSE's angle)
		float dist = 1.3f, rise = 0.6f, yaw = 135;
		if (getenv("CLOSE")) sscanf(getenv("CLOSE"), "%f,%f,%f", &dist, &rise, &yaw);
		FILE *fl = fopen(list, "r");
		char line[256];
		while (fl && fgets(line, sizeof line, fl)) {
			int ff = 0, o = 0, h = -1, up = -1, lo = -1;
			char name[200], skin[16] = "-", hair[16] = "-", clothes[16] = "-";
			if (sscanf(line, "%d %d %d %199s %15s %15s %15s %d %d", &ff, &o, &h, name, skin, hair, clothes, &up, &lo) < 4) continue;   // (then skin, hair, clothes RRGGBB or -, upper, lower)
			fighter_look::Look k;
			k.outfit = int8_t(o);
			k.head = int8_t(h);
			k.upper = int8_t(up), k.lower = int8_t(lo);
			if (skin[0] != '-') k.skin = fighter_look::rgb15(uint32_t(strtoul(skin, nullptr, 16)));
			if (hair[0] != '-') k.hair = fighter_look::rgb15(uint32_t(strtoul(hair, nullptr, 16)));
			if (clothes[0] != '-') k.clothes = fighter_look::rgb15(uint32_t(strtoul(clothes, nullptr, 16)));
			pv.show(ff, k);
			const char *yaws = getenv("SHEET_YAWS");   // (SHEET_YAWS=a,b,...: a picture at each, name_a; else one at CLOSE's)
			if (!yaws) { pv.camera(yaw, dist, rise); for (int i = 0; i < 3; i++) pv.step(); shot(name); }
			else for (const char *q = yaws; *q;) {
				const int y = atoi(q);
				pv.camera(float(y), dist, rise);
				for (int i = 0; i < 3; i++) pv.step();
				shot(std::string(name) + "_" + std::to_string(y));
				while (*q && *q != ',') q++;
				if (*q) q++;
			}
			printf("shown %s\n", name);
			fflush(stdout);
		}
		if (fl) fclose(fl);
		return 0;
	}
	if (getenv("CLOSE")) {   // (close on the head and neck: CLOSE=dist,height; a picture at four angles, then done)
		float dist = 1.3f, rise = 0.6f;
		sscanf(getenv("CLOSE"), "%f,%f", &dist, &rise);
		for (float yaw : { 135.0f, 90.0f, 45.0f, 180.0f }) {
			pv.camera(yaw, dist, rise);
			pv.step();
			shot("close" + std::to_string(int(yaw)));
		}
		if (const char *td = getenv("TEXDUMP")) {   // (the fighters' texture page as the preview has it: 16-bit texels, row by row)
			FILE *fo = fopen(td, "wb");
			if (fo) { fwrite(&pv.board().tex_ram[size_t(1024) * 2048], 2, size_t(2048) * 1024, fo); fclose(fo); }
		}
		return 0;
	}
	if (const char *bob = getenv("BOB")) {   // (BOB=n[,k[,dist,rise]]: the showroom n frames, a picture every k: the camera should hold still through the stance's breathing)
		int n = 120, k = 6;
		float dist = 2.8f, rise = 0;
		sscanf(bob, "%d,%d,%f,%f", &n, &k, &dist, &rise);
		if (k < 1) k = 1;
		pv.camera(135, dist, rise);
		for (int i = 0; i <= n; i++) {
			if (i % k == 0) { char b[32]; snprintf(b, sizeof b, "bob%04d", i); shot(b); }
			pv.step();
		}
		return 0;
	}
	for (float yaw : { 135.0f, 90.0f, 0.0f, 180.0f }) {
		pv.camera(yaw, 2.8f, 0);
		pv.step();
		shot("yaw" + std::to_string(int(yaw)));
	}
	pv.camera(135, 2.8f, 0);
	if (getenv("AROUND")) {   // (the camera turned all the way round, zoomed out: a picture every 45 degrees; ALL: on every stage)
		for (int place : getenv("ALL") ? std::vector<int>{ 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 0 } : std::vector<int>{ -1 }) {
			if (place >= 0) { pv.set_stage(place); pv.show(f, l); }
			for (int yaw = 0; yaw < 360; yaw += 45) {
				pv.camera(float(yaw), 4.2f, 0);
				for (int k = 0; k < 3; k++) pv.step();
				shot("around" + (place >= 0 ? std::to_string(place) + "_" : std::string()) + std::to_string(yaw));
			}
		}
		return 0;
	}
	if (getenv("STAGES")) {   // (every stage of the versus's list, the look worn: a picture each)
		for (int place : { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 0 }) {
			pv.set_stage(place);
			const auto t = pv.show(f, l);
			for (int k = 0; k < 20; k++) pv.step();
			shot("stage" + std::to_string(place));
			printf("stage place %d: %.0f ms\n", place, t.ms);
		}
		return 0;
	}
	if (getenv("DEMO")) {   // (the moves' demonstration: a picture every 15 frames)
		pv.demo({ { 0, 20 }, { 0x40, 26 }, { 0, 6 }, { 1, 3 }, { 0, 5 }, { 1, 3 }, { 0, 5 }, { 1, 3 }, { 0, 5 }, { 2, 3 }, { 0, 70 } });
		for (int i = 0; i < 12; i++) {
			for (int k = 0; k < 15; k++) pv.step();
			shot("demo" + std::to_string(i));
		}
		pv.demo({});
	}
	fighter_look::Look c = l;
	c.clothes = fighter_look::rgb15(0x2040d0);
	auto t = pv.show(f, c);
	printf("colour change: %.0f ms replayed %d\n", t.ms, t.replayed);
	shot("colour");
	c.outfit = c.outfit == 1 ? 0 : 1;
	t = pv.show(f, c);
	printf("outfit change: %.0f ms replayed %d\n", t.ms, t.replayed);
	shot("outfit");
	return 0;
}
