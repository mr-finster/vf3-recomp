<p align="center"><img src="assets/icon/icon.png" alt="Virtua Fighter 3 Recomp" width="160"></p>

<h1 align="center">Virtua Fighter 3 Recomp</h1>

<p align="center"><b>Virtua Fighter 3 (SEGA, arcade, Model 3, 1996) as a native PC game: the game's own PowerPC
program, recompiled to native code, with render scales up to 6x, widescreen and ultrawide, smooth motion up to 120
pictures a second and the 3D on the GPU.</b></p>

<p align="center">
  <a href="https://github.com/mr-finster/vf3-recomp/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/mr-finster/vf3-recomp?label=release"></a>
  <a href="LICENSE"><img alt="Licence: MIT" src="https://img.shields.io/badge/licence-MIT-blue"></a>
  <img alt="Platforms" src="https://img.shields.io/badge/platforms-macOS%20%7C%20Windows%20%7C%20Linux%20%2F%20Steam%20Deck-informational">
</p>

<p align="center">
  <a href="https://vf3-recomp.pages.dev/">Play</a> ·
  <a href="https://github.com/mr-finster/vf3-recomp/releases/latest">Download</a> ·
  <a href="https://youtu.be/hqvoalzgnNU">Trailer</a> ·
  <a href="#status">Status</a> ·
  <a href="#controls">Controls</a> ·
  <a href="https://github.com/mr-finster/vf3-recomp/issues">Report a bug</a>
</p>

<p align="center">
  <a href="https://vf3-recomp.pages.dev/img/montage.jpg"><img src="https://vf3-recomp.pages.dev/img/montage.jpg" alt="Virtua Fighter 3 Recomp in widescreen at 3x with 2x antialiasing: fights on six stages" width="800"></a>
</p>

<p align="center">
  <a href="https://youtu.be/hqvoalzgnNU"><img src="https://img.youtube.com/vi/hqvoalzgnNU/hqdefault.jpg" alt="Watch the trailer" width="560"></a>
  <br><sub>Trailer (click to watch on YouTube)</sub>
</p>

> [!IMPORTANT]
> No game files are included: no ROMs and nothing made from them. You need your own dump of the game as MAME's
> `vf3` set (`vf3.zip`, Revision D). It is read on your computer, and the game's program is recompiled there each
> time it starts. An unofficial fan project, not made, approved or supported by SEGA, and not affiliated with it.

## About

