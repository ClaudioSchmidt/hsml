# Mod Menu on Switch

## Clients (2.1 Phase 2), as built (2026-11-25, hsml 2.1 spec Phase 2, option A)

New mod builds carry no menu: they build in `client/hsml_client.inc` instead of `modmenu_nx.inc` and put their page into
the menu of the module that hosts (the HSML module below, or a released mod that carries the menu). Same rule as on PC:
no HSML, no menu. Immersive Camera and Ragdoll Button build this way; `example/switch/` is the smallest client.

| Subject | As built |
|---|---|
| What a client builds in | `client/hsml_client.inc`, `hsml_nx.h`, `nx_fs.hpp`, `sdk/hsml_menu.*`, `hsml.h` (one folder above `source/program`), Dear ImGui 1.91.9 with `nx_imconfig.h` as `imconfig.h`. No `ui/menu.*`, no `ui/ui_paint.*`, no `modmenu_nx.inc`: no screen hooks, no heap growth, no image or dot memory. Configured by the same macros as `modmenu_nx.inc` (`HSML_NX_LOG`, `_TAG`, `_NAME`, `_VERSION`, `_AUTHOR`, `_ABOUT`, `_META`; `_SD`, `_SD_OK`, `_TEST_TOUCH` accepted, not used) |
| What it exports | `hsml_nx_mod_v1` -> its `HsmlNxMod` with `menuVersion = 0`, never referenced by name inside the module. Every host's election (`NxmElect`: highest version) ranks it lowest, so it never hosts; the released hosts list it like any mod |
| Finding the host | in `HsmlNxInstall` (exl_main), from constant data: every module's export (`hsnx::SymIn`), a struct inside its module's range of at least `HSML_NX_MOD_MIN_SIZE` with a name; itself by the address of its own struct; the highest `menuVersion` above 0, the lowest module address on a tie. The host's `HsmlNxHost` pointer is null until the host's exl_main ran (the HSML module, subsdk3, starts after the mods in subsdk6 and 7): it is read at every call, and a host whose struct is under `HSML_NX_HOST_MIN_SIZE` is not used |
| The `HsmlApi` it hands the mod | the PC shape: `version` 4, `size`, `Log`, `LogLevel`, `MenuRegister`, `MenuOpenPage`, `MenuIsOpen`, `MenuTakesPad`; `port` "switch"; `release` "" until the host is seen, then the host's `release` when its `size` covers it (the HSML module: "2.1.0"; a released host has none); the loader's fields 0 |
| With a host | `MenuRegister` puts the page into the module's struct (the host reads it at its first pad read) and returns 1. `MenuOpenPage` / `MenuIsOpen` / `MenuTakesPad` and `HsmlNxDot` go to the host's `HsmlNxHost` (0 until its exl_main ran: closed). `Log` / `LogLevel`: the mod's own log line as before, and the host's `Log` (the Log page) when its `size` covers it. The host feeds the page's `Input` with the pads (`HSML_IN_PAD`), so a binding row still records buttons. One log line names the host: `menu: this module's page goes into the Mod Menu of HSML 2.1.0 (menu version 4; ...)` |
| A mod's own log lines (T17) | the mod's log macro is the client's `HsmlNxLogf(fmt, ...)` (Immersive Camera `FP_LOG`, Ragdoll Button `RD_LOG`, in their `platform.hpp`): the line into the emulator log as `Logging.Log(fmt, ...)` wrote it, then onto the host's Log page through `HsmlNxHost::Log` under the mod's name, its `HSML_NX_TAG` cut off, level info. `HSML_NX_LOG` is the bare emulator log (the client's own lines; `LogLevel` forwards with its level). Volume guard: **a line goes onto the page only while the mod's log setting is at its default (`HSML_NX_LOG_FORWARD`: Immersive Camera `log = 0`, Ragdoll Button `log_rag` and `log_map` off), and at most 8 lines a second per mod; the rest stay in the emulator log, and one line says how many once their second is over** (Immersive Camera writes about 380 lines of its model at load at `log = 0`). Lines before the host's `Log` is there (the mods' exl_main runs before the HSML module's): 16 lines of 197 characters in the client's bss (3.2 KB), replayed at the next line or the mod's next menu call (`MenuIsOpen` / `MenuTakesPad`, every frame), in order, with the time of the replay; more than 16 are counted in the same line. Without a host, or one without `Log` (a released mod's menu): dropped, the emulator log as before. Nothing in the forward logs, and nothing is held across the host's call (atomics only); no file call, no new import. The host also writes each forwarded line to the emulator log, as `[hsml] [<mod>] ...` (as for `LogLevel` since 2.1) |
| Without a host | one line through `HSML_NX_LOG` in `HsmlNxInstall`, never again: `<tag> no Mod Menu: HSML not installed (...). This mod runs from its settings file`. `MenuRegister` returns 0, every menu call answers 0, `Dot` does nothing |
| Empty calls | `HsmlNxPad`, `HsmlNxFrame` (so mod code that calls them does not change), `HsmlNxHosts()` false, `HsmlNxHostName()` the host's name or "none" |
| The mods | Immersive Camera: no pad feed or frame call (`NxFpMenuFrame`: preset load and the dot only), no test touch, its `src/ui_paint.*` (the offline preview's) left out of the Switch build. Ragdoll Button: `MenuPad` / `MenuFrame` empty; its SD mount only for its own settings. The `NX_MENU_VERSION=<n>` test builds are gone: a mixed-host test takes the released zips (a full-menu build of new code would be a third kind of host) |
| Log page | the HSML module fills `hsui::Host::LogRead` from its ring (`HsLogRead` in `host/main.cpp`, handed in through `HSML_NX_LOG_READ`): the PC core's contract, the lines copied out of the ring before `line` runs. The time column is the time since HSML's first line (no clock call). `CopyText`, `ShowLogFile`, `OpenFolder` null, `sharpText` false. A mod's own copy of the menu (released, menu version 3) leaves `LogRead` null: the page says there is no log |
| bss (NSO header 0x3c, 2026-11-25) | (with the mods' log lines on the page: Immersive Camera 6.564 MB, Ragdoll Button 0.059 MB, 4 KB more each; HSML unchanged) HSML 0.403 MB (limit 1 MB; the Log page takes about 39 KB of ImGui's 2 MB arena at its first showing, from the heap), Immersive Camera 6.562 MB (released 0.10.2: 6.835), Ragdoll Button 0.055 MB (released 1.1.1: 0.374), HSML Example 0.029 MB |
| Also fixed | the HSML module imported `HsmlImAssert` (`nx_imconfig.h`'s assert), which only a mod's `sdk/hsml_menu.cpp` defines: it now has its own (logged once per site) |
| Runs that prove it | none yet (runs stopped 2026-11-25 15:00): T1 (HSML + new IC + new RD), T3 (new IC alone), the extra run (new IC + released RD 1.1.1, no HSML: IC's page in RD's menu), T6 (with Sprint-Button and Graphics-Menu), T7. Plan: `out/switch-runs/PLAN-phase2.md` |

## HSML module (2.1), as built (2026-11-25, hsml 2.1 spec Phase 1)

A module of its own (`host/main.cpp`, `sh switch/host/build.sh`), no game mod. It carries the menu below with menu version
4, so the released mods (Immersive Camera 0.10.2, Ragdoll Button 1.1.1: menu version 3) elect it and become its clients
without a rebuild. Runs in fritchii v6.1: `out/switch-runs/` (T2, T4 to T8).

| Subject | As built |
|---|---|
| Install | `HSML\exefs\subsdk3` beside the mods' folders (`<emulator>/load/0400486024DEC000/HSML/`). Another free slot works the same (run as subsdk5: T5): a module finds itself by its own address. fritchii starts a new folder disabled; the player enables HSML once in the game's Add-Ons (it is enabled when its name is in `[SeenAddOns]` and not in `[DisabledAddOns]` of `qt-config.ini`) |
| What it does itself | the npad hook (below): every controller's raw buttons and left stick through the game's GetNpadStates stubs (`OFF_NPAD_STUBS`, by the stub tag at `[x29-0x1c]`; a slot not read for 0.5 s counts as nothing held) to `HsmlNxPad`, then, while `MenuTakesPad`, the game's copy cleared (buttons and both sticks of all 16 states). The menu's frame (`HsmlNxFrame`) comes from the view hook (Frame site, 2.1.0), from the npad hook only where there is no gameplay view. The SD card under `hsmlsd` (MountSdCard, else MountSdCardForDebug), mounted at the first pad read; settings stay `OoT-Mods/mod_menu.txt`, so a player's settings carry over |
| Hook site | main+0x3469578 `ldr w8, [x21, x9, lsl #2]` (b8697aa8), an inline hook (slot x22, frame x29). The only free instruction after the five GetNpadStates paths join that is no branch, not PC-relative and has dead condition flags: 0x346956c..0x3469574 sit between Sprint-Button's `cmp w22, #9` and the two `csel` on its flags, and exlaunch's inline hook does not keep NZCV. Checked by its words and its neighbours' (Sprint-Button 0x3469568, Ragdoll 0x346957c, Immersive Camera 0x3469580: the game's word or a `b`), and the five stubs' first words. Runs after Sprint-Button's hook, before Ragdoll's and IC's; reads raw pads, so the order does not matter (probe: L3 cleared by Sprint-Button from the game's copy, raw still has it). Since 2.1.0 it makes the menu's frame only as the fallback (Frame site) |
| Frame site (2.1.0) | an inline hook at main+0x4c5064 `stp s3, s0, [x20, #48]` (2d060283) in the camera views' update (x19 the view manager, x20 the view): no branch, not PC-relative, condition flags dead (Immersive Camera's hook on the next instruction already clobbers them). Checked by its word and its neighbours' (0x4c5060 `fneg s0, s0`, 0x4c506c `cbz x8`; 0x4c5068 `ldr x8, [x19, #0x20]` is Immersive Camera's view hook: its word or a `b`). Installed only where this module hosts. `HsmlNxFrame` runs there only for the gameplay camera's view: the view's vtable is main+0x4bf8a88 and it is the view (+0x78) of the first camera of the camera manager (`[[main+0x4c86bc0]]`, count +0x20, cameras +0x28). These facts come from Immersive Camera's findings (its `IsGameplayView`); the test is written anew here (MIT-0). No gameplay view for 0.25 s (title screen, no save loaded, a cutscene camera, a loading screen): the npad hook makes the frame on every second call. Site refused (other words: another game version or another mod there): logged as a warning, the npad hook makes the frame on every call as in 2.1.0's first build (the menu works, slower). `HsmlNxPad` and `HsmlNxFrame` never run at once (one flag; a pad change that comes during a frame on another thread is handed in right after it). The site changes are logged (`[hsml] frame call: from ...`, the first 40). Why (measured 2026-11-25, `out/measure/`, 210 s of the T7 menu script each): the npad loop runs twice a game frame and the views four times, on a pool of 6 to 12 threads; one of those jobs is on the frame's critical path, and a paint (about 12 ms, 7 to 28) made there lengthens the frame by all of it. Median of each second's longest frame with the menu in use, at 4.3 paints a second: npad hook 41.2 ms (51 seconds over 50 ms), the view site for any view 45.0 ms (79), the gameplay view only 29.4 ms (0), Immersive Camera 0.10.2 hosting from its view hook 28.4 ms (0). A paint costs its time on the frame wherever it is made, so a script that repaints 4 times a second stays above 20 ms (T7 below); one press every 1.5 s: 19.6 ms. T7 with this build: `out/runs-2.1/` |
| In the list | the module's own `HsmlNxMod` is exported (name HSML, version 2.1.0, links, MIT) but not listed (`HSML_NX_NO_ENTRY`): its entry is HSML Settings. Brand "HSML Mod Menu" / "HSML"; About shows the release 2.1.0 (`HSML_NX_RELEASE`) |
| Contract (2.1) | `HsmlNxHost` gains `Log(mod, level, text)` and `release` ("2.1.0"; null in a mod's own copy), read only when `size` covers them; `HSML_NX_HOST_MIN_SIZE` is the struct before (clients take a host that has at least that). Levels `HSML_NX_LOG_INFO / _WARN / _ERROR` = hsml.h's `HSML_LOG_*` |
| Log | a ring of the newest 256 lines of 256 bytes (64 KB, bss): seq, level, mod (18 chars), text (231 chars; HSML's own lines without the emulator log's "[hsml]" tag). Read: `HsmlNxLogNewest()`, `HsmlNxLogGet(seq, &line)` (any thread; a spin lock around each copy). Every line also goes to the emulator log; a mod's lines through `HsmlNxHost::Log` (the released mods don't call it). (2.1 Phase 2: each line also keeps its time, ms since the first line, so the text has 227 chars; the Log page reads the ring, see Clients) |
| First seconds | (2.1.0) no hold: the hooks work from their first call. Phase 1's build held the npad hook 5 s (`HOLD_S`) because fritchii v6.1 had lost its GPU device about 0.85 s after the game's first frame in 6 of about 27 starts with the module. The baseline of 2026-11-25 (`out/measure/partA`, 30 starts each, the same files, HSML on or off in Add-Ons): with the module 2 of 30 lost the device, without it 5 of 30 (Fisher p = 0.42), same signature in both ("Device loss occurred", host crash on thread GPUBack, 0.82 to 0.89 s after the first present). The loss is the emulator's own, so the hold went. Starts of the 2.1 runs without the hold: `out/runs-2.1/starts.csv` |
| Screen hooks refused | logged as an error, no menu for anyone (as before); the pad hook still clears nothing then (`MenuTakesPad` is 0) |
| Memory | bss 0.41 MB (NSO header 0x3c); the menu's 26 MB come from the heap at the first opening, as below |
| Probe | `sh switch/host/build.sh probe`: the hook, the raw pads (each change: game copy against raw), the mount and the log, no menu |

