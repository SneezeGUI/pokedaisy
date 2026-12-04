# PokeDaisy Linux

`pokedaisy-linux` is an SDL2 frontend for the PokeDaisy libretro cores. It links no emulator: it loads the core for
the ROM from its own folder. It uses `pokedaisy_gba_libretro.so` for `.gba` (armGBA, `libretro/armgba/`),
`pokedaisy_gbc_libretro.so` for `.gb` / `.gbc` (mGBA, `libretro/`), or `pokedaisy_ds_libretro.so` for `.nds`
(DSperate, `linux/libretro-ds/`), and shows what the core draws. So the companion,
the HUD, the quick menu (PC, FLY, TAKE OFF, FLASH, REPEL, BIKE, WILD ENCOUNTERS), EXPAND, ZOOM and every companion setting are the cores'
own, the same as on any other frontend, and a change to them reaches this executable with the next core build.

The host owns what a frontend owns: input, sound, pacing, the battery save and its backups, save states,
fast-forward, rewind, independent CPU display effects, built-in borders, per-ROM cheats and the game list.

The step-by-step install guide for players is [INSTALL.md](INSTALL.md), in every language the app has: [日本語](INSTALL.ja.md),
[한국어](INSTALL.ko.md), [Français](INSTALL.fr.md), [Deutsch](INSTALL.de.md), [Italiano](INSTALL.it.md),
[Español](INSTALL.es.md), [Português (Brasil)](INSTALL.pt-br.md), [Português (Portugal)](INSTALL.pt.md). It's made from the
manual's `docs/manual/linux-install.md` and its translations (also on pokedaisy.com/docs/linux-install/) by
`website/scripts/install-guides.mjs`: edit the manual, then run that.

## Native build

Requires C11, CMake 3.18+, SDL2 development headers / library, libdl, Python 3 for tests. Put the three cores beside the binary, or point `POCKET_CORE_DIR` at them.
On Ubuntu 22.04:

```
sudo apt-get install cmake build-essential libsdl2-dev zlib1g-dev python3
git submodule update --init third_party/mgba third_party/armgba third_party/zlib
git submodule update --init --recursive third_party/dsperate-lr
cmake -S libretro -B build/gbc -DCMAKE_BUILD_TYPE=Release && cmake --build build/gbc --target pokedaisy_gbc_libretro
cmake -S libretro/armgba -B build/gba -DCMAKE_BUILD_TYPE=Release && cmake --build build/gba --target pokedaisy_gba_libretro
cmake -S linux/libretro-ds -B build/ds -DCMAKE_BUILD_TYPE=Release && cmake --build build/ds --target pokedaisy_ds_libretro
mkdir -p build/cores
cp build/gbc/pokedaisy_gbc_libretro.so build/gba/pokedaisy_gba_libretro.so build/ds/pokedaisy_ds_libretro.so build/cores/
cmake -S linux -B linux/build -DCMAKE_BUILD_TYPE=Release -DPOCKET_TEST_CORES=$PWD/build/cores
cmake --build linux/build -j2
ctest --test-dir linux/build --output-on-failure
POCKET_CORE_DIR=build/cores linux/build/pokedaisy-linux --data /your/test-directory /your/game.gba
```

