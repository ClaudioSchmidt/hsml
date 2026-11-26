# HSML example mod for Switch

The smallest Switch / emulator mod with a page in HSML's Mod Menu: a tick box and a slider, saved to its own text file
on the SD card, and a line in the log. It carries no menu of its own; the HSML module hosts the menu and shows this
page in its list. Copy this folder to start a mod.

| File | What |
|---|---|
| `main.cpp` | the mod: its name for the menu (`HSML_NX_*`), the page (plain Dear ImGui), its settings file, `exl_main` |
| `build.sh` | exlaunch + Dear ImGui build into `out/switch/HSML Example/exefs/subsdk4` |

What the build adds from this repo: `switch/client/hsml_client.inc` (finds the HSML module, hands the mod the same
`HsmlApi` as on PC; design: `switch/DESIGN.md`, "Clients"), `switch/hsml_nx.h` (the contract between modules),
`switch/nx_fs.hpp` (SD card files without a call that can fail), `sdk/hsml_menu.*` (`HsmlMenuRegister`, as on PC),
`hsml.h`, and `switch/nx_imconfig.h` as Dear ImGui's `imconfig.h` (the same file in every Switch mod).

## Build

From Git Bash, in the hsml folder: `sh example/switch/build.sh`. Needs devkitPro (devkitA64), exlaunch at `f9f4b0d` in
`vendor/exlaunch` and Dear ImGui v1.91.9 in `vendor/imgui` (the commands are at the top of `build.sh`).

## Install

1. HSML: its folder `HSML` (with `exefs/subsdk3`) in the game's mod folder, enabled.
2. This mod: the folder `HSML Example` (with `exefs/subsdk4`) beside it. In fritchii:
   `%APPDATA%\fritchii\load\0400486024DEC000\HSML Example\exefs\subsdk4`. A new folder starts disabled: enable it in
   the game's Add-Ons.
3. Open the menu (R3 twice): "HSML Example" is in the list. Save writes `sdmc:/OoT-Mods/hsml_example.txt`.

Without HSML the mod logs `[hsml_example] no Mod Menu: HSML not installed` once and runs from its settings file.

## Your own mod

- Change the `HSML_NX_*` lines, the page, the file name and the SD card's mount name (one per module).
- A free `subsdk` slot: 0 to 9 per game; two folders with the same slot drop one without an error. Change `OUT` in
  `build.sh`.
- No `nn::fs` call that can fail while the game starts (it ends the game): go through `hsnx::ReadText`, `WriteAt`,
  `MakeDir`. An sdk function the game's modules have but yours does not import: find it by name (`hsnx::Sym`).
- Your game hooks go into `exl_main` after `exl::hook::Initialize()`.
