# Virtua Fighter 3 (Model 3) recomp: headless tools for now (build/bin/vf3run).
# ROM-derived data lives in build/ and outside the repo, and is never committed.
CXX ?= clang++
CXXFLAGS ?= -std=c++20 -O2 -g -Wall -Wno-unused-function
CXXFLAGS += -DSLJIT_CONFIG_AUTO=1 -Isrc/core/shim_include $(EXTRA_CFLAGS)
# The PowerPC's floating point must round each operation on its own, on every platform (no fused multiply-adds)
PPC_FLAGS = -ffp-contract=off
LDLIBS ?= -lz

OBJ ?= build/obj
BIN ?= build/bin
objs = $(patsubst %.cpp,$(OBJ)/%.o,$(1))

all: $(BIN)/vf3run $(BIN)/vf3lock $(BIN)/vf3soak $(BIN)/nettest $(BIN)/vf3net $(BIN)/vf3

SDL_CFLAGS ?= $(shell pkg-config --cflags sdl3 2>/dev/null || echo -I/opt/homebrew/include)
SDL_LIBS ?= $(shell pkg-config --libs sdl3 2>/dev/null || echo -L/opt/homebrew/lib -lSDL3)
FT_CFLAGS ?= $(shell pkg-config --cflags freetype2 2>/dev/null || echo -I/opt/homebrew/include/freetype2)
FT_LIBS ?= $(shell pkg-config --libs freetype2 2>/dev/null || echo -L/opt/homebrew/lib -lfreetype)

# the version and date shown in the menu: the git tag (or tag-commits-hash between releases, or the commit) and
# the date of the last commit. Builds without git are handed them in the environment.
VF3_VERSION ?= $(shell git describe --tags --always 2>/dev/null || echo dev)
VF3_DATE ?= $(shell git log -1 --format=%cd --date=format:'%b %-d %Y' 2>/dev/null)
# (the commit too: what a GPU failure is remembered by, src/host/main.cpp's BUILD)
VF3_COMMIT ?= $(shell git rev-parse --short HEAD 2>/dev/null)
# and the lobby the room codes use (tools/lobby/README.md): its https address, .lobby-url's (one line, kept out of git) if unset or empty (the Deck's
# container is handed it empty), "none" for none (Online then offers only the by-address matches)
ifeq ($(strip $(VF_LOBBY_URL)),)
VF_LOBBY_URL := $(strip $(shell cat .lobby-url 2>/dev/null))
endif
ifeq ($(VF_LOBBY_URL),none)
VF_LOBBY_URL :=
endif
$(OBJ)/version.h: FORCE
	@mkdir -p $(OBJ)
	@printf '#define VF3_VERSION "%s"\n#define VF3_DATE "%s"\n#define VF3_COMMIT "%s"\n#define VF_LOBBY_URL "%s"\n' "$(VF3_VERSION)" "$(VF3_DATE)" "$(VF3_COMMIT)" "$(VF_LOBBY_URL)" > $@.tmp
	@cmp -s $@.tmp $@ && rm -f $@.tmp || mv $@.tmp $@
FORCE:

# RmlUi (MIT, third_party/rmlui): the in-game menu. Its core and the SDL backend, built with FreeType.
RML_SRC = $(wildcard third_party/rmlui/Source/Core/*.cpp third_party/rmlui/Source/Core/*/*.cpp) \
	third_party/rmlui/Backends/RmlUi_Platform_SDL.cpp third_party/rmlui/Backends/RmlUi_Renderer_SDL.cpp