## Phase S2 design (2026-11-21)

Decided by the user 2026-11-21: variant A (every mod carries the menu, nothing extra to install), shown to players
as "Mod Menu"; HSML stays the name of the PC loader and of this kit. The Switch part lives here in `hsml/nx/` so
other authors can build the menu into their Switch mods. Proofs: `oot-first-person/docs/findings/switch-menu.md`
(section "One menu for several mod modules"), test code `src/nx_probe.inc` in both mods. (2.1: replaced by the hsml
2.1 spec: the HSML module hosts, new mod builds are clients without a menu, see the top; the folder is `hsml/switch/`,
and the menu reads "HSML Mod Menu".)

Built 2026-11-21 (Phase S2) and run in fritchii v6.1: both mods together, each alone, Ragdoll with menu version 2 as
the host. The plan below stands; where the build differs:

| Subject | As built |
|---|---|
| Files here | `hsml_nx.h` (contract), `modmenu_nx.inc` (host + the mod's `HsmlApi`), `nx_imconfig.h`, and `nx_fs.hpp`: SD card text files without a file call that can fail, and symbols of other modules by name (both mods use it; Ragdoll's `CfgLoad` / `CfgSave` too) |
| A mod's side | defines `HSML_NX_LOG / _TAG / _SD / _SD_OK / _NAME / _VERSION / _AUTHOR / _ABOUT` (optional `_TEST_TOUCH`), includes `modmenu_nx.inc`, calls `HsmlNxInstall()` then `HsmlMenuRegister(api, ...)` in exl_main, `HsmlNxPad(buttons, lx, ly)` on every pad read, `HsmlNxFrame()` once per frame, optionally `HsmlNxDot(wanted, px, rgba)` (2.1: a mod includes `client/hsml_client.inc`; the pad and frame calls are empty there) |
| Memory (changed 2026-11-21, after the user's play test froze) | at the menu's first opening the process's heap is made 26 MB longer (`svcSetHeapSize`; the heap's size now is read with `svcQueryMemory`) and the new end is the menu's: 24 MB pixels (pool of 2 images + work picture), then 2 MB for ImGui with a first-fit allocator of its own (`NxmArenaAlloc`; 0.1 MB in use at the first frame). Nothing comes from the game's `malloc`: its heap had 24 to 28 MB free in play, the first build's `aligned_alloc(24 MB)` left 0 MB and the game's next allocation got null (frozen seconds later, in game code). Refused: log, no menu, settings files work. Only ImGui's arena running full falls back to the game's `malloc` (logged) |
| Dot | its 64 x 64 image has a 64 KB pool of its own in the module's bss, so a dot never takes the menu's memory |
| Pages | read at the first pad read or frame of the host (all exl_mains are done then), not at the first opening: a page's Input must see the pads before that |
| Pads | First Person feeds the host from its per-frame call (its own pad read, also while closed: the menu's own gesture needs them), not from view.inc (2.1: no mod feeds pads; the HSML module reads them in its npad hook) |
| Shortcut and gesture on the same buttons | either may run first here (two modules, two hooks): a mod's shortcut right after the menu's gesture only picks the page (as on PC), and the gesture right after a mod's shortcut opened or closed the menu does nothing. 0.5 s each |
| Panel | 768 x 534 px per 100 % (2026-11-26: the height a fifth lower, was 667) for the page plus 222 px for the mod list while it is out; at most 60 % x 92 % of the screen and 1536 x 1328 px. Drag-resize (user 2026-11-21): a touch going down on the right or bottom edge (28 touch px outside, 10 inside; the corner both) drags it; the page size per 100 % goes to `win_w` / `win_h` (the PC keys, at least 360 x 300), saved on lift; ImGui gets no touch during the drag. Title bar (2.1.3, user 2026-12-02: as on PC): the menu window has its title bar (name and version, the X closes the menu; no fold arrow); a touch going down on it (left of the X) moves the panel with the finger. The panel starts at the left, centred in height; after a move or an edge drag its top left stays where it is (a share of the screen, kept whole on it), until the game closes (not saved, as the PC window's place) |
| Small screens | `hsui::ScreenScale(k)` (new, neutral): under 1080 rows the menu's own measures shrink with the style. Not run (fritchii shows 1440 rows) |
| menu.cpp | `Host::brand` / `brandShort`; the info's Folder row only where a mod has a folder |
| Controller pass-through (user 2026-11-21, replaces "the pads always work the menu") | the "The controller works the menu (off: the game keeps it)" box shows where a mouse or a finger can work the menu instead: `Host::pc` or the new `Host::touch` (Switch: the sdk's touch functions were found). Off (`pass_input = 1` in `mod_menu.txt`): `TakesPad` is false, so the game and the mods keep the pads, the pads are not fed to ImGui (`FeedPad(0, 0, 0)`, as `ui/ui.cpp`), touch works the menu; the menu's own gesture and the mods' shortcuts open and close it as before. Hint when off: "Touch works the menu; the game keeps the controller". No touch functions in the sdk: the box is hidden and the setting read as off. The mods needed no change (both already ask `MenuTakesPad()` for the pads and `MenuOpen()` for the rest) |
| Settings | read at that first pad read through the host mod's SD mount (Ragdoll mounts the card then, if its settings were not read yet) (2.1: through the HSML module's mount `hsmlsd`) |
| Test builds | `NX_MENU_VERSION=<n> sh build.sh` in a mod: that menu version, output in `work/nx-test/` (2.1: removed; the mods build as clients only) |

Measured: bss First Person 5.48 MB, Ragdoll 0.32 MB (NSO header, 0x3c); 60 fps with the menu open; 10 openings in a
row without an error. Runs: `oot-first-person/work/nx-test/s2/` (logs, pictures, `step.sh`). The freeze, its cause and
the runs after the fix (880 s, the menu open 760 s): `oot-first-person/docs/findings/switch-menu.md`, section
"Freeze after the first opening"; `oot-first-person/work/nx-test/freeze/`.

Not known: whether the process's heap can grow on real hardware (the emulator had 130 MB of the process's 9809 MB
free); the game calling `nn::os::SetMemoryHeapSize` again later would cut the menu's memory off (not seen).

## Parts

| Part | Where | Note |
|---|---|---|
| Menu | `ui/menu.cpp`, `ui/menu.hpp` | unchanged logic. No std containers, small statics: fine in a module. Needs one neutral change: a brand text in `hsui::Host` (null = "HSML"; Switch passes "Menu" / "Mod Menu") for the list's first entry, the strip chip, the top line, the About line and the settings file's comment |
| Painter | `ui/ui_paint.cpp/.hpp` | identical to First Person's `src/ui_paint.*` (diff is empty): the mods' Switch builds take hsml's |
| Switch host | new `nx/modmenu_nx.inc` (2.1: `switch/`) | First Person's `src/overlay_nx.inc` generalized (screen path, images, touch, frame, paint). Included into the mod's one translation unit, configured by macros: the mod's log macro, its SD mount name, its name / version / about (2.1: only the HSML module includes it) |
| Contract between modules | new `nx/hsml_nx.h` (C) (2.1: `switch/`) | below |
| ImGui config | new `nx/nx_imconfig.h` (2.1: `switch/`) | `sdk/hsml_imconfig.h` plus IMGUI_DISABLE_DEBUG_TOOLS, _FILE_FUNCTIONS, _DEFAULT_SHELL_FUNCTIONS. Every Switch mod must use this one file: the struct sizes must match |
| Mod side | `sdk/hsml_menu.cpp/.hpp` unchanged | the Switch host hands the mod a small `HsmlApi` (version 3: Log, MenuRegister, MenuOpenPage, MenuIsOpen, MenuTakesPad; the rest 0), so a mod registers its page with the same `HsmlMenuRegister(...)` call as on PC (2.1: `client/hsml_client.inc` hands it, version 4 with `LogLevel`) |

## Contract (`hsml_nx.h`)

Each module exports one data symbol, a pointer set by relocation (never by code), default visibility, never
referenced by that name inside the module:

    struct HsmlNxHost { uint32_t size; void (*OpenPage)(const char* mod); int (*IsOpen)(void); int (*TakesPad)(void);
                        void (*Dot)(int wanted, float px, const float* rgba); };
    struct HsmlNxMod  { uint32_t size, menuVersion;            // constant data: readable before any exl_main ran
                        const char *name, *version, *author, *about;
                        const HsmlMenuPage* page;              // set in the module's own exl_main
                        const HsmlNxHost* host; };             // set by the module that hosts, in its exl_main
    extern "C" HsmlNxMod* hsml_nx_mod_v1;

- **Who hosts:** the module with the highest `menuVersion`, lowest address on a tie. Every module computes this in
  its own exl_main from constant data, so the order of the exl_mains does not matter (all modules are mapped and
  relocated before the first one: proven). The host must install its two screen hooks in exl_main: the graphics
  table loads early.
- **Self:** a module finds itself by the address of its own struct inside a module's range, never by
  `exl::util::modules::GetSelfStart()` (it names the first exlaunch module in every module: proven).
- **Modules:** `exl::util::GetModuleInfo` over `ModuleIndex`, the dynamic symbols read as ELF (`NxProbeSymIn` in
  `nx_probe.inc`).
- **Pages:** the host reads the others' `page` at the menu's first opening (all exl_mains are long done), then
  `hsui::ModSeen(name, "", "name = ..\nversion = ..\n...", MOD_RUNNING)` and `hsui::Register`. `Register` already
  refuses a page built with another ImGui (the entry then says so).
- **Clients:** `MenuOpen / MenuTakesPad / MenuToggle` of a mod that does not host go to the host's `HsmlNxHost`
  (null until the host's exl_main ran: treat as closed).

## Host behaviour

| Subject | Plan |
|---|---|
| Pixel memory | (plan, replaced: see Memory in the table at the top) 24 MB (pool 16.4 + work picture 8.2, rounded to 2 MB) with `aligned_alloc(65536, n)` found by name in main, at the menu's first opening on the game thread (`NxProbeRtAlloc`). `nn::os::AllocateMemoryBlock` refuses (0x1003). None: log, no menu, settings files still work |
| ImGui's memory | (plan, replaced: see Memory at the top) allocator functions = the game's `malloc` / `free` (found by name in main), else the module's own. Ragdoll's module heap is 20 KB; First Person's 4 MB heap can shrink later |
| Open / close | port `ui/ui.cpp`: `SetOpen(on, own)`, `HsmlUiOpenPage` (a mod's shortcut right after the menu's own gesture only picks the page: 500 ms rule), `PadCombine` (HSML_IN_PAD to the pages first, mute while a page records a button, then `hsui::PadGesture`) |
| Pads | each mod's own npad hook already calls `MenuPad(buttons, lx, ly)`, `MenuToggle()` on its shortcut, and clears the game's states while `MenuTakesPad()` (First Person `OnNpadLoop` / view.inc, Ragdoll `OnInput`). Only the host's `MenuPad` feeds the menu; a client's does nothing (2.1: the HSML module's npad hook) |
| Frame | from the host mod's per-frame call, one thread, at most 70 / s: First Person `MenuFrame()` in `OnView` (as today), Ragdoll from `OnInput` (new on Switch) (2.1: from the HSML module's npad hook; 2.1.0: from its view hook, the gameplay camera's view, see Frame site) |
| Centre dot | First Person's crosshair dot stays a host service (`HsmlNxHost::Dot`): the page's Overlay draws on ImGui's background list, which the CPU painter can't put on the whole screen |
| Settings | `sdmc:/OoT-Mods/mod_menu.txt` through the mod's SD mount, with the no-failing-call rule (`NxThere` first: First Person's `host_nx.inc`). Read at the first opening, written by `Host.Save` |
| `hsui::Host` | pc = false, panel = true, Log, Save; KeyName / CaptureKey / Capturing / OnOff / ImageCount / Image null (menu.cpp checks each) |

## Mod changes

| Mod | Change |
|---|---|
| Both | `build.sh` (Switch): copy from `$HSML` (`../hsml`, as the PC builds): `ui/menu.cpp`, `ui/menu.hpp`, `ui/ui_paint.*`, `sdk/hsml_menu.*`, `nx/*`, `hsml.h` (menu.hpp includes `../hsml.h`: put it one folder above `source/program`), `nx/nx_imconfig.h` as `imconfig.h` (2.1: the client's list, see the top) |
| First Person | `src/overlay_nx.inc` goes (the host replaces it); `platform.hpp` Switch: the Nx* menu functions map to the host's; a new `HOST_SHARED` (true on PC and Switch) replaces `!HOST_PC` where menu.inc hides what the shared menu owns: the Menu size row (608), "changes not saved yet" (2747), the Save button (2790), the hint line (2734). `HOST_PC` stays for keyboard / mouse rows. `FpBuildMenu` remains for the offline preview only. Registration in `hooks_switch.inc` as `hookshot/hs_rt.cpp` 508-582 (draw, dirty, save; Input for a binding row recording pad buttons) |
| Ragdoll | Switch build gets ImGui + `-DRD_MENU` (its probe build does this: `-Wno-error=array-bounds -Wno-error=format-truncation`); `platform.hpp` Switch stubs become real; registration as `hookshot/hs_rt.cpp` 144-203 (`RdMenuBindPad`, `RdMenuClosed`); the frame call in `OnInput`. Its `CfgLoad / CfgSave` call nn::fs functions that can fail (missing file): to check before Save is trusted |

## Checks (the spec's Switch tests S1 to S9, proposed)

Emulator: both mods together (one panel, both pages, Save per mod), each alone, a build of Ragdoll with a higher
`menuVersion` (Ragdoll hosts, First Person is the client, the dot still shows), bss of both modules from the NSO
header (offset 0x3c). PC: `sh hookshot/build.sh` in each mod, `sh build.sh` and `sh build.sh ui-check "<Triforce>\mods"`
here. Test tools and rules: `oot-first-person/CLAUDE.md`; `oot-first-person/work/nx-probe/run.sh` puts two module
files in, starts fritchii in the background, loads the save, opens the menu and takes a picture.