Virtua Fighter 3 Recomp runs the game's own program, for the board's PowerPC 603e, recompiled to native code
(ARM64 or x86-64) from your ROM each time it starts, and checked frame for frame against its own interpreter, which
is itself frame-identical to the Supermodel reference on every scripted run (the attract mode, all twelve
fighters, a versus match and the test menu: 173,000 frames). The rest of the Model 3 board is this port's own
code: the board itself (memory map, IRQs, the 53C810 SCSI controller's DMA, the JTAG chain, EEPROM, inputs), the
tile generator and the Real3D Pro-1000 (a scene builder and two renderers: on the CPU, and on the GPU with
SDL_GPU, the same picture, checked against each other when the game starts); the sound board's 68000 and two SCSPs
run on MAME's code as Virtua Fighter 2 Recomp has it. Supermodel's source, GPL, was read for its documentation of
the hardware; none of its code is in this one.

## Status

| Area | State |
| --- | --- |
| The PowerPC program, recompiled to native code | Working: identical to the interpreter on every frame checked |
| Board, tile generator, Real3D (CPU renderer) | Working: the pictures match the reference's, but for the differences below |
| The 3D on the GPU (Display > 3D renderer: Auto, GPU or CPU) | Working on Metal (Apple M4 Max: 120 pictures a second at 4x and 6x) and Vulkan (checked against the CPU's picture as the game starts); Direct3D 12 (an RTX 3070 Laptop, #4). On Windows the GPU renderer starts on Vulkan for every card (Direct3D 12 was far slower on some AMD and NVIDIA cards), Direct3D 12 if Vulkan fails or as chosen in Display > Graphics driver. Direct3D 12 that draws nothing falls back to Vulkan, and any difference or error to the CPU |
| Sound board (68000, two SCSPs) | Working: against the reference's on the same inputs, every song of the sound test within 0.2 dB of it in each band over the song (MAME's SCSP, with the reference's VF3 tunings: its timers, FM depth and pitch LFO depth), the voices bit-identical |
| Render scale up to 6x, antialiasing, widescreen and ultrawide, smooth motion | Working. Widescreen: the fights see more to the sides, and the stages' backgrounds carry on from the game's own panoramas; the character select and the stage screen fill the sides too, made from their own background (4:3 with bars only when the picture is 4:3) |
| Menu, keyboard and gamepads, two players, the arcade's settings, screen filters | Working |
| Portable mode, your own ROM folder | Working |
| macOS, Windows, Linux / Steam Deck | macOS (Apple silicon) and the Steam Deck: the downloads working, a steady 60 pictures a second on the Deck; Windows tested under Wine; Intel Macs not yet tried (the Mac build is universal) |
| Online play | Experimental: rollback netplay with room codes, no setup (see [Online play](#online-play-experimental)) |
| Virtua Fighter 3 Team Battle (`vf3tb`) | Working, online too (see [Team Battle](#team-battle)) |
| Practice mode (menu > Practice): a dummy to train on, recordings, input display, damage, hitboxes | Working (new), offline only: see [Practice](#practice) |

Please report anything that looks or plays differently from the arcade in
[Issues](https://github.com/mr-finster/vf3-recomp/issues), with the `log.txt` from the game's data folder.

Known issues: Shun's stage water is the game's own low-resolution
2D art up close.

Known differences from the reference's pictures: textures far away are softer (the Real3D's own mipmap level choice,
as Supermodel's New3D documents it, where the reference build used OpenGL's).

## Practice

<p align="center">
  <img src="https://raw.githubusercontent.com/mr-finster/vf3-recomp/media/v1.0.0/practice.jpg" alt="Practice in Virtua Fighter 3 Recomp: the input display on the left, and a hit's damage with the rule behind it" width="800">
</p>

**Practice**, on the menu's main page, is a fight against a dummy in Revision D or Team Battle, with no clock or
rounds, its energy filled again as soon as a combo is over. The dummy can stand, crouch, guard (low, or high and
low), guard then counter with a move you choose, or play back what you record on it (**Record dummy**, up to 10
seconds, 3 recordings kept, one of them or a random one each time round).

Its tools: the **input display** (yours and the dummy's, with how many frames each was held), each hit's **damage**
with the rule behind it from the game's own damage routine (Counter, Body +25%, Dodge +25%, Crouching +12.5% and
the rest), a combo's hits and total, **Counter hit**, **Hitboxes** (the game's own collision spheres over the
fight), the dummy's fighter and the stage. Start in a Practice fight puts both fighters back where the fight began.
Practice is offline only.

<p align="center">
  <img src="https://raw.githubusercontent.com/mr-finster/vf3-recomp/media/v1.0.0/hitboxes.jpg" alt="Practice with Hitboxes on: the game's collision spheres drawn over both fighters" width="800">
</p>

<p align="center">
  <img src="https://raw.githubusercontent.com/mr-finster/vf3-recomp/media/v1.0.0/practice-menu.jpg" alt="Practice's menu: the dummy, recordings, Counter hit, Hitboxes, the dummy's fighter, the stage and the displays" width="800">
</p>

## Play

### What you need

| System | Minimum | Recommended |
| --- | --- | --- |
| Windows 10 or 11 (64-bit) | A 4-core processor (a Ryzen 3 3200G), a GeForce GTX 1050 or similar | A 6-core processor from 2018 or later, a GeForce GTX 1060 or Radeon RX 570 |
| Linux (x86-64) | The same, with a Vulkan driver | The same, with a Vulkan driver |
| Mac (Apple silicon) | Any M1 | Any M1 or newer |
| Mac (Intel), macOS 11+ | A quad-core Core i5 or i7 | A 6-core Core i5 or i7 with Radeon graphics |
| Steam Deck | Any model, Render scale 1x or 2x | Any model, Render scale 2x, antialiasing off |
| Linux on ARM (ARM64) | Faster than a Raspberry Pi 5, which is likely to run below full speed | An 8-core board with a Vulkan driver |

**Minimum** plays at full speed most of the time at 1x, and can dip on the heaviest stages. **Recommended** is for a steady 60 at 4x (2x on the Steam Deck). Every system needs 4 GB of memory and about 500 MB of free space with Team Battle.

The graphics card needs Vulkan or Direct3D 12 (Metal on a Mac). Without them the processor draws the 3D (Display > Quality > 3D renderer: CPU), which is much slower.

The Ryzen 3 3200G comes from a player's logs and the Steam Deck from our own tests. The rest are estimates, so please tell us how yours runs.

### Download

| System | Download |
| --- | --- |
| macOS 11+ (Apple silicon and Intel) | `VirtuaFighter3Recomp-mac.zip` |
| Windows 10 or 11 (64-bit) | `VirtuaFighter3Recomp-windows.zip` |
| Linux / Steam Deck (x86-64) | `VirtuaFighter3Recomp-deck.tar.gz` |
| Linux on ARM (ARM64: a Raspberry Pi 5; Ubuntu 22.04, Debian 12, Raspberry Pi OS bookworm or newer), unpacked and run as the x86-64 Linux one | `VirtuaFighter3Recomp-linux-arm64.tar.gz` |

**Mac and Windows**

1. Unzip it (Mac: move **Virtua Fighter 3 Recomp** to Applications; Windows: the VirtuaFighter3 folder anywhere, not inside Program Files).
2. Open it (Windows: `VirtuaFighter3.exe`).
3. Choose your `vf3.zip` when it asks. A copy is kept, so you only do this once.

**Steam Deck**

1. Copy the download to the Deck (e.g. Downloads) and unpack it there: in Desktop Mode, right-click it in the file
   manager > Extract > Extract archive here. (Unpacking on Windows, or copying the folder through a USB stick, can
   lose the files' permissions, and then nothing launches.)
2. Put your `vf3.zip` in the `VirtuaFighter3/roms` folder.
3. Desktop Mode: Steam > Games > Add a Non-Steam Game to My Library > Browse, set the file type filter to "All
   files", pick the `vf3` file in the VirtuaFighter3 folder, Add Selected Programs. In its Properties, set Start In
   to the VirtuaFighter3 folder (e.g. `/home/deck/Downloads/VirtuaFighter3/`), and under Compatibility leave "Force
   the use of a specific Steam Play compatibility tool" off: it's a native Linux game, and Proton stops it launching.
4. Back in Game Mode, launch it from your Library with the default Gamepad layout.

The Windows download also runs on the Deck under Proton (add `VirtuaFighter3.exe` instead, with Proton forced on),
but the native Linux build above is the one to use. The Deck package also keeps a copy of your `vf3.zip` in your
user data folder, so an update unpacked into a new folder doesn't ask for it again.

On another x86-64 Linux PC: unpack it anywhere, put `vf3.zip` in its `roms` folder and run `VirtuaFighter3.sh`.

**Portable mode (the default):** on Windows and Mac the game keeps everything in its own folder: settings, saves,
screenshots, `log.txt` and the copy of your `vf3.zip` (in a `roms` folder there). On Windows that's the folder with
`VirtuaFighter3.exe`; on a Mac it's the folder the app is in (the download's "Virtua Fighter 3 Recomp" folder: move
the whole folder, to Applications or anywhere). To keep your settings when you update, unzip the new version over the
old one, or copy them across.

- **Coming from an earlier version:** the first time the game starts in its own folder, it copies your settings and
  saves there from your user data folder (`%APPDATA%\Virtua Fighter 3 Recomp`, `~/Library/Application Support/Virtua
  Fighter 3 Recomp`), and says so once. The originals stay where they were. Your `vf3.zip` isn't copied: the game
  reads it from there. Screenshots and old logs stay there too.
- **When the game's folder can't be used,** it uses your user data folder instead, as earlier versions did, and says
  why once (and in `log.txt`). That happens when it can't write there (a read-only drive, or Program Files), when it's
  in a system folder (Windows, a temporary folder, or `/Applications` itself: give the app a folder of its own there),
  and when a Mac app hasn't been moved since it was downloaded (macOS runs a hidden copy of it until you move it with
  the Finder).
- **Your choice:** a file named `userdata.txt` next to the program (or in the folder above it) keeps everything in your
  user data folder, as earlier versions did. A `portable.txt` there keeps everything in the game's folder whatever
  happens, and nothing anywhere else. An empty file will do for either.
- **Linux and the Steam Deck** work as before: the Deck package keeps everything in its own folder, and other builds
  use `~/.local/share/Virtua Fighter 3 Recomp`.

**Your own ROM folder** (e.g. Batocera's `/userdata/roms/ports/vf3`, or any folder an update won't touch): start the
game with `--roms <folder>` (or `--roms=<folder>`), set the environment variable `VF3_ROMS`, or add
`roms_folder = <folder>` to `settings.ini`; the command line wins, then `VF3_ROMS`, then `settings.ini`. `~` is your
home folder, and a relative path in `settings.ini` is from its folder. The game looks there first for `vf3.zip` and
only reads it (no copy is kept anywhere else); `log.txt` names the folder it used. If the zip isn't there, the log
says where it looked and the game carries on as without the option; a zip you then choose with the file picker is
copied into your ROM folder, so the next start finds it there. Examples: Windows `VirtuaFighter3.exe --roms "D:\ROMs\vf3"`;
Mac `open "Virtua Fighter 3 Recomp.app" --args --roms ~/ROMs/vf3`; Linux / Batocera
`./VirtuaFighter3.sh --roms /userdata/roms/ports/vf3`.

> [!NOTE]
> The Mac and Windows builds aren't signed. On macOS, open it once, close the message, then System Settings >
> Privacy & Security > Open Anyway. On Windows, if SmartScreen warns, choose More info > Run anyway.

## Controls

Change them in the menu (<kbd>Esc</kbd>, or View / Select on a pad).

| Key | Does |
| --- | --- |
| <kbd>↑</kbd> <kbd>↓</kbd> <kbd>←</kbd> <kbd>→</kbd> | Player 1: move |
| <kbd>Z</kbd> <kbd>X</kbd> <kbd>C</kbd> <kbd>V</kbd> | Player 1: guard, punch, kick, escape |
| <kbd>1</kbd> | Player 1: start |
| <kbd>I</kbd> <kbd>J</kbd> <kbd>K</kbd> <kbd>L</kbd> | Player 2: move |
| <kbd>B</kbd> <kbd>N</kbd> <kbd>M</kbd> <kbd>,</kbd> | Player 2: guard, punch, kick, escape |
| <kbd>2</kbd> | Player 2: start |
| <kbd>5</kbd> <kbd>6</kbd> | Coins (Arcade play style) |
| <kbd>Esc</kbd> | The menu (a pad: View, L3 + R3, or the touchpad's click) |
| <kbd>P</kbd> / <kbd>F3</kbd> | Pause / reset |
| <kbd>F5</kbd> / <kbd>F6</kbd> | Render scale / picture shape |
| <kbd>F11</kbd>, <kbd>F</kbd> or <kbd>Alt</kbd>+<kbd>Enter</kbd> | Fullscreen |
| <kbd>F9</kbd> | The frame rate and timings in the title bar |
| <kbd>F12</kbd> | A screenshot of the picture (in the Screenshots folder) |
| <kbd>Tab</kbd> (held) | As fast as it goes |
| <kbd>F2</kbd> / <kbd>9</kbd> | The arcade's test and service buttons (in its test menu, Down and Start do too) |
| <kbd>F4</kbd> | Free camera (see below) |

Gamepads: d-pad or left stick, X guard, A punch, B kick, Y escape, LT guard + punch, RB punch + kick, LB guard + kick,
RT all three, Start. The menu: View (tapped), L3 + R3, or the touchpad's click (View + Start too). View + LB: render
scale; View + RB: picture shape. For Arcade play on a pad, set a Coin button in Controls.

Arcade sticks the game doesn't know (DirectInput sticks such as HORI's Virtua Stick High Grade or the Astro City
Mini) get a fighting stick's layout; Controls > Player 1 (or 2) > Set up buttons sets theirs by pressing each in turn. A
`gamecontrollerdb.txt` (SDL's mappings) in the data folder or beside the program is read too.

### Free camera

Fly a camera around the fight: <kbd>F4</kbd>, on a pad View (Back / Select) + R3, or Display > Free camera. It starts
at the game's camera; the game goes on (or stays paused with <kbd>P</kbd> while you fly), only the picture changes, and
the HUD is hidden. Not while playing online yourself (watching a match, yes). Off at each start. The sky is the stage's own
backdrop wherever you look (the game's map of it: on most stages it comes round four times a turn, as it does for the
game's own camera), with the game's plain colour above and below it.

| Keyboard and mouse | Pad | Does |
| --- | --- | --- |
| Mouse, or the arrows | Right stick | Look |
| <kbd>W</kbd> <kbd>A</kbd> <kbd>S</kbd> <kbd>D</kbd> | Left stick | Move, strafe |
| <kbd>E</kbd> / <kbd>Space</kbd>, <kbd>Q</kbd> / <kbd>Ctrl</kbd> | RT, LT | Up, down |
| <kbd>Shift</kbd> (x4), <kbd>Alt</kbd> (x0.25) | L3 held (x4) | Faster, slower while held |
| Mouse wheel | LB, RB | Base speed down, up |
| <kbd>R</kbd> | Y | Back to the game's camera |
| <kbd>F4</kbd> | View + R3 | Leave |

## Menu

- **Resume** and **Quit**.
- **Display:** three pages, each shown on its row with what it's set to, and the free camera's On / Off:
  - **Picture:** picture shape (fit the window, 4:3, 16:10, 16:9, 21:9), window size, fullscreen and (on Windows)
    fullscreen mode, the HUD, Show FPS.
  - **Quality:** render scale (up to 6x), antialiasing (2x, 3x), the 3D renderer and (on Windows) the graphics
    driver, background filter, distant textures (sharp, or as the arcade's), smooth motion, V-Sync, frame limit.
  - **Screen filter and colours:** screen filter (scanlines, CRT), CRT colours (an arcade monitor's, as
    Supermodel's presets), brightness, gamma.
  - **Free camera** (see [Free camera](#free-camera)).

  **Window size** makes the window a whole multiple of the arcade's 384 lines (1x 512 x 384 for the 4:3 picture,
  2x 1024 x 768, up to 4x: as many as your screen holds; a wider picture shape makes it as wide as the shape), each
  arcade line that many of your screen's: Render scale 1x with Window size 1x shows the arcade's 384 lines one to one,
  Window size 2x with Render scale 1x doubles each of them. It's for playing in a window (fullscreen keeps it for
  when you're back in one), sized in the window's pixels on a Mac's Retina screen too, and resizing the window by hand
  sets it back to **Free**. The window's size, place, maximised and fullscreen are remembered from one start to the
  next (handy for capturing it in OBS).
  On Windows, fullscreen is a borderless window over the screen (a line taller than it, so no graphics driver takes
  it for a game's own fullscreen): switching to fullscreen froze on AMD cards in the driver's exclusive fullscreen
  (issue #7). **Fullscreen mode** (Windows only) switches to **Standard**, the old way, as does
  `fullscreen_exclusive = 1` in settings.ini. A Mac (its green button too), Linux and the Steam Deck keep the system's
  own fullscreen (`fullscreen_window = 1` gives them the borderless window).
- **Sound:** volume, and the music's and the effects' own volumes.
- **Game:** play style (PC: no boot screen, always free play; Arcade: the boot, coins and credits, its coin settings kept for it), reset, and **Version**: Virtua Fighter 3 or Team Battle (it asks first: the game restarts), or **Add Team Battle** while it has only one, and **Check for updates** (On by default: once a day at the start the game asks GitHub whether a newer release is out; if one is, the menu says "Version X is out" with **Get it**, which opens its release page in your browser. It only checks and tells, never downloads or installs anything; Off makes no request at all).
- **Arcade settings:** difficulty, rounds to win, energy, stage select between two players, demo sound, country, and
  the arcade's own service menu (its other settings, sound test, bookkeeping). A change restarts the game. Online
  matches are always first to 3, whatever the rounds to win (vs player) here.
  **Stage select** has the arcade's own options by name: **Off** (each two-player match on the game's next stage,
  starting from a random one) or **Challenger** (the challenger picks the stage, so on every rematch
  the loser picks, as Japanese arcades had it; the stage's Dural version: hold Start and press Guard, Menu > Cheats > Dural's stage, on by default). Team Battle also lists **Variable** and **Full**, the arcade's own, not yet known (no stage screen seen between two players).
  **Stage select**'s Variable and Full were never seen to show a stage screen between two players. **CPU opponents'
  order** is offline only: online never plays the computer.
  **Debug mode** (issue #37, offline only): the arcade's hidden debug mode without its code: the CPU load, polygons, hits and damage on the screen; in a fight, P2 Guard held and P2 Start pause the game, P1 Start then runs a frame at a time, P1 Start with P2 Start held goes on.
- **Controls:** each player's pad, keys and buttons (a key for two or three buttons at once: Button combinations, on the keys' page).
- **Online:** a random opponent, host a match, join one, play by address, your name, input delay, the connection display (see below).
- **Cheats:** **Dural on the select** and **Dural's stage** (see [Dural](#dural)).

The settings stay as you set them, as in Virtua Fighter 1 and 2 Recomp: if the computer can't keep up at a render
scale, choose a lower one (F5).

## Team Battle

Virtua Fighter 3 Team Battle (MAME's `vf3tb`, 1997), three fighters a side, plays too. Either zip works:

- **Have both?** Put `vf3tb.zip` beside your `vf3.zip`. Menu > Game > **Version** switches between them (it asks
  first: the game saves and starts again in the other). Each keeps its own rankings and arcade settings.
- **From a command line or a launcher:** `--game vf3` or `--game tb` starts Revision D or Team Battle for that run,
  whatever Menu > Game > Version remembers (it isn't saved: the next start without it plays the remembered one).
- **Only `vf3.zip`?** Menu > Game > **Add Team Battle** asks for your `vf3tb.zip`, copies it beside `vf3.zip` and
  starts Team Battle. A split `vf3tb.zip` (only Team Battle's own ROMs) works beside `vf3.zip`; MAME's full one works
  on its own.
- **Press Start in a fight** to change the camera: the normal view, close behind your opponent, high behind you, and
  from above (Team Battle's own feature).
- **1 vs 1 or 3 vs 3:** Menu > Game > **Team Battle mode** is what Start begins (hold Up as you press Start for
  3 vs 3 instead, or Down for 1 vs 1). A player joining plays the mode already on, and the intro follows it as the
  arcade's does (its sunset in 3 vs 3).
- **Online:** Team Battle plays only Team Battle (and Virtua Fighter 3 only Virtua Fighter 3).
- **The CPU's teams** are new each time you play: the game's random numbers start somewhere new at each launch,
  as on a cabinet that's been on all day.

## Dural

Menu > **Cheats** > **Dural on the select**: the boss, in a 13th spot past Kage, for either player (right from Kage,
or left from Akira; Start held for her other colours). Her own picture on the grid and her profile, in both games.
The arcade froze with her on Akira's stage: fixed here. Changing it restarts the game.

Online, Dural is on the select for both players when either of them has her on (the other just sees her spot and
needn't pick her; said as the match starts: Dural on, yours, theirs or both), so it no longer splits players. Against
an older version, the match plays that version's choice (Revision D's from before v0.1.15-alpha's 2 Nov update, with her older
patches, still only meets the same version). Against v0.1.16-alpha she's on too, played that version's way on both
sides (said as "Dural on (older version's)"): two Durals' reflection as it was there, the gold 1P / chrome 2P glitch
fixed in v0.1.17-alpha (issue #23) only between two players of v0.1.17-alpha or later.

Menu > **Cheats** > **Dural's stage** (issues #22, #36, #50): on the stage screen (Stage select: Challenger), a way to
get a stage's Dural version every time. The arcade gives it only to the picker holding Start at the right second of the
screen's timer (a count kept since power-on decides which), so its own trick (Start held while confirming, or till the
timer runs out) gives Team Battle's VF3 version of the stage most times and the Dural one about 1 time in 17. The ways:

- **Start + Guard / Punch** (#36; on by default from v0.1.23-alpha, and what v0.1.22-alpha's Start + any button became):
  hold Start and press Guard for the Dural version, Punch for the VF3 version every time (the press is held for you, at
  most about a second, past the one second that would have made it Dural's); a button alone, or Start with Kick or
  Escape, is the plain stage (Start let go for you first). Start held till the timer runs out stays the arcade's.
- **Guard**, **Punch**, **Kick** or **Escape** (as v0.1.16 to v0.1.21 had Guard): confirm with that button, Start held
  or not, for the Dural version. The other buttons and Start stay the arcade's: hold Start and confirm with another
  button for the VF3 version (or Dural's, by the arcade's luck), or hold it till the timer runs out.
- **Off**: the arcade's own (a settings.ini from before v0.1.23-alpha had Off as no setting at all: it's on once).

For the Dural version the cheat holds Start for you and makes the pick at the right second. Offline that's at once, every
time (the count set for the second it is). Online it's only your inputs, so your opponent needs nothing (any version)
and sees the same stage: the pick waits for the right second, up to about 12 s, counted down on the stage screen
("Dural's stage in 7"), and about a third of the Dural picks have no second left for it: the stage is then the
arcade's (the screen says so). The arcade's stage screen never gives the Dural version of two stages, the cave and Aoi's river, and the
cheat leaves those to the game too (issue #36), but for Team Battle's cave: its VF3 version, which the cheat picks
there, looks the same as its Dural version. (The 1 vs 1 opening's daytime Great Wall is the Great Wall's VF3 version, the
one Start gives; the stages the screen never offers, two test rooms and a second subway, only a change to the game's
memory could give, never a player's buttons, so online they'd need both players' games to agree: none of the ways offers
them.)

## Online play (experimental)

Rollback netplay, as modern fighting games have it: your own inputs show at once (after the input delay), and the
game quietly corrects the moment your opponent's arrive. Both players need **the same online version** (every release
from v0.1.7-online-preview on plays the others, until one changes the game: its notes will say; a build of your own
between releases plays only the same build) and **the same
`vf3.zip`**; it tells you if not. Matches always play the PC way, free play, with the
host's arcade settings (rounds, difficulty, energy). The stage is the game's own next one, as on an arcade cabinet
that's been on all day: a random one for the first match, the game's order after it (or picked: **Stage select**,
below). Each player uses their own Player 1 controls.

**Stage select** (Online > Settings): On (the default) plays the arcade's stage screen (Challenger): the challenger
picks the stage, so on every rematch the loser does. Off plays as above. This version turns it on once for everyone,
at its first start; turned off after that, it stays off. It no longer splits players: a match plays
the host's choice, and so does Team Battle's 1 vs 1 or 3 vs 3 (Dural: on when either player has her on; each player
is told the match's settings as it starts). Random and room codes meet everyone on this version whatever their
settings, and older versions' players this one can play their way. Against an older version the match plays that version's settings, when this one has
them. It can't change while you're hosting, joining or playing.

**Online matches are always first to 3**, as SEGA's tournaments and Japan's arcades play, whatever either player's
Menu > Arcade settings > **Rounds to win (vs player)**, which is for playing offline. The host's game sets it for the
match, so it's first to 3 against an older download of v0.1.15-alpha too when this one hosts.

**A random opponent:** Menu > **Online** > **RANDOM**. It finds whoever else is looking, the nearest first (the
best connection), and widens the search the longer you wait; **Stop** gives up. Play solo while you wait: the match
takes over once it's found. After the match, **New opponent** looks again.

**With a friend, by room code (anywhere: no setup, nothing to forward):**

1. Both: Menu > **Online**. The first time, it asks your name (up to 10 letters, shown under your energy bar,
   with your country's flag).
2. One player: **Create room**: a name, **Listed in Rooms** (On: anyone can see it in the Rooms list and join; Off:
   only players with its code) and the room's rules (it starts with the ones you used last). The room's page shows its
   code, like `FR7-W25`: **Copy code** puts it on the clipboard, send it to your friends.
3. The others: **Enter code** and type or paste it (it joins by itself at the 6th letter), or **JOIN** on the room's
   row in the Rooms list.
4. The first one in plays the room's creator at once. Everyone after waits in **the line**: **WATCH** on the room's
   page shows the match on. The room's page (Online, while you're in the room) shows the table, the winner's wins in a
   row, the room's rules and the line in order, the same for everyone, with READY or AWAY by each name. Alone in the
   room, it says Waiting for a challenger.

On a controller the code and name screens show letters to pick with A (X deletes, Y pastes); on a keyboard just type.

- **The winner stays on**, their wins in a row shown over their energy bar ("2 WINS"); the winner's ending (KO,
  replay, win pose) plays out, then the loser goes to the back of the line. While a match is on, the next one sees
  **YOU PLAY AFTER THIS MATCH**; when it ends, **GET READY** counts 3 and seats them by itself. **READY NOW** sits
  down at once; **SKIP THIS TURN** (the menu) lets this turn go to the next one, keeping your place (AWAY). Two who couldn't connect twice in a
  row aren't seated together again for a few minutes.
- **READY: ON / OFF** on the room's page: Off (AWAY) keeps your place while the others play; On again and you play
  next. If nobody in the line is READY, the two at the table play on (the loser presses Start for a rematch).
- **LEAVE LINE** keeps you in the room, watching; **JOIN THE LINE** puts you back at the end. **LEAVE ROOM** leaves
  it: the room carries on without you, its creator too. The creator has **ROOM SETTINGS**: Listed in Rooms, Winner may
  change side, Winner may change character, Dural, Random and custom fighters, Players in the room, Challenger picks
  the stage, and **Close the room**. A change counts from the next pair seated.
- **Rooms hold on.** If the online service restarts, the room and everyone's place in it are still there a moment
  later. If your game crashes, start it again within 30 seconds and enter the same code: you get your place back.
- A room needs v0.1.23-alpha or later on both sides: a friend on an older version who's given its code is told to get
  the newest. **RANDOM** (Quick match) plays everyone. There, whoever loses is told to press Start for a rematch (as
  in the arcade, the winner plays on against the computer until they do).

The games connect to each other directly whenever they can; when a network won't let them (phones' 5G, some
office, school and hotel networks), the match goes through a relay (Cloudflare's) instead, automatically. The
connection display says RELAY then (DIRECT otherwise). The room code only finds the other player: no game data goes through the
lobby. The flags are the countries Cloudflare places each player's connection in (a VPN shows its own).

**Play by address (the same network, or a VPN like Tailscale: no online service):** Menu > Online, then **Play by
address** beside Settings. One player picks **Host by address** (it shows this PC's addresses, one for each network it's on, with the network adapter's name:
give the other the one on the network you share, for example a Wi-Fi Direct hotspot's), the other
**Join by address** and types it. **Port** sets the port (7700 unless you change it). From a command line or a
launcher: `--host` (and `--port N`), or `--join ADDRESS` (with `:PORT` if not 7700), starts it as the game opens.

**If it won't connect**

- The Online screen says what went wrong in plain words, under **Couldn't connect**, and which step it got to:
  check the code, and that the host is still hosting (a room closes when the host stops). **Try again** goes again.
- **Firewalls:** the first time you host, allow the game when asked. Windows: if you dismissed it, Windows Security >
  Firewall > Allow an app, tick Virtua Fighter 3 Recomp for **Private and Public**. Mac: System Settings > Network >
  Firewall > Options: allow it; each new version of the (unsigned) Mac app may need allowing again. Also System
  Settings > Privacy & Security > Local Network: on.
- Hotel, school and public Wi-Fi often keep devices on the same network from seeing each other: the match goes
  through the relay instead, by itself.

**For the smoothest match**

- A cable beats Wi-Fi. **Steam Deck:** turn off Wi-Fi power management (Settings > System > Developer Mode on, then
  Settings > Developer > Enable Wi-Fi power management off): it holds packets back in bursts.
- **Input delay** (Online > Settings): Auto uses as little as it can (none on a LAN, 1 frame almost anywhere else)
  and accounts for slower machines: each side tells the other how much rollback it can run without a hitch (a Steam
  Deck in a fight: none), and the other side's delay covers the rest, so neither side stutters. It keeps the game at
  full speed against a far opponent with more delay instead (up to 15 frames). A short burst of ping is left to rollback; a delay raised for a
  longer spell comes back down a frame a second once it's over.
  Or set 0 to 10 yourself: higher means fewer corrections, lower a quicker response.
- **Connection display:** On shows the other player, the ping, the input delay, the rollback and DIRECT or RELAY at
  the bottom of the screen (the game's own bars and time are at the top), each in a cell of its own that doesn't move
  as the numbers change (the dot green, yellow or red); Detailed adds a row: the jitter, the average rollback, how far
  ahead your side runs and each frame's cost. Under about 100 ms ping plays well; past ~250 ms the delay rises to keep
  the game at its full speed.
- **Random: max ping:** Any, or 80 to 250 ms. A random opponent's ping is measured as you connect, before the match
  starts; over your limit, the game leaves and looks for someone else (and the two of you aren't matched again for 10
  minutes). Room codes and addresses play whatever the ping.
- **Match found chime:** On (the default) plays a chime when an online match is found, and the game's window flashes in
  the taskbar or the Dock if it isn't the one in front, so you can wait for an opponent in another window.

**Good to know**

- The menu doesn't pause a match (it goes on behind it, your inputs off). Leaving a match tells the other player.
- Your opponent can see your IP address, as in any direct peer-to-peer game (and a friend by code your local network's, in case you share one; a random opponent never gets that). **Hide my IP address** (Menu >
  Online > Settings) sends matches through the relay instead, so they see only Cloudflare's: it adds a
  little ping (more on the same network), so it's off unless you want it.
- Not yet: spectating, replays, rematch without reconnecting.

**Reporting a problem:** please include **both players'** `log.txt` (and `log.1.txt` if the game's been opened again
since: the last 3 runs' logs are kept as `log.1.txt` to `log.3.txt`; the game's data folder: Windows and Mac the
game's own folder (or, if it can't use it or a `userdata.txt` says so, `%APPDATA%\Virtua Fighter 3 Recomp` or
`~/Library/Application Support/Virtua Fighter 3 Recomp`), Steam Deck / Linux the game's own folder or
`~/.local/share/Virtua Fighter 3 Recomp`), what each is playing on, Wi-Fi or cable, and the ping shown.

## How it works

The recompiler (`src/rec`) finds the PowerPC program's code with an address map (`src/rec`: where the functions
start and where the indirect jumps lead, addresses only, no bytes from the ROM), made from coverage runs of the
reference, and turns it into native code with SLJIT as the game starts; the interpreter (`src/ppc`) is kept for
checking and for any code the map missed. Around it, this port's own code runs the rest of the Model 3 board (the
memory map, IRQs, the SCSI controller's DMA, the tile generator, the Real3D's scene builder and its CPU
rasteriser), and MAME's code the sound board's 68000 and SCSPs. The SDL 3 host puts the picture together, scales
and shapes it, and fills in the pictures between the arcade's 57.5 frames a second for smooth motion, by blending
the 3D models between frames.

The 3D can also be drawn on the GPU (`src/gpu`, SDL_GPU: Metal on a Mac, Direct3D 12 or Vulkan on Windows and
Linux): the CPU's polygons, prepared as for its own rasteriser, are drawn by the GPU with the CPU's shading in the
same layers and passes, put together with the 2D on the GPU and never read back. As the game starts it compares the
GPU's picture of the game's own scene with the CPU's, and keeps the GPU only if they match; any error later, and it
uses the CPU for that run. Auto (the default) uses the GPU once it has passed, unless the GPU is itself drawn by the
CPU (a machine with no graphics driver), where the CPU's own renderer is faster.

## Repository layout

| Path | Contents |
| --- | --- |
| `src/ppc` | the PowerPC 603e interpreter |
| `src/rec` | the recompiler (SLJIT) and the address map it starts from (addresses only) |
| `src/core` | the shim MAME's CPU cores and disassemblers compile against |
| `src/machine` | Model 3 Step 1.0: memory map, IRQs, the 53C810's DMA, JTAG, EEPROM, inputs, the ROM set |
| `src/video` | the tile generator, the Real3D's scene builder, smooth motion's in-betweens and the CPU rasteriser |
| `src/gpu` | the Real3D on the GPU (SDL_GPU), its HLSL shaders (`r3d.hlsl`) and their compiled forms (`r3d_shaders.h`) |
| `src/sound` | the sound board: MAME's SCSP and its DSP, with MAME's 68000 in `third_party/mame` |
| `src/host` | the SDL 3 game: window, input, pacing, the GPU compositing, settings, the RmlUi menu |
| `assets/` | the app icon, the menu (`ui/`) and its fonts |
| `third_party/` | MAME's 68000 and SCSP, SLJIT, RmlUi (`third_party/README.md`) |
| `tools/recomp` | the address map's maker (from coverage runs) |
| `tools/ref` | the instrumented reference build (Supermodel with coverage, input scripts and state dumps) |
| `tools/gpu/shaders.sh` | compiles `r3d.hlsl` into `r3d_shaders.h` (DXC and SPIRV-Cross) |
| `tools/*.cpp`, `tools/*.py` | the headless runner (`vf3run`), the lockstep checker (`vf3lock`), the state comparison |
| `tools/mac`, `tools/win`, `tools/deck`, `tools/release` | the release packages and their licence notices |
| `tools/site` | the download page |

## Run it yourself

Needs a C++20 compiler, zlib, SDL 3.4 and FreeType (Mac: `brew install sdl3 freetype`; Linux: from source or your
distribution). The tools need only a C++20 compiler and zlib.

```
make                    # build/bin/vf3 (the game), vf3run and vf3lock (the tools)
build/bin/vf3 path/to/vf3.zip
```

The release packages: `tools/mac/package.sh` (Mac), `tools/win/build.sh` (Windows, cross-compiled with MinGW-w64),
`tools/deck/build.sh` (Linux / Steam Deck: x86-64, in Valve's Steam Runtime container).
`tools/release/licenses.sh` gathers the third-party notices they carry. The GPU's shaders are compiled into
`src/gpu/r3d_shaders.h` (committed) by `tools/gpu/shaders.sh`.

- `vf3run <vf3.zip> --script FILE [--rec] [--state FILE] [--shots DIR] [--wav FILE]`: the game headless, with an
  input script (the reference build's format, `src/host/input_script.h`), writing the CPU's state after every
  frame (for `tools/statecmp.py`), screenshots and the sound.
- `vf3lock <vf3.zip> --script FILE`: the interpreter and the recompiled code side by side, compared after every
  frame.
- `tools/ref/`: the instrumented reference build, run hidden. `docs/` has each step's record.
- The game itself: `VF3_HIDDEN=1 VF3_QUIT_AFTER=N` and the other `VF3_*` variables listed at the top of
  `src/host/main.cpp`.

## How it's made

Made with the help of AI coding tools. Every build is checked: the recompiled PowerPC program runs side by side with
the interpreter, which matches the Supermodel reference frame for frame, and the pictures and sound are compared with
the reference's.

The whole story, with how the AI-assisted work was organised and checked: [docs/HOW-IT-WAS-MADE.md](docs/HOW-IT-WAS-MADE.md).

## Other games on this port

Fighting Vipers 2 (Model 3 Step 2.0, 1998) runs on a fork of this port, with Virtua Fighter 3 kept identical:
[penpenlovesrei-dotcom/vf3-recomp](https://github.com/penpenlovesrei-dotcom/vf3-recomp/tree/fv2) (its
`docs/step2-fvipers2.md` has what Step 2.x needed; #4).

## Credits

Built on MAME's work: the 68000 core (Olivier Galibert), the SCSP and its DSP (ElSemi, R. Belmont) and the Model 3
sound board's design (R. Belmont, Ville Linde), as Virtua Fighter 2 Recomp has them (`third_party/mame/README.md`
lists the files), all BSD-3-Clause. Supermodel (Bart Trzynadlowski, Ian Curtis, Nik Henson and others) was read as
documentation of the Model 3 and its Real3D, and was the reference everything was checked against; none of its code
is in this one, but its settings for Virtua Fighter 3's sound (the SCSP's timers counted at the samples, its FM and
pitch LFO depths) and its CRT colours (Dan Mons' colour_matrix_adaptations) are followed. Also SLJIT (Zoltan Herczeg, BSD-2-Clause), RmlUi (MIT), SDL 3 (zlib), FreeType (FreeType License),
zlib, the Barlow Condensed font and, for the menus' Korean, Japanese, Chinese and Cyrillic, Noto Sans (all SIL Open
Font License).

Virtua Fighter 3 is SEGA's. This project is not affiliated with or endorsed by SEGA.

## Licence

MIT for this project's own code: see [LICENSE](LICENSE). Code from MAME keeps its BSD-3-Clause licence and notices;
the rest of `third_party/` keeps its own (`third_party/README.md`), and the fonts (Barlow Condensed, Noto Sans, JetBrains
Mono: `assets/fonts/README.txt`) the SIL Open Font License. The app icon (`assets/icon/`, drawn by `tools/release/make_icon.py`) is by Mr Finster under
[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).

## Support

If you enjoy it, you can [buy me a coffee](https://buymeacoffee.com/mrfinster).