Without a ROM argument, choose a `.gb`, `.gbc`, `.gba` or `.nds` from DATA/roms and the folders `POCKET_ROM_DIRS` names
(colon-separated; the PortMaster launcher passes the firmware's `gba`, `gb`, `gbc` and `nds` folders where they exist, at the roms root or in its `ROMS` folder as on muOS). The host creates DATA/saves and
DATA/states. Before a game opens its battery save is backed up into DATA/saves/pokedaisy-backups (a new copy only
when it changed, the newest 10 kept; with `--save FILE`, DATA/backups); a save that can't be backed up keeps the game
closed. The save is DATA/saves/COMPLETE-ROM-FILENAME.sav, or, when there is none, a save named after the ROM
without its extension, the way other emulators make them (`pokeblack2.nds` reads `pokeblack2.sav`), the raw battery
save, read into the core when the game
opens and written back (to a temporary file, then renamed) within two seconds of the game changing it and on quit.
There are ten numbered states per game. Slot 1 stays DATA/states/ROM.ss on GB/GBC and DS, or ROM.armgba.ss on armGBA;
slots 2-10 add `.slotN` before `.ss`. The cores validate their own historical formats, including armGBA's older layouts.
State writes and their callback-owned thumbnails are atomic, with one-level undo for saves and loads. Optional AUTO
RESUME publishes a content-hashed state/battery commit only while its battery image matches; mixed or partial bundles
are rejected. `--import-save FILE` (also `--restore-save FILE`) validates and atomically replaces a battery save after
its normal backup, and marks stale resume data fresh. The companion's settings are the core's, in
DATA/saves/pokedaisy/settings.ini (an older DATA/settings.ini is copied there once). The host's own are DATA/host.ini.
Cheat lists use the Android-compatible mGBA format in DATA/cheats/<eight-lowercase-CRC32-digits>.cheats, keyed by the
CRC32 of the streamed ROM bytes rather than its file name. The master switch is the separate `cheats_enabled` setting
in DATA/host.ini and defaults to OFF. Imports are discovered from DATA/cheats/import; an empty list removes the store.

## Controls and display

Keyboard: arrows, Z=A, X=B, Enter=Start, Backspace=Select, Q/E=L/R, 1/2=L2/R2, 3/4=L3/R3, Tab=X, F=Y, Space=fast-forward
(held), R=rewind (held), F2=save state, F4=load state, F3=undo save, F6=undo load, brackets=previous/next state slot,
Escape=the host menu. Every action can be rebound in KEYBOARD. The core's own controls work as on any frontend: X opens
the companion, L3 the quick menu (each can be rebound in the companion's SETTINGS; F, the Y key, still opens it).

For GB/GBA games on EXPAND, LOOK AROUND in the host's in-game menu and the library SETTINGS defaults to ON; it is not
a companion SETTINGS row. Push the right stick to move the view; releasing it leaves the view there. Walking with the
stick released recenters on the player, and pulling in for a close view recenters too. OFF disables right-stick
movement. This is EXPAND map look-around, not a DS free camera.

START+SELECT (or the controller's Guide / Menu button, or Escape) opens the host menu over the game. It contains
state/slot and undo actions, HOTKEYS, KEYBOARD, CONTROLLER, AUTO RESUME, REWIND (last ~20 s while on, in a 32 MB
budget: `POCKET_REWIND_MB`), the cheat, graphics, output and speed controls below, A/B BUTTONS and QUIT (QUIT TO GAME
LIST when the game came from the list). The game pauses in the menu. `POCKET_MENU_COMBO=off` reserves START+SELECT
for PortMaster's exit. Fast-forward is the FAST FORWARD hotkey's, while held.

### Cheats

B on a library game opens PLAY / FAVORITE / CHEATS / CANCEL; the in-game host menu also has CHEATS. Library SETTINGS
has the master CHEATS switch, while the editor's first row is MASTER CHEATS. The master defaults to OFF and gates all
per-game entries. A typed/pasted, fully valid entry starts ON. Imports always start OFF regardless of source flags,
are de-duplicated by name and normalized lines, and accept only nonempty RetroArch .cht or mGBA .cheats files of at
most 1 MiB. Copy candidates into DATA/cheats/import, choose IMPORT FROM DATA/cheats/import, then select one; valid
entries from a partly invalid file are merged and bad/duplicate counts are reported. Saves are atomic, and a failed
save leaves the running list unchanged.

The editor uses D-pad + A for navigation/toggle/import, Y for ADD CHEAT, X for the confirmed removal page and B for
back. GBA TYPE cycles AUTO / GAMESHARK / ACTION REPLAY / CODEBREAKER. NAME and CODE use SDL text input: the code
editor is multiline, Enter inserts a newline, Ctrl+Enter accepts, Escape cancels and Backspace deletes; VALIDATE AND
SAVE then commits the entry. The normal pre-open battery backup still runs, but players should keep their own backup
because cheats can persistently corrupt saved progress.

GB/GBC validation and the mGBA engine accept eight-digit GameShark, Game Genie (`XXX-XXX` or `XXX-XXX-XXX`) and exact
VBA `AAAA:VV` RAM writes; this is Linux support beyond Android, whose GB games do not take cheats. GBA accepts
GameShark/Action Replay/CodeBreaker line shapes, but host validation is deliberately syntax-only: acceptance is not
an armGBA engine-compatibility guarantee. DS accepts Action Replay word pairs. DSperate runs supported operations at
VBlank, rejects C2 native-code injection and C4 self-modifying code, and can stop malformed or runaway codes, so
word-pair validation is not a universal DS compatibility claim either.

### Graphics, output and pacing

FILTER (NONE / LCD / LCD PAPER / SCANLINES / CRT), GRID (MEDIUM / SOFT / STRONG), SMOOTHING (OFF / SCALE2X / XBR /
XBRZ / SCALEFX / SHARP-BIL. / CAS / HQ3X), GBA COLORS and UNLIT are independent persisted settings. Their CPU order
is GBA COLORS -> SMOOTHING -> UNLIT -> FILTER. The old combined GBA COLOR and EDGE SMOOTH settings migrate to the
corresponding independent passes. Plain legacy LCD retains its output-space path; other active combinations use
bounded source multiples (up to 3x), not an unbounded full-window CPU chain. SHARP-BIL. combines an integer nearest
prescale with fractional bilinear interpolation; CAS is AMD FidelityFX Contrast Adaptive Sharpening, not FSR or AI;
HQ3X uses the HQx neighbourhood-pattern/LUT interpolation at a fixed 3x. Filters and thumbnails
read the host's callback-owned frame copy, never SDL's write-only texture storage, and SDL performs final scaling.
Heavy CPU effect stacks are not guaranteed to sustain 60 FPS. Smoothing is CPU by default and Scale2x/xBR always use
it. POCKET_SMOOTHING_GPU=1 is an opt-in diagnostic for XBRZ, ScaleFX, sharp-bilinear, CAS and HQ3X, with the complete
CPU smoothing pipeline as fallback when OpenGL is unavailable or fails; it is not a performance claim. FSR and AI
smoothing remain later experiments and are not included.

ASPECT PLACEMENT offers FIT (aspect-preserving), ORIGINAL (centered 1:1, possibly cropped), INTEGER (largest whole
scale, with FIT fallback when too large) and STRETCH. FINAL SCALE independently selects NEAREST or LINEAR. GAME
OVERLAY provides OFF and the procedural DAISY and BEZEL borders around the actual game viewport; RetroArch overlay
import is not implemented. The default output preset is 1920x1080 at 60 Hz, alongside 720p60, 1440p60 and 2160p60;
WINDOW switches windowed/fullscreen and OUTPUT sizes the window or asks fullscreen SDL for the closest mode. This is
output resolution only, not internal DS 3D resolution. DSperate high-resolution 3D and DS CPU boost are not
implemented.

VSYNC is AUTO by default or OFF. AUTO follows the display containing the window, uses compatible refresh pacing and
falls back to a timer when unavailable or when the renderer does not actually wait. GAME SPEED offers 0.25x, 0.5x,
1x (default), 1.5x, 2x, 3x and 4x. FF SPEED offers 1.5x, 2x, 3x, 4x, 5x, 6x, 8x, 10x and MAX (default). FPS / CPU
uses an overlay half its former size to show separate emulated and presented rates plus average active CPU work in
milliseconds over a tumbling two-second window. Active work excludes timer sleeps and SDL_RenderPresent/vsync waits;
it is not system CPU usage. The separate
POCKET_PERF=1 diagnostic logger retains its five-second interval.

Hold SELECT and press R2 to fast-forward, or L2 to rewind when enabled. A plain SELECT tap reaches the game on release.
HOTKEYS rebinds speed, rewind, states, undo and slot switching; B cancels and SELECT clears an action. CONTROLLER
remaps every game and host action to an SDL button or trigger with the same conflict/cancel/clear behavior. The left
stick remains a D-pad alias and the raw TrimUI fallback keeps its fixed layout. The MODIFIER row is shared by all cores;
with it off, hotkeys use single buttons. Bindings are stored atomically in DATA/host.ini. Fast-forward plays its sound sped up.

SDL GameController mappings take priority. The right face button acts as game A; the bottom button acts as game B.
A controller can be plugged in or pulled out while the game runs: the first one SDL has a mapping for is used, from
SDL's own database, `DATA/gamecontrollerdb.txt` (the community file's format) or `SDL_GAMECONTROLLERCONFIG` (which
PortMaster sets for the device it runs on). An unmapped device is named in the log with its GUID, to write it a
mapping. It is otherwise ignored unless you explicitly set `POCKET_RAW_TRIMUI=1`, which enables the TrimUI raw button
layout.

`POCKET_FULLSCREEN=1` starts in SDL's current display mode before the selected output preset is applied. The host
tells the core the screen's size (its `pokedaisy_panel` option), so the core picks its canvas for that screen (EXPAND
at the game's whole scale, each ZOOM step one whole scale further out, the companion at the largest whole scale
keeping 320x240: 320x240 on 640x480, 426x240 on 1280x720, 341x256 on 1024x768, 480x270 on 1920x1080, the DS core's
companion too). The host then places that frame with ASPECT PLACEMENT and FINAL SCALE as described above.
`POCKET_WINDOW=WxH` overrides only initial window creation (1280x800, 1280x720, 640x480, 720x720 ...), to try a
layout on a desktop; later menu choices use the selected preset. A compatible screen paces the game (58-62 Hz
directly, or a near-integer refresh multiple), else a timer does; the sound is resampled a little faster or slower
to keep up. Audio-device failure is logged and leaves silent gameplay available; the device is reopened when it
comes back. `POCKET_PERF=1` logs separate emulated/presented rates and core/present work every 5 s.
`POCKET_KEYS="TICK:KEY[:HOLD],..."` presses keys by loop tick, for tests (`test_host.py`).

## PortMaster (ROCKNIX, Knulli, muOS ...)

`python3 linux/package.py --portmaster <aarch64 binary> <out>` lays the build
out as a PortMaster port: `PokeDaisy.sh` (`linux/portmaster/`, PortMaster's usual
launcher: its `control.txt`, the device's controller mapping, `gptokeyb` for the
exit hotkey) beside a `pokedaisy/` folder with the binary, the cores (`--core`), licenses and empty
`roms/`, `saves/` and `states/` once it has run. Copy both into the firmware's
`ports` folder and your games into `pokedaisy/roms/`. It fills the screen and
uses the firmware's own SDL2. CTest's `portmaster-launcher` runs the launcher
against a stand-in PortMaster (native builds). The package has been played from the Ports menu of a ROCKNIX
handheld (GKD 350H): the firmware's ROM folders in the game list, the host menu on MENU, A/B BUTTONS.
The package carries the port's art for the firmware's game list (`cover.png`, `screenshot.png`, `marquee.png`, PortMaster's
`gameinfo.xml` and `port.json`): PokeDaisy's own flower, page and font, never a game's art. `linux/portmaster/make_art.py`
draws the cover and marquee; the screenshot is the game list (the library) over made-up games with no covers, taken
headless with `POCKET_WINDOW=640x480` and `--shot` (no real game's name or art).

## TrimUI cross-build and launcher

The checksum-pinned toolchain is AArch64 GCC 8.3 with the TrimUI SDK sysroot.
It is a build target, not an assertion of firmware/device compatibility.

```
python3 linux/setup_trimui_sdk.py /absolute/path/trimui-sdk
export NEXTUI_TOOLCHAIN=/absolute/path/trimui-sdk/cross/x86_64-aarch64-nextui-linux-gnu
cmake -S linux -B linux/build-arm -DCMAKE_TOOLCHAIN_FILE=trimui-toolchain.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build linux/build-arm -j2
cmake -S libretro -B build/gbc-arm -DCMAKE_TOOLCHAIN_FILE=$PWD/linux/trimui-toolchain.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build/gbc-arm --target pokedaisy_gbc_libretro
# armGBA needs a newer GCC than the TrimUI toolchain's 8.3: Ubuntu 22.04's gcc-aarch64-linux-gnu, as CI does.
cmake -S libretro/armgba -B build/gba-arm -DCMAKE_TOOLCHAIN_FILE=$PWD/libretro/aarch64.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build/gba-arm --target pokedaisy_gba_libretro
cmake -S linux/libretro-ds -B build/ds-arm -DCMAKE_TOOLCHAIN_FILE=$PWD/linux/trimui-toolchain.cmake -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build build/ds-arm --target pokedaisy_ds_libretro
python3 linux/package.py linux/build-arm/pokedaisy-linux /new/package-output \
  --core build/gba-arm/pokedaisy_gba_libretro.so --core build/gbc-arm/pokedaisy_gbc_libretro.so --core build/ds-arm/pokedaisy_ds_libretro.so
```

The three cores target glibc 2.33 (the Brick) and newer; the armGBA one on any aarch64 glibc from 2.17
(`libretro/armgba/glibc_compat.*`). CI fails a core that needs more than 2.33.

The package uses firmware-provided SDL2 and C libraries, with no replacement
system libraries or root operations. The optional launch.sh sets fullscreen
and the explicit raw TrimUI fallback, passes quoted ROM arguments, and keeps
a bounded log. Put the extracted package in a separately named NextUI Tools
pak if your firmware supports that launcher convention. Direct command-line
launch works without NextUI; the binary never invokes firmware power helpers.

On the Brick (Cortex-A53) the packaged cores run FireRed at 4.2 ms a frame (armGBA) and 7.3 ms (mGBA). The
executable has run under QEMU with SDL's offscreen driver. Physical TrimUI testing still needs to check
controls, readable display, audio, in-game saves, state load, exit and firmware power behavior there.

## Tests and CI artifacts

With `POCKET_TEST_CORES` set on a native (not cross-compiling) build, CTest currently registers **28 host entries**.
This inventory is not a claim that all 28 pass on every working tree:

```text
linux-io-test
linux-wild-test
linux-input-test
linux-state-test
linux-display-shader-test
linux-display-gl-test-real
linux-display-gl-test-fallback
linux-display-gl-integration-test-real
linux-display-gl-integration-test-fallback
linux-host-video-test
linux-host-overlay-test
linux-save-tools-test
linux-cheats-model-test
linux-cheats-ui-test
linux-host-text-test
linux-host-graphics-policy
package-smoke
portmaster-launcher
diagnostic-roms
diagnostic-nds
linux-host-test
linux-host-features
linux-save-ui-test
linux-display-host-test
linux-display-gpu-host-real
linux-display-gpu-host-fallback
linux-cheats-menu-test
linux-host-graphics-menu-test
```

The eight additions since the earlier 14-entry inventory are `linux-host-video-test`, `linux-host-overlay-test`,
`linux-cheats-model-test`, `linux-cheats-ui-test`, `linux-host-text-test`, `linux-host-graphics-policy`,
`linux-cheats-menu-test` and `linux-host-graphics-menu-test`. The first twelve entries cover save mapping/error
injection, controller/state, display pixels (`linux-display-shader-test` also accepts `--benchmark`), video/pacing, overlay
pixels, save tools, cheat storage/UI/text and graphics policy; `package-smoke` and `portmaster-launcher` check the
packages and launcher.

The six additions since the 22-entry inventory are the real/fallback pairs `linux-display-gl-test`,
`linux-display-gl-integration-test` and `linux-display-gpu-host`. The standalone GL pair covers XBRZ, ScaleFX,
sharp-bilinear, CAS and HQ3X on generated patterns; the callback-integration and core-backed GPU pairs enumerate all
five accelerated algorithms, while the graphics-menu entry adds the three new CPU-default/fallback paths. The real forms return 77
when video or an OpenGL context is unavailable, so CTest marks them skipped; the forced-fallback forms must pass and
require byte-exact CPU output. The two standalone pairs run without staged cores; the host pair uses them.

The final eight entries run the real binary with the staged cores on original GB / GBA / DS diagnostic
programs (`make_diagnostic.py` and `dsperate/make_diagnostic.py`): synthetic controller/state, Gen 3 editor/trade,
display-pixel, cheat-menu and graphics-menu flows. The graphics-menu flow also checks every appended smoothing value,
its persistence and menu cycling, generated-stripe pixels, CPU-default behavior and forced-fallback identity.
`diagnostic-roms` and `diagnostic-nds` set up their fixtures. The GB diagnostic writes a battery-save marker, which
has to reach DATA/saves and be backed up on the next run. The GBA diagnostic draws one-pixel stripes and the DS
diagnostic fills its screen. The host test launches DS from the game list, saves a state and checks that L2 opens the
Companion. Unsupported ROM extensions are refused. The diagnostics contain no commercial ROM or game data. The
companion, HUD, quick menu and EXPAND belong to the cores and have their own tests (`libretro/test/`,
`libretro/armgba/README.md`).

To rerun only the eight core-backed integration entries (plus the two diagnostic fixtures they require):

```sh
ctest --test-dir build/host --output-on-failure \
  -R '^(linux-host-test|linux-host-features|linux-save-ui-test|linux-display-host-test|linux-display-gpu-host-real|linux-display-gpu-host-fallback|linux-cheats-menu-test|linux-host-graphics-menu-test)$'
```

The workflow builds and tests x86_64 (Ubuntu 22.04, so the package needs glibc 2.35 at most) and AArch64 (the host
under QEMU), builds all three cores for each, and uploads the packages with the cores, license notices and source
revisions. Native real-GL tests use Mesa's software renderer; this is correctness coverage, not a physical-GPU
performance result. No private ROM, save, capture or extracted artwork is included in commits or install artifacts.

### Added smoothing sources and notices

- **SHARP-BIL.** adapts Themaister's public-domain sharp-bilinear shader. The CPU reference is
  [`libretro/common-shaders` 9c0d839a, `interpolation/shaders/sharp-bilinear.cg`](https://github.com/libretro/common-shaders/blob/9c0d839a19651dffc9898da7673574a20fb39415/interpolation/shaders/sharp-bilinear.cg);
  the GLSL adaptation follows [`libretro/glsl-shaders` a3506986, `interpolation/shaders/sharp-bilinear.glsl`](https://github.com/libretro/glsl-shaders/blob/a35069864b4bf30f8c8e740d57206543fb7e745e/interpolation/shaders/sharp-bilinear.glsl),
  with automatic integer prescale and fractional blending only at source-texel boundaries.
- **CAS** adapts AMD FidelityFX CAS 1.20190610's non-packed `CasFilter` algorithm from
  [`GPUOpen-Effects/FidelityFX-CAS`, `ffx-cas/ffx_cas.h`](https://github.com/GPUOpen-Effects/FidelityFX-CAS/blob/9fabcc9a2c45f958aff55ddfda337e74ef894b7f/ffx-cas/ffx_cas.h).
  The CPU reference bilinearly scales before its sharpen-only path and follows AMD's gamma-2.0 UNORM conversion.
  The GLSL port follows the corresponding [`CasFilter` at c7cfb610](https://github.com/GPUOpen-Effects/FidelityFX-CAS/blob/c7cfb610/ffx-cas/ffx_cas.h).
  Both paths use default sharpness and green-channel contrast weights; this is not FSR.
  Copyright (c) 2017-2019 Advanced Micro Devices, Inc. The MIT notice is reproduced below, in
  `display_gl_shaders.c`, and in `third_party/licenses/AMD-FidelityFX-CAS-MIT.txt`.
- **HQ3X** uses Maxim Stepin, Cameron Zemek, Francois Gannaz and Jules Blok's LGPL-2.1-or-later HQx
  neighbourhood-pattern algorithm. The CPU operation/cross tables are mechanically encoded from
  [`grom358/hqx` a1c7d415, `src/hq3x.c`, `src/common.h` and `src/init.c`](https://github.com/grom358/hqx/tree/a1c7d415f4bb7b947c4c2e47faf220b0148f4bac/src).
  Jules Blok's GLSL adaptation supplies the GL passes and 256x144 lookup table, following
  [`libretro/glsl-shaders` a3506986, `hqx/shader-files`](https://github.com/libretro/glsl-shaders/tree/a35069864b4bf30f8c8e740d57206543fb7e745e/hqx/shader-files)
  and [`hqx/resources/hq3x.png`](https://github.com/libretro/glsl-shaders/blob/a35069864b4bf30f8c8e740d57206543fb7e745e/hqx/resources/hq3x.png).
  The upstream PNG's SHA-256 is `d83f491caf19255426749e1b7b91be3fe4910bada78c541523835602085d948d`. Under LGPL 2.1
  section 3, PokeDaisy explicitly elects GPL version 3 for the derived work, not a GPL-2.0-only combination; no
  GPL-2.0-only Gambatte code is included or linked. `third_party/hqx` contains the full unmodified CPU/GLSL sources,
  original LUT and a generator that verifies every index and weight tuple. Packages include those files under
  `licenses/hqx`, plus `licenses/hqx-LGPL-2.1.txt`, `licenses/AMD-FidelityFX-CAS-MIT.txt` and
  `licenses/libretro-shaders.txt`.

CAS MIT license:

> Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
> documentation files (the "Software"), to deal in the Software without restriction, including without limitation
> the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and
> to permit persons to whom the Software is furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all copies or substantial portions of
> the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO
> THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
> AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
> TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
> SOFTWARE.

GPL-3.0, preserving Lidor Itzhari's attribution. Existing dependency/font notices
are in NOTICE and the packaged licenses (mGBA, and armGBA and zlib for the GBA core). DS builds additionally use DSperate.

## Nintendo DS

The bundled DS core starts in its One Screen layout. L2 opens the Companion and R2 switches screens by default.
L3 opens Quick Menu (holding L2 still does). With SELECT as the host modifier, SELECT + Y toggles stylus mode and SELECT + D-pad/A
moves or taps the stylus. DS host actions can be rebound separately in HOTKEYS (SELECT + R2 / L2 by default; with
the modifier off they move to R3 / L3, since bare R2 / L2 belong to the core). Companion Settings → HUD opens the shared HUD
page (on or off, LOOK, SIZE and each part), as on the GB and GBA cores. MINIMAL HUD hides the party cards.

To bring over an existing DS battery save, copy its raw save data to `DATA/saves/<game>.nds.sav`, or to
`DATA/saves/<game>.sav` (a save named without the ROM extension is found too), or pass its path with `--save`.

The older opt-in DSperate experiment is still available with `-DPOCKET_DSPERATE=ON`. See
[dsperate/README.md](dsperate/README.md) for that backend's build and save paths.