RML_CFLAGS = -DRMLUI_STATIC_LIB -DRMLUI_FONT_ENGINE_FREETYPE -DRMLUI_SDL_VERSION_MAJOR=3 -Ithird_party/rmlui/Include -Ithird_party/rmlui/Backends
$(OBJ)/third_party/rmlui/%.o: CXXFLAGS += $(RML_CFLAGS) $(FT_CFLAGS) $(SDL_CFLAGS) -w
$(OBJ)/src/host/main.o $(OBJ)/src/host/menu.o $(OBJ)/src/host/customise.o $(OBJ)/src/host/online.o $(OBJ)/src/host/online_room.o $(OBJ)/src/host/i18n.o $(OBJ)/tools/langtest.o $(OBJ)/src/host/sysinfo.o $(OBJ)/src/host/d3d11_map.o $(OBJ)/src/gpu/r3d_gpu.o $(OBJ)/tools/menutest.o: CXXFLAGS += $(SDL_CFLAGS) $(RML_CFLAGS)
$(OBJ)/src/host/main.o: $(OBJ)/version.h
$(OBJ)/src/host/main.o: CXXFLAGS += -I$(OBJ)
$(OBJ)/src/host/online.o: $(OBJ)/version.h
$(OBJ)/src/host/online.o: CXXFLAGS += -I$(OBJ)
# Netplay (src/net): rollback sessions and their links, nothing of the game's (shared with VF1 and VF2 Recomp)
NET = src/net/session.cpp src/net/link.cpp src/net/room_link.cpp src/net/stun.cpp src/net/http.cpp src/net/watch.cpp

HOST = src/host/main.cpp src/host/menu.cpp src/host/customise.cpp src/host/customise_preview.cpp src/host/look_preview.cpp src/host/looks.cpp src/host/online.cpp src/host/online_room.cpp src/host/lan_list.cpp src/host/i18n.cpp src/host/text.cpp src/host/links.cpp src/host/vf3_netplay.cpp src/host/sysinfo.cpp src/host/d3d11_map.cpp src/gpu/r3d_gpu.cpp $(NET)

CORE = src/ppc/ppc.cpp src/machine/model3.cpp src/machine/dural.cpp src/machine/customize.cpp src/machine/romset.cpp src/machine/profile.cpp src/host/input_script.cpp \
	src/rec/ppc_rec.cpp src/rec/vf3_map.cpp src/rec/vf3tb_map.cpp src/video/tilegen.cpp src/video/hud_names.cpp src/video/dural_cell.cpp src/video/r3d_scene.cpp src/video/r3d_raster.cpp \
	src/sound/soundboard.cpp src/sound/scsp.cpp src/sound/scspdsp.cpp src/core/mame_shim.cpp \
	third_party/mame/m68000/m68000.cpp third_party/mame/m68000/m68000-decode.cpp \
	third_party/mame/m68000/m68000-sdf.cpp third_party/mame/m68000/m68000-sdp.cpp

# SLJIT (BSD-2): the native code made at start-up. C, built by the C++ compiler's driver (-x c)
SLJIT_OBJ = $(OBJ)/third_party/sljit/sljitLir.o
$(SLJIT_OBJ): third_party/sljit/sljitLir.c
	@mkdir -p $(dir $@)
	$(CXX) -x c -O2 -w -DSLJIT_CONFIG_AUTO=1 -c $< -o $@


$(OBJ)/src/ppc/ppc.o: CXXFLAGS += $(PPC_FLAGS)
# (and Customize's colours: its float maths picks texels the game hashes, so the same on every machine, an arm64 Mac's
# clang fusing multiply-adds included)
$(OBJ)/src/machine/customize.o: CXXFLAGS += $(PPC_FLAGS)

$(OBJ)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@

$(BIN)/vf3run: $(call objs,$(CORE) tools/vf3run.cpp) $(SLJIT_OBJ)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)

$(BIN)/vf3lock: $(call objs,$(CORE) tools/vf3lock.cpp) $(SLJIT_OBJ)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)

$(BIN)/vf3soak: $(call objs,$(CORE) tools/vf3soak.cpp) $(SLJIT_OBJ)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)

$(BIN)/vf3detect: $(call objs,$(CORE) $(NET) src/host/vf3_netplay.cpp src/host/looks.cpp tools/vf3detect.cpp) $(SLJIT_OBJ)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)

# watchpace: a watcher's pace simulated (src/net/watch.h's Spectator: the players' frames at their pace, the uploads
# late, its sound queue as the game's): the frames held, how close together, the sound queue's least. No ROM, no network
$(BIN)/watchpace: $(call objs,$(NET) tools/watchpace.cpp)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ $(LDLIBS) -lpthread -o $@

# relaytest: a room match's way when the relay answers first: forwarders standing in for both ways, no servers
$(BIN)/relaytest: $(call objs,$(NET) tools/relaytest.cpp)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)

