#!/bin/bash
# The Customize screen's preview starts in every ROM layout a player can use (VF2's preview once showed "No preview"
# in a normal install: it never saw the zip first_launch found). Each layout in a folder of its own under a temporary
# one, the zips linked in; the game opened hidden, Game > Customize shown, and its log must say "preview: showing".
#   tools/test_preview_roms.sh [build/bin/vf3] [roms folder with vf3.zip and vf3tb.zip]   (SDL's library on
#   LD_LIBRARY_PATH as for the game; about a minute a layout)
cd "$(dirname "$0")/.." || exit 2
BIN=$(realpath "${1:-build/bin/vf3}"); ROMS=$(realpath "${2:-roms}"); ASSETS=$(realpath assets)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
fail=0
run() {   # run NAME DATA [env...] -- [args...]: the game hidden, from the temporary folder; its log is DATA/log.txt
	local name=$1 data=$2 dir=$T; shift 2
	local envs=() args=()
	while [ $# -gt 0 ] && [ "$1" != "--" ]; do envs+=("$1"); shift; done
	[ "$1" = "--" ] && shift; args=("$@")
	(cd "$dir" && timeout 150 env "${envs[@]}" SDL_VIDEO_DRIVER=offscreen SDL_RENDER_DRIVER=software SDL_AUDIO_DRIVER=dummy VF3_HIDDEN=1 VF3_3D=cpu \
		VF3_WINDOW=1280x720 VF3_TEST_STORY_AT="3:customize" "$PROG" "${args[@]}" > "$T/$name.log" 2>&1)
	if grep -q "(test) preview: showing" "$data/log.txt" 2>/dev/null; then echo "ok   $name"; else echo "FAIL $name: $(grep -E 'preview|ROM|zip' "$data/log.txt" "$T/$name.log" 2>/dev/null | tail -2 | tr '\n' ' ')"; fail=1; fi
}
prog() {   # prog DIR: the program copied into DIR with its assets beside it
	mkdir -p "$1"; cp "$BIN" "$1/vf3" || { echo "FAIL couldn't copy the program to $1"; exit 1; }; ln -s "$ASSETS" "$1/assets"; PROG="$1/vf3"
}
link() { mkdir -p "$1"; for z in "${@:2}"; do ln -s "$ROMS/$z" "$1/$z"; done; }
# 1 the data folder with the zip copied in (VF3_DATA/roms)
prog "$T/p1"; link "$T/d1/roms" vf3.zip; run data-folder "$T/d1" VF3_DATA="$T/d1"
# 2 a roms folder beside the program
prog "$T/p2"; link "$T/p2/roms" vf3.zip; run beside-program "$T/p2" XDG_DATA_HOME="$T/xdg2" HOME="$T/home2"
# 3 VF3_ROMS
prog "$T/p3"; link "$T/r3" vf3.zip; run VF3_ROMS "$T/d3" VF3_DATA="$T/d3" VF3_ROMS="$T/r3"
# 4 roms_folder in settings.ini
prog "$T/p4"; link "$T/r4" vf3.zip; mkdir -p "$T/d4"; echo "roms_folder = $T/r4" > "$T/d4/settings.ini"; run settings-roms_folder "$T/d4" VF3_DATA="$T/d4"
# 5 portable.txt beside the program (its data and roms there)
prog "$T/p5"; touch "$T/p5/portable.txt"; link "$T/p5/roms" vf3.zip; run portable "$T/p5"
# 6 the command line's zip
prog "$T/p6"; link "$T/r6" vf3.zip; run command-line-zip "$T/d6" VF3_DATA="$T/d6" -- "$T/r6/vf3.zip"
# 7 Team Battle's zip alone (the data folder)
prog "$T/p7"; link "$T/d7/roms" vf3tb.zip; run team-battle "$T/d7" VF3_DATA="$T/d7"
exit $fail
