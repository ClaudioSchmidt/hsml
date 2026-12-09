# Changelog

Newest first. Spec tests (T1 to T21) are those of the HSML 2.1 spec; "Triforce" and "fritchii v6.1" are where a test
ran.

## 2.1.5

- Fixed: on Longshot 4.x builds made by players' launchers the pad did not open or work the menu (1 of 5 pad reads
  hooked; hsml#5). Such a build is made from another exefs, so the SDK's functions move. The menu now finds the 5
  pad reads through their import thunks in main (`sdk/hsml_thunk.hpp`, also for mods), and logs a moved one.
- README: installing per port, and Longshot 4.x: start with `Longshot.exe` in the version's folder; the launcher's
  Play runs the game in a sandbox that can't read `hsml\`.
- ReKarina (2.0.10): HSML loads (`dwmapi.dll` beside `game\Rekarina.exe`: its exe imports no `mfplat`; `winmm`
  would overwrite OptiScaler's in Triforce), the menu opens (keyboard and pad) and
  mods built with this SDK run there. Its `f_` names start at 7000000000, its guest memory has base 0, it imports
  Vulkan instead of loading it, its thunks look their target up when they run, and its register context keeps sp at
  +0x100 and v0.. at +0x200. Mods built with an older SDK stay off there.
- SDK: the layout is read at start (`Main()`, `P`, `Rd`, `HsMem()`), `Ctx::SP()` replaces the `sp` field and
  `S(i)` follows the port. `HostOf` / `Hook` / `CallGuest` take main's addresses in the usual layout everywhere; compare
  a value read from the game (a ctx's lr) with `G(address)`. `HsmlBehindThunk` hooks a thunk that looks its target up
  at run time (`onThunk`).
  `GuestHeapPtr` follows the layout too: in ReKarina (heap at 0x1xxxxxxxx) it checks that the memory is readable.

## 2.1.4

- Fixed: on Longshot nightlies (seen with nightly-1179) every mod stayed off ("not installed: its HsmlInit returned
  0"). The port's `hos_main_base` is now filled during its boot and still 0 when HSML starts, so HSML took the
  layout for a different one. A 0 there now keeps the usual layout (main 80020000), which the port's `f_` names show.
  Found the same way by @Zorkats in hsml#3.
- Longshot nightlies: the game is `longshot-game.exe` (the launcher is `longshot.exe`); HSML knows it as the port
  `longshot`, and the launcher beside it writes no `hsml.log`.
- Longshot nightlies: moving the mouse over the menu turns no camera again (the port's mouse camera is now
  `game_core::camera::mouse::update`; `hos_mouse_camera` is gone).
- Switch module: only the new version.

## 2.1.3

- Switch: the Mod Menu has the PC menu's title bar (name and version, X closes the menu) and is moved by dragging
  it (touch). It had none: the panel was drawn with `NoTitleBar` and placed by the host at a fixed spot (left,
  centred in height). Resizing by the right or bottom edge stays; the panel now keeps its top left while resized.
  The place is kept until the game closes, not saved (as the PC window's). No fold arrow on Switch.
- Windows and Linux unchanged.

## 2.1.2

- Fixed (Windows): the Mod Menu did not open with NVIDIA Streamline (Triforce v0.8.5.1 with DLSS frame generation).
  Streamline's interposer takes `vkCreateInstance` and `vkCreateDevice` from `vulkan-1.dll` with `GetProcAddress`,
  not through `vkGetInstanceProcAddr`, so the menu never saw the instance, device or swapchain. `hsml-ui.dll` now
  points those two exports at its own too; a loader without them as plain exports keeps the two slots as before.
- Linux unchanged; the Switch module only carries the new version.

### Tested

2026-11-28_2210, hsml-ci: Hookshot v3.0.2 + v2.3.2, Triforce v0.8.5.1, ReLink v0.7.9.4, Longshot v3.2.0: all pass
(run 2026-11-28_2152 before the fix: `layer active` FAIL on Triforce v0.8.5.1).

## 2.1.1

- Fixed (Windows): the Mod Menu did not open when the game ran as administrator. The menu was a Vulkan layer
  announced through the environment (`VK_ADD_LAYER_PATH`, `VK_INSTANCE_LAYERS`, `VK_LOADER_LAYERS_ENABLE`), which the
  Vulkan loader ignores in an elevated process: `hsml.log` had `menu ready` but no `layer active`; the mods ran. Now
  `hsml-ui.dll` loads `System32\vulkan-1.dll` itself at the start and points its exported `vkGetInstanceProcAddr` and
  `vkGetDeviceProcAddr` at its own, which hand the port the menu's functions for the instance, device, swapchain and
  present and the loader's for the rest: the same entry points as the layer, no manifest, no environment variables
  (a loader policy or launcher that clears them no longer matters either). Layers below (Steam, RTSS, OBS) stay
  under the menu. `hsml.log`: a `Vulkan: ... lead to the menu` line; `menu ready:` names the Vulkan entry instead
  of the manifest; `layer active (instance, api X.Y)` and `window <hwnd> hooked` as before. An `hsml\hsml_menu_layer.json`
  of 2.1.0 is deleted.
- Linux unchanged (a layer through `VK_LAYER_PATH`, as in 2.1.0); the Switch module only carries the new version.

### Tested

2026-11-27, the 2.1.1 zips with Immersive Camera 0.11.0 and Ragdoll Button 1.2.0, hsml-ci (`<library>\windows\runs\`).

| Test | Where | Result |
|---|---|---|
| Started normally (Medium integrity): every check of `run-tests` (start, both mods, `layer active`, save, menu in game, views, clean exit) | Hookshot v3.0.2, Hookshot v2.3.2, ReLink v0.7.9.4, Longshot v3.2.0, Longshot nightly-845 | pass (runs 1901, 1904, 1905, 1906, 1908) |
| Started as administrator (High integrity) | Hookshot v3.0.2, Longshot v3.2.0 | pass: `layer active`, `window ... hooked`, the menu in game (runs 1902, 1903); 2.1.0 had no menu there |
| Started normally | Triforce v0.8.3 | not run to the end: the port stops before Vulkan (its log's last line: `update: ... the latest release is v0.8.4`), with HSML 2.1.0 too (runs 1906, 1910, 1912) |
| The Switch module | Fritchii v6.5 | pass (run 1909) |
| The Vulkan entry without a game, elevated: instance, device, `vkGetDeviceProcAddr` per device, Win32 surface, swapchain made and made again, a second instance | offline (a scratch exe, not in the repo) | pass |
| `build.sh`, `ui-check`, `test-start`, `test-deps`, `test-reloc`, `test-log`, `test all`; Linux `ui-check`, `ui-test`, `glibc`, `test-start`, `test-deps` | offline | pass: 0 warnings, 288405 of 295270 hookable |

## 2.1.0

HSML is installed once per platform. On Switch it is its own module that hosts the Mod Menu and the log; mods built
for 2.1 carry no menu. The PC loader starts at the exe's entry point and names every mod that fails. API version 4,
Switch menu version 4. Mods built for 2.0 load unchanged on both platforms. Two zips, one per platform:
`hsml-windows-v2.1.0.zip` (the game folder's files) and `hsml-mod-menu-switch-v2.1.0.zip` (the folder `HSML`, with exlaunch's
GPL-2.0 text and where the module's source is).

### Switch module and clients

- New: the HSML module (`switch/host/`, shipped as `HSML\exefs\subsdk3`), menu version 4, no game mod of its own. It
  hosts the Mod Menu and the log; the released Immersive Camera 0.10.2 and Ragdoll Button 1.1.1 (menu version 3)
  become its clients without a rebuild. Its own hook in the npad read loop (main+0x3469578) reads the raw pads,
  makes the menu's frames and clears the game's copy while the menu has the pads. SD card mount `hsmlsd`; the
  menu's settings stay `sdmc:/OoT-Mods/mod_menu.txt`. bss 0.395 MB.
- New: `switch/client/hsml_client.inc`, what a mod builds in instead of the whole menu. Menu version 0 (never elected),
  the same `HsmlApi` as on PC (version 4), log lines to the mod's log and to HSML's Log page. Without HSML: one line
  "no Mod Menu: HSML not installed", the mod runs from its settings file.
- New: `example/switch/`, a minimal client with one page (`sh example/switch/build.sh`).
- Contract `switch/hsml_nx.h`: `HsmlNxHost` gains `Log(mod, level, text)` and `release`, read only when `size` covers
  them; a client accepts a host of at least the first-built size (`HSML_NX_HOST_MIN_SIZE`).
- The menu reads "HSML Mod Menu" (short form "HSML"); the module leaves itself out of the list, its entry is HSML
  Settings; About shows the HSML release.
- `nx/` is `switch/` now (the file names stay).

### PC loader

- Start at the exe's entry point, on the main thread and outside the loader lock: the proxy's `DllMain` only fills
  the forwarders and writes a 14-byte jump over the entry point; the stub puts the bytes back and loads the core.
  Fallback inside `DllMain` when the entry point can't be patched or the proxy came by `LoadLibrary`; `hsml.log` says
  which path ran.
- "loading" and "init" lines before each `LoadLibrary` and `HsmlInit`; a DLL that does not load is logged with the
  Windows error code and text.
- A crash in `HsmlInit` is logged with the mod, the exception code and the address as module + offset before the
  game ends.
- `HsmlInit` returning 0: the mod's hooks are taken out of their chains and its page is dropped; the DLL stays loaded.
- `Hook` and `HookHost` after start-up return 0 with a warning.
- Log: a level in every line (info, warning, error); the two runs before kept as `hsml\hsml-1.log`,
  `hsml\hsml-2.log`; a 64 KB ring for the menu's Log page.
- API: `HSML_VERSION` 4, `LogLevel(mod, level, text)` appended; the versioning rule is written in `hsml.h`.
- Memory layout read from the port: the guest base from `hos_guest_base` (all four ports), the main base from
  `hos_main_base` where the port has it (Triforce), else assumed and logged. `HsmlModStart`'s check is real now.
- Hook engine: slots in a read-write page of their own, code pages read + execute, the slot 8-byte aligned; relay
  memory also searched below the exe; a function that already starts with a `jmp` out of the exe is logged.

### mod.txt

- New keys, all optional: `id`, `requires = hsml <version>`, `depends = <id> [<version>]`, `optional = <id>`,
  `conflicts = <id>`; read before any DLL loads ([MOD-TXT.md](MOD-TXT.md)).
- Load order: dependencies first, then folder name; a cycle is named and its mods are skipped; mods that depend on a
  skipped or failed mod are skipped too. Hook order unchanged.
- One warning line per skipped mod with the reason; a "load order" line when dependencies change the order.

### Menu

- Log page (HSML Settings, Show log): the newest lines, live; filter warnings and errors only, and by mod; PC: Copy
  and Open folder. On Switch it shows HSML's ring.
- Mod status: a red cross for a mod that did not load, a ring for one that is off, a dot for one that loaded, in the
  list and the top strip; the info says "Not loaded:" and the reason; Details rows Needs, Works with, Conflicts with.
- HSML Settings: a summary line ("N mods loaded, N not loaded") with Show log; Log detail (normal / verbose; verbose
  replaces `pad_log`); Start notice (PC); Text: Classic / Sharp (PC, Segoe UI at the menu's size); Reset all HSML
  settings, with a confirm step.
- Start notice (PC): "1 mod did not load: open the menu, Log" for 6 s at start; on / off.
- Page Down / Page Up work as R / L (they were listed but did nothing); the info's Folder row opens the mod's folder
  (PC); tooltips wrap at 40 letters.
- Pad: Up from the first row of a mod's page goes to Save, then Info, then the list.
- PC: the menu opens only once its Vulkan layer has seen the game's swapchain. A menu that can't draw (no layer in
  that run: Wine / Proton's own Vulkan loader, a loader that ignored the layer) used to "open" unseen on its key or pad
  gesture and take the pads from the game; now `hsml.log` says once why it did not open.
- HSML's pages are built from the kit: one label column, one narrow rule (48 letters), resets greyed at the default,
  "Cancel" while recording (was "Stop").
- Menu size: the default stays 150 %. The window (PC, Linux) and the panel (Switch) are a fifth lower by default: 768 x 534 per 100 % (was 768 x 667); a settings file that names a size or a height keeps it.
- PC: the keyboard and mouse play the game while the menu is open. The ports put keyboard, mouse and controller into
  the same pad states, so the host goes by what is held: while a key is down (or a mouse button away from the menu),
  and 0.2 s after, the pad states reach the game and not the menu; with none down they are the controller's and go
  where "Controller input in menu" says (on, the default: the menu). The mouse works the menu as before; keys go to
  the menu only while a text field is open, and they no longer move the menu's focus (arrows, Enter). A controller
  pressed together with a key reaches the game too. `MenuTakesPad` answers 0 while the keyboard plays. Built
  2026-11-26, not yet run in a game (Windows); Linux: the same rule in `ui_linux.cpp`, checked by `ui-test` only.

### Kit

- New: `sdk/hsml_kit.hpp`, header only, namespace `hsk`: the layout patterns of HSML's pages for mods' pages (rows
  and label columns, section heads, hints, status marks, resets, tick boxes, choices, sliders, buttons, confirm, tabs
  with ZL / ZR, help box, binding rows). Source, not ABI: nothing in `HsmlApi`, the menu structs or the Switch
  contract changes.
- `example/example.cpp` shows each pattern once, in two tabs.
- A section title too long for the row wraps above a plain line.

### Linux (built and checked offline; not run in a game, not in a release yet)

- New: the loader for a port's own Linux build. `hsml/libhsml_preload.so` (stage 0, `loader/linux/preload.c`, started
  through `LD_PRELOAD` by `hsml/hsml-start.sh`) starts `hsml/libhsml.so` (the same `core.cpp`) before the game's
  `main` and its static constructors; symbols from the ELF's `.symtab`; mods are `mods/<name>/hsml/*.so`. What differs
  per OS is in `loader/os.hpp` (`os_win.hpp`: the Windows calls as they were; `linux/os_linux.hpp`).
- SDK: `HSML_EXPORT`, and on Linux `__declspec(x)` means "exported", so a mod's source builds for both; the SDK's log,
  ticks and paths per OS. Guest functions take their context in `rdi` on Linux: detours in C++ need nothing else.
- Immersive Camera and Ragdoll Button build for Linux (`sh hookshot/build.sh linux`); without the menu they run from
  their settings files.
- The Mod Menu on Linux: `hsml/libhsml-ui.so`, the same menu and Vulkan layer (`ui/ui.cpp` split into `ui_vk.cpp`,
  shared, `ui_win.cpp` and `ui_linux.cpp`; Windows' `hsml-ui.dll` unchanged in behaviour). Keyboard and mouse through
  Hookshot v2.3.2's own SDL event calls (hooked; another version: logged, the menu stays closed); its open key no
  longer also opens the port's Insert menu; images with `stb_image`, Copy through SDL, links and folders with
  `xdg-open`, Sharp text from a system sans font. Built and checked offline (`ui-check`, `ui-check-mod` with the same
  results as on Windows, Classic text; `ui-test`: the input in a stand-in port); not yet run in a game.
- `sh build.sh linux [test | test-reloc | test-log | test-start | test-deps | test-mods | try-mod | glibc | ui-check |
  ui-check-mod | ui-preview-mod | ui-test]`,
  `python release/pack.py linux` (`hsml-linux-v2.1.0.zip`). Every `.so` stays on glibc 2.35 symbols
  (`loader/linux/glibc_compat.h`).

### Checks

- New offline checks: `sh build.sh test-reloc`, `test-log`, `test-start`, `test-deps`, `test-mods` (in-game test
  mods, never packed), `ui-check-mod` / `ui-preview-mod` (a mod's page checked like HSML's own, the port "offline").
- `ui-check`: 16 runs (8 Menu sizes, Classic and Sharp text), HSML's pages and the example page probed wide, 360 px
  wide and 300 x 300.
- The Switch builds print the module's bss.

### Fixed

- Review problems 1, 2, 3, 4, 5, 6, 8, 9, 10, 13 ([review-vs-established-loaders.md](review-vs-established-loaders.md)):
  mods loaded under the loader lock; a crash left no name; the layout check could not fail; `HsLog` turned "could
  not write" into "coulld not write" (`%lx` is now rewritten only inside a conversion); hooks after start-up; a
  failed mod's hooks stayed live; hook memory and slot alignment; decoder edge cases; relay memory searched upward
  only; the "hooked by something outside HSML" hint never printed.
- A `jmp` / `jcc` inside a function's moved bytes back to its start now goes to the trampoline, so the detour does not
  run a second time for it.
- The "chained (in front of <mod>)" line could name the mod from freed memory (read after the list of hooks grew);
  Windows happened to print it right, the Linux test showed it garbled.
- Menu: holding the controller's Y (or Ctrl + Tab) showed ImGui's window switcher, a small plain box with the menu's
  title in the middle of the screen (user 2026-11-26, while a slider was held). Y no longer reaches ImGui and Ctrl + Tab
  does nothing; a Y tap no longer moves the focus into the title bar. ui-check holds Y and Ctrl + Tab and fails on any
  frame with the switcher on.

### Tested

| Test | Where | Result |
|---|---|---|
| T9: HSML 2.1 with the released Immersive Camera 0.10.2 and Ragdoll Button 1.1.1 DLLs | Triforce | pass: start at the entry point, both load, both pages work |
| T10 to T14: crash in `HsmlInit`, `mod.txt` reasons and order, a failed mod's hooks, a late `Hook`, three logs | Triforce | pass |
| T15, T16: `HsLog`, relocation | offline | pass |
| T17: the Log page, a failed mod's mark and reason | `ui-check`, Triforce | pass on PC |
| T20: every page added or changed, 8 Menu sizes, narrow and wide | `ui-check` | pass offline (HSML's pages and the example page) |
| T9's start and pages with the 2.1.0 zips (HSML 2.1.0, Immersive Camera 0.11.0, Ragdoll Button 1.2.0) | Triforce | pass, title screen only |
| T2, T4, T5, T8: HSML with the released mods, HSML alone, HSML as `subsdk5`, controller pass-through | fritchii v6.1 | pass |
| T1: HSML 2.1.0 with Immersive Camera 0.11.0 and Ragdoll Button 1.2.0 (built for 2.1) | fritchii v6.1 | pass |
| T2 again (after the frame-call change): HSML with the released mods | fritchii v6.1 | pass for the pages and About 2.1.0; each mod's own shortcut not run |
| T3: Immersive Camera 0.11.0 without HSML | fritchii v6.1 | pass |
| T4 again (after the frame-call change): HSML alone | fritchii v6.1 | pass: the menu on the title screen and in play |
| T6: bss, and a boot of five mods (HSML, both mods, Sprint-Button, Graphics-Menu) | NSO headers, fritchii v6.1 | pass: the five boot; bss HSML 0.391, Immersive Camera 6.564, Ragdoll Button 0.059 MB (with the mods' lines on the Log page) |
| T7: 10 min of play with the mods of T1, the menu open and in use for 5 min | fritchii v6.1 | FAIL: 60 frames a second, no freeze, but the median of each second's longest frame 30.0 ms (limit 20 ms) with a press 2.8 times a second non-stop; 18.1 ms with a press every 1.5 s |
| The repacked 2.1.0 zips after the ports' updates: start at the entry point, both mods load, the menu, both pages | Triforce v0.8.1 (also the Log page with both mods' lines, Sharp and Classic text), Longshot v3.2.0, ReLink v0.7.9.4, Hookshot v2.3.2 | pass; title screen (Triforce, Longshot) or start-up screen (ReLink, Hookshot) only, no play |
| `test all` and both mods' `test` lists against the updated exes | Triforce v0.8.1, Longshot v3.2.0, ReLink v0.7.9.4, Hookshot v2.3.2 | pass: 288405, 288405, 288331, 288340 of 295270 functions hookable; ReLink has no `hos_mouse_camera` / `hos_oot_fov` (Immersive Camera runs without them) |
| The repacked Switch modules: boot, menu, both pages, Log page, 1 min of play | fritchii v6.1 | pass: 59.0 to 59.5 frames a second |
| T17 on Switch: the Log page | fritchii v6.1 | pass: the Mod filter lists HSML and both mods; a failed mod's part not run on Switch |

### Known issues

- Switch: with the menu open and buttons pressed non-stop, single frames take up to 30 ms (T7's limit is 20 ms). Play
  and the frame rate are not affected (60 frames a second, no freeze).
- fritchii v6.1 sometimes loses its GPU device at the start: the emulator's own, it happens without HSML too (3 of 15
  starts on 2026-11-25 with HSML; 5 of 30 without HSML in the measurement). Start the game again.

## 2.0.2 (2026-11-25)

- Fixed: the PC menu's settings file was written from a 1 KB buffer for about 1.3 KB of text (garbage at its end;
  `win_w`, `win_h`, `rail_w` lost); now 2 KB.
- The default open key is Insert (was Home).
- GitHub link in a mod's info and in About (PC and Switch); Switch menu version 3.
- Release texts split: `README.md` (GitHub), `release/GAMEBANANA-body.html`, `release/README.txt` (the zip); the zip
  without source (it is on GitHub).

## 2.0.1 (2026-11-25)

- HSML Settings page: menu size, list position, controller pass-through, the open buttons with Tap / Double tap /
  Hold and a time, a PC key, the Controls table (a block per action when narrow), About.
- `mod.txt`: `link = <text> | <address>` up to 4 (the older `url =` is one link named after its site); on PC a click
  opens them. The Source row is always titled "Source"; a link is not listed twice.
- Reset buttons framed like the X buttons; Switch menu version 2.
- The release zip carried the full source.

## 2.0.0 (2026-11-22)

- The shared menu: `hsml\hsml-ui.dll`, a Vulkan layer drawing Dear ImGui; API version 3 (`MenuRegister`,
  `MenuOpenPage`, `MenuIsOpen`, `MenuTakesPad`; `HsmlMenuPage`, `HsmlMenuFrame`); each mod draws its page with its
  own Dear ImGui copy into the menu's context.
- Mod list at the side or in the top line; per mod an info view (pictures `banner` to `banner6`, name, version,
  author, text) and its settings page with Save; On / Off per mod, carried out at the next start; R3 twice opens.
- Page extras: an overlay on the game's picture, keys, wheel and pads (`HSML_IN_PAD`).
- Switch: the Mod Menu built into each mod (`nx/`): every module exports `hsml_nx_mod_v1`, the highest menu version
  hosts; menu memory from growing the heap at the first opening; touch, drag-resize, controller pass-through.
- Status word "loaded" in the menu and `hsml.log`.

## Earlier

| Version | Date | What |
|---|---|---|
| 1.3.0 | 2026-11-18 | Core `hsml\hsml.dll` and proxies from `loader/proxies.txt`; `mfplat.dll` is the proxy (no clash with OptiScaler or ASI loaders); the x86-64 decoder relocates moved prologues; symbols from the COFF table or a matching `.map`; API version 2 (`port`, `exePath`, `release`); ReLink v0.7.9.1 tested |
| 1.2.0 | 2026-11-18 | Also built as `winmm.dll` (Triforce 0.4.0 imports no `dbghelp`); one HSML per process (a mutex); `gen_fwd.py` for any proxy DLL |
| 1.1.0 | 2026-11-16 | Any Hookshot-style port, found by its `f_` symbols; the game folder is the exe's or the one above `bin\`; mods in `hsml\` (`hookshot\` still read) |
| 1.0.1 | 2026-11-16 | Runs in Longshot |
| 1.0.0 | 2026-11-16 | The loader as `bin\dbghelp.dll`, the SDK, `hsml.h`, the example mod, the offline hook test |