$(BIN)/roomtest: $(call objs,$(NET) tools/roomtest.cpp)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)

$(BIN)/nettest: $(call objs,$(NET) tools/nettest.cpp)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)

# watchsim: watching a match, simulated (no ROM): the players the same with 0, 1 or 50 watchers, each watcher's game theirs
$(BIN)/watchsim: $(call objs,$(NET) tools/watchsim.cpp)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)

# delaytest: Auto's input delay against simulated pings (full speed at any; raised and lowered as it should)
$(BIN)/delaytest: $(call objs,$(NET) tools/delaytest.cpp)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)

# snapfuzz: a watcher's snapshot loading against a hostile host's (spoilt real snapshots: vf3net --watch-snap --snap-out
# DIR), with AddressSanitizer and UBSan, its own objects (make snapfuzz: build/asan/bin/snapfuzz)
ASAN_FLAGS = -std=c++20 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -Wno-unused-function
snapfuzz:
	CXXFLAGS="$(ASAN_FLAGS)" $(MAKE) OBJ=build/asan/obj BIN=build/asan/bin build/asan/bin/snapfuzz
.PHONY: snapfuzz
# (the sound board's 68000, MAME's generated code, unchanged: without the sanitizers there, a gigabyte less and the same
# checks everywhere else)
ifeq ($(OBJ),build/asan/obj)
$(OBJ)/third_party/mame/m68000/%.o: CXXFLAGS = -std=c++20 -O1 -g0 -Isrc/core/shim_include -DSLJIT_CONFIG_AUTO=1
endif
$(BIN)/snapfuzz: $(call objs,$(CORE) $(NET) src/host/vf3_netplay.cpp src/host/looks.cpp tools/snapfuzz.cpp) $(SLJIT_OBJ)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS) -lpthread

$(BIN)/vf3net: $(call objs,$(CORE) $(NET) src/host/vf3_netplay.cpp src/host/looks.cpp tools/vf3net.cpp) $(SLJIT_OBJ)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)

# wsfuzz: the WebSocket frame reader against anything a server could send, with AddressSanitizer and UBSan
$(BIN)/wsfuzz: src/net/http.cpp tools/wsfuzz.cpp
	@mkdir -p $(dir $@)
	$(CXX) -std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer $^ -o $@ -lpthread

# netfuzz: the session against a peer who sends anything, with AddressSanitizer and UBSan (its own objects)
$(BIN)/netfuzz: $(NET) tools/netfuzz.cpp
	@mkdir -p $(dir $@)
	$(CXX) -std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer $^ -o $@ $(LDLIBS)

# menutest: the Online pages drawn offscreen to pictures (SDL_VIDEO_DRIVER=offscreen)
$(BIN)/menutest: $(call objs,src/host/menu.cpp src/host/online.cpp src/host/online_room.cpp src/host/lan_list.cpp src/host/i18n.cpp src/host/text.cpp src/host/links.cpp src/host/vf3_netplay.cpp src/host/looks.cpp src/machine/model3.cpp src/machine/dural.cpp src/machine/customize.cpp src/machine/romset.cpp src/machine/profile.cpp src/rec/vf3_map.cpp src/rec/vf3tb_map.cpp src/ppc/ppc.cpp $(NET) tools/menutest.cpp $(RML_SRC))
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(SDL_LIBS) $(FT_LIBS) $(LDLIBS)

# langtest: the strings' tables (src/host/lang): every ID in every language once, the same {places} as the English, each
# language's letters in the menus' fonts, the settings' language codes; no ROM, no window
$(BIN)/langtest: $(call objs,src/host/i18n.cpp src/host/text.cpp tools/langtest.cpp)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(SDL_LIBS) $(FT_LIBS)
$(OBJ)/tools/langtest.o: CXXFLAGS += $(FT_CFLAGS)

# The data folder (src/host/data_folder.h, the same file in VF1-VF4): the program's (portable) or the user data folder,
# and what's brought over; datafoldertest, every case, in make test
$(BIN)/vf3: $(OBJ)/src/host/data_folder.o
$(OBJ)/src/host/data_folder.o $(OBJ)/tools/datafoldertest.o: CXXFLAGS += $(SDL_CFLAGS)
$(BIN)/datafoldertest: $(call objs,src/host/data_folder.cpp tools/datafoldertest.cpp)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(SDL_LIBS) $(LDLIBS) -lpthread
test: datafolder-test
datafolder-test: $(BIN)/datafoldertest
	$(BIN)/datafoldertest
