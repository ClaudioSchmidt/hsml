# Mod Menu on Switch: design for Phase S2 (2026-11-21)

Decided by the user 2026-11-21: variant A (every mod carries the menu, nothing extra to install), shown to players
as "Mod Menu"; HSML stays the name of the PC loader and of this kit. The Switch part lives here in `hsml/nx/` so
other authors can build the menu into their Switch mods. Proofs: `oot-first-person/docs/findings/switch-menu.md`
(section "One menu for several mod modules"), test code `src/nx_probe.inc` in both mods.

Built 2026-11-21 (Phase S2) and run in fritchii v6.1: both mods together, each alone, Ragdoll with menu version 2 as
the host. The plan below stands; where the build differs:

| Subject | As built |
|---|---|
| Files here | `hsml_nx.h` (contract), `modmenu_nx.inc` (host + the mod's `HsmlApi`), `nx_imconfig.h`, and `nx_fs.hpp`: SD card text files without a file call that can fail, and symbols of other modules by name (both mods use it; Ragdoll's `CfgLoad` / `CfgSave` too) |
| A mod's side | defines `HSML_NX_LOG / _TAG / _SD / _SD_OK / _NAME / _VERSION / _AUTHOR / _ABOUT` (optional `_TEST_TOUCH`), includes `modmenu_nx.inc`, calls `HsmlNxInstall()` then `HsmlMenuRegister(api, ...)` in exl_main, `HsmlNxPad(buttons, lx, ly)` on every pad read, `HsmlNxFrame()` once per frame, optionally `HsmlNxDot(wanted, px, rgba)` |
| Memory (changed 2026-11-21, after the user's play test froze) | at the menu's first opening the process's heap is made 26 MB longer (`svcSetHeapSize`; the heap's size now is read with `svcQueryMemory`) and the new end is the menu's: 24 MB pixels (pool of 2 images + work picture), then 2 MB for ImGui with a first-fit allocator of its own (`NxmArenaAlloc`; 0.1 MB in use at the first frame). Nothing comes from the game's `malloc`: its heap had 24 to 28 MB free in play, the first build's `aligned_alloc(24 MB)` left 0 MB and the game's next allocation got null (frozen seconds later, in game code). Refused: log, no menu, settings files work. Only ImGui's arena running full falls back to the game's `malloc` (logged) |
| Dot | its 64 x 64 image has a 64 KB pool of its own in the module's bss, so a dot never takes the menu's memory |
| Pages | read at the first pad read or frame of the host (all exl_mains are done then), not at the first opening: a page's Input must see the pads before that |
| Pads | First Person feeds the host from its per-frame call (its own pad read, also while closed: the menu's own gesture needs them), not from view.inc |
| Shortcut and gesture on the same buttons | either may run first here (two modules, two hooks): a mod's shortcut right after the menu's gesture only picks the page (as on PC), and the gesture right after a mod's shortcut opened or closed the menu does nothing. 0.5 s each |
| Panel | 768 x 667 px per 100 % for the page plus 222 px for the mod list while it is out; at most 60 % x 92 % of the screen and 1536 x 1328 px. Drag-resize (user 2026-11-21): a touch going down on the right or bottom edge (28 touch px outside, 10 inside; the corner both) drags it; the page size per 100 % goes to `win_w` / `win_h` (the PC keys, at least 360 x 300), saved on lift; the panel stays centred in height (height = 2 x finger - screen); ImGui gets no touch during the drag |
| Small screens | `hsui::ScreenScale(k)` (new, neutral): under 1080 rows the menu's own measures shrink with the style. Not run (fritchii shows 1440 rows) |
| menu.cpp | `Host::brand` / `brandShort`; the info's Folder row only where a mod has a folder |
| Controller pass-through (user 2026-11-21, replaces "the pads always work the menu") | the "The controller works the menu (off: the game keeps it)" box shows where a mouse or a finger can work the menu instead: `Host::pc` or the new `Host::touch` (Switch: the sdk's touch functions were found). Off (`pass_input = 1` in `mod_menu.txt`): `TakesPad` is false, so the game and the mods keep the pads, the pads are not fed to ImGui (`FeedPad(0, 0, 0)`, as `ui/ui.cpp`), touch works the menu; the menu's own gesture and the mods' shortcuts open and close it as before. Hint when off: "Touch works the menu; the game keeps the controller". No touch functions in the sdk: the box is hidden and the setting read as off. The mods needed no change (both already ask `MenuTakesPad()` for the pads and `MenuOpen()` for the rest) |
| Settings | read at that first pad read through the host mod's SD mount (Ragdoll mounts the card then, if its settings were not read yet) |
| Test builds | `NX_MENU_VERSION=<n> sh build.sh` in a mod: that menu version, output in `work/nx-test/` |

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
| Switch host | new `nx/modmenu_nx.inc` | First Person's `src/overlay_nx.inc` generalized (screen path, images, touch, frame, paint). Included into the mod's one translation unit, configured by macros: the mod's log macro, its SD mount name, its name / version / about |
| Contract between modules | new `nx/hsml_nx.h` (C) | below |
| ImGui config | new `nx/nx_imconfig.h` | `sdk/hsml_imconfig.h` plus IMGUI_DISABLE_DEBUG_TOOLS, _FILE_FUNCTIONS, _DEFAULT_SHELL_FUNCTIONS. Every Switch mod must use this one file: the struct sizes must match |
| Mod side | `sdk/hsml_menu.cpp/.hpp` unchanged | the Switch host hands the mod a small `HsmlApi` (version 3: Log, MenuRegister, MenuOpenPage, MenuIsOpen, MenuTakesPad; the rest 0), so a mod registers its page with the same `HsmlMenuRegister(...)` call as on PC |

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
| Pads | each mod's own npad hook already calls `MenuPad(buttons, lx, ly)`, `MenuToggle()` on its shortcut, and clears the game's states while `MenuTakesPad()` (First Person `OnNpadLoop` / view.inc, Ragdoll `OnInput`). Only the host's `MenuPad` feeds the menu; a client's does nothing |
| Frame | from the host mod's per-frame call, one thread, at most 70 / s: First Person `MenuFrame()` in `OnView` (as today), Ragdoll from `OnInput` (new on Switch) |
| Centre dot | First Person's crosshair dot stays a host service (`HsmlNxHost::Dot`): the page's Overlay draws on ImGui's background list, which the CPU painter can't put on the whole screen |
| Settings | `sdmc:/OoT-Mods/mod_menu.txt` through the mod's SD mount, with the no-failing-call rule (`NxThere` first: First Person's `host_nx.inc`). Read at the first opening, written by `Host.Save` |
| `hsui::Host` | pc = false, panel = true, Log, Save; KeyName / CaptureKey / Capturing / OnOff / ImageCount / Image null (menu.cpp checks each) |

## Mod changes

| Mod | Change |
|---|---|
| Both | `build.sh` (Switch): copy from `$HSML` (`../hsml`, as the PC builds): `ui/menu.cpp`, `ui/menu.hpp`, `ui/ui_paint.*`, `sdk/hsml_menu.*`, `nx/*`, `hsml.h` (menu.hpp includes `../hsml.h`: put it one folder above `source/program`), `nx/nx_imconfig.h` as `imconfig.h` |
| First Person | `src/overlay_nx.inc` goes (the host replaces it); `platform.hpp` Switch: the Nx* menu functions map to the host's; a new `HOST_SHARED` (true on PC and Switch) replaces `!HOST_PC` where menu.inc hides what the shared menu owns: the Menu size row (608), "changes not saved yet" (2747), the Save button (2790), the hint line (2734). `HOST_PC` stays for keyboard / mouse rows. `FpBuildMenu` remains for the offline preview only. Registration in `hooks_switch.inc` as `hookshot/hs_rt.cpp` 508-582 (draw, dirty, save; Input for a binding row recording pad buttons) |
| Ragdoll | Switch build gets ImGui + `-DRD_MENU` (its probe build does this: `-Wno-error=array-bounds -Wno-error=format-truncation`); `platform.hpp` Switch stubs become real; registration as `hookshot/hs_rt.cpp` 144-203 (`RdMenuBindPad`, `RdMenuClosed`); the frame call in `OnInput`. Its `CfgLoad / CfgSave` call nn::fs functions that can fail (missing file): to check before Save is trusted |

## Checks (the spec's Switch tests S1 to S9, proposed)

Emulator: both mods together (one panel, both pages, Save per mod), each alone, a build of Ragdoll with a higher
`menuVersion` (Ragdoll hosts, First Person is the client, the dot still shows), bss of both modules from the NSO
header (offset 0x3c). PC: `sh hookshot/build.sh` in each mod, `sh build.sh` and `sh build.sh ui-check "<Triforce>\mods"`
here. Test tools and rules: `oot-first-person/CLAUDE.md`; `oot-first-person/work/nx-probe/run.sh` puts two module
files in, starts fritchii in the background, loads the save, opens the menu and takes a picture.