.PHONY: datafolder-test
# which player holds which pad as pads come and go (src/host/pad_seats.h)
$(BIN)/padseatstest: tools/padseatstest.cpp src/host/pad_seats.h
	@mkdir -p $(BIN)
	$(CXX) -std=c++20 -O1 -o $@ $<
test: padseats-test
padseats-test: $(BIN)/padseatstest
	$(BIN)/padseatstest
.PHONY: padseats-test

# shadertest: the CRT colours shader's DXIL inputs named as SDL's GPU renderer's vertex shader gives them (Direct3D 12)
$(BIN)/shadertest: $(call objs,tools/shadertest.cpp)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)
$(OBJ)/tools/shadertest.o: CXXFLAGS += $(SDL_CFLAGS)

# updatetest: the update check's versions compared and GitHub's answers read (src/host/update_check.h); no network
$(BIN)/updatetest: $(call objs,tools/updatetest.cpp)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS) -lpthread

$(BIN)/vf3: $(call objs,$(CORE) $(HOST) $(RML_SRC)) $(SLJIT_OBJ)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(SDL_LIBS) $(FT_LIBS) $(LDLIBS) -lpthread

clean:
	rm -rf build

# The tests, always from this tree's sources: langtest (the strings' tables and fonts), menutest (every page drawn and
# checked, English; tools/langcheck.py for every language) and updatetest (the update check's versions and answers).
# The default make builds none, and a menutest built before a change passes for a tree it isn't: run them through here
test: $(BIN)/shadertest $(BIN)/langtest $(BIN)/menutest $(BIN)/updatetest $(BIN)/lookstest $(BIN)/lanhinttest
	$(BIN)/shadertest
	$(BIN)/langtest
	$(BIN)/updatetest
	$(BIN)/lookstest
	$(BIN)/lanhinttest
	mkdir -p build/menutest
	SDL_VIDEO_DRIVER=offscreen SDL_RENDER_DRIVER=software SDL_AUDIO_DRIVER=dummy $(BIN)/menutest build/menutest

.PHONY: all clean FORCE test
-include $(shell find $(OBJ) -name '*.d' 2>/dev/null)

# vf3watchsound: a late watcher's match sound after its catch-up against a from-the-start watcher's (join points swept)
$(BIN)/vf3watchsound: $(call objs,$(CORE) $(NET) src/host/vf3_netplay.cpp src/host/looks.cpp tools/vf3watchsound.cpp) $(SLJIT_OBJ)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)

# (study hook, throwaway: the Customize study's tool)
$(BIN)/vf3study: $(call objs,$(CORE) tools/vf3study.cpp) $(SLJIT_OBJ)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)

# lanhinttest: Quick Match's same-network hint (src/net/room_link.h): round trip, another network's public address refused
$(BIN)/lanhinttest: $(call objs,$(NET) tools/lanhinttest.cpp)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)

# lookstest: Game > Customize's share codes and looks.ini (src/host/looks.h): round trips, typos, other games' codes; no ROM
$(BIN)/lookstest: $(call objs,tools/lookstest.cpp src/host/looks.cpp)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)

# previewgpu: Customize's preview on the GPU, as the window draws it, against its CPU picture; not for a release
$(OBJ)/tools/previewgpu.o: CXXFLAGS += $(SDL_CFLAGS)
$(BIN)/previewgpu: $(call objs,$(CORE) $(NET) src/host/vf3_netplay.cpp src/host/looks.cpp src/host/look_preview.cpp src/gpu/r3d_gpu.cpp tools/previewgpu.cpp) $(SLJIT_OBJ)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS) $(SDL_LIBS)

# previewtest: Game > Customize's preview engine headless (src/host/look_preview.h): timings and pictures; not for a release
$(BIN)/previewtest: $(call objs,$(CORE) $(NET) src/host/vf3_netplay.cpp src/host/looks.cpp src/host/look_preview.cpp src/host/customise_preview.cpp tools/previewtest.cpp) $(SLJIT_OBJ)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)
