# HSML

HSML is the mod loader and in-game Mod Menu I use for my mods of The Legend of Zelda: Ocarina of Time (Switch 2).

- PC ports (Hookshot, Longshot, Triforce, ReLink; Windows and Linux): it loads code mods and draws one menu for all of them.
- Switch / emulator: it is the module that hosts that menu for every mod.

| | |
|---|---|
| Version | 2.1.5 (API version 4, Switch menu version 4) |
| Runs on | Windows, Linux, Switch / emulator |
| Game | OoT (Switch 2) 1.1.1, title 0400486024DEC000 |
| Download | [GameBanana](https://gamebanana.com/tools/25276) |
| License | MIT-0 (MIT No Attribution) |
| Mods using it | [Immersive Camera](https://github.com/ClaudioSchmidt/oot-immersive-camera), [Ragdoll Button](https://github.com/ClaudioSchmidt/oot-ragdoll-button) |
| Write your own mod | [Write a mod](#write-a-mod), [docs/WRITING-A-MOD.md](docs/WRITING-A-MOD.md), [AGENTS.md](AGENTS.md) |

## Tested

HSML 2.1.0 with two mods, 2026-11-26; Hookshot v3.0.2 2026-11-27. Linux: in WSL with a software renderer.

| System | Port / emulator | Version | Mods load | Menu opens | Menu in a save |
|---|---|---|---|---|---|
| Windows | Hookshot | v3.0.2 | yes | yes | yes |
| Windows | Hookshot | v2.3.2 | yes | yes | yes |
| Windows | Triforce | v0.8.3 | yes | yes | yes |
| Windows | ReLink | v0.7.9.4 | yes | yes | yes |
| Windows | Longshot | v3.2.0 | yes | yes | yes |
| Windows | Fritchii | v6.5 | yes | yes | yes |
| Windows | Lichii | build-410 | yes | yes | yes |
| Linux | Hookshot | v3.0.2 | yes | yes | not yet |
| Linux | Hookshot | v2.3.2 | yes | yes | not yet |
| Linux | Triforce | v0.8.3 | yes | yes | not yet |
| Linux | Longshot | v3.2.0 | yes | yes | not yet |
| Linux | Fritchii, Lichii | | not tested | | |
| Switch 2 | hardware | | not tested | | |

A port update can break a mod until the mod is updated. Tests per release: [docs/CHANGELOG.md](docs/CHANGELOG.md).

## Install

**Windows**

1. Find the game folder of your port (table below).
2. Extract the PC zip there: `mfplat.dll`, `dwmapi.dll` and `hsml\` sit beside the game's exe (or beside `bin\`).
3. Extract each mod into the same folder: its files go to `mods\<mod name>\`.
4. Start the game as the table says. `hsml.log` in the game folder lists each mod as `loaded`, or why not.

| Port | Game folder (extract here) | Start |
|---|---|---|
| Hookshot, ReLink | the folder holding `bin\` | as usual |
| Triforce | the folder holding `Triforce.exe` | as usual |
| ReKarina | `game\` (holds `Rekarina.exe`) | as usual |
| Longshot v3.x | the folder holding `bin\` | as usual |
| Longshot 4.x (Longshot Launcher) | Launcher > Versions > open your version's folder > `builds\` > the one folder in it (`default` or a random name). It holds `longshot-game.exe` | **`Longshot.exe` in the version's folder** (make a desktop shortcut). If the launcher's Play starts the game with no mods and no `hsml.log`, start it this way. Longshot's sandbox is off by default; if you turned it on (`HOS_SANDBOX`), turn it off |

- Longshot 4.x: a new version gets a new folder. Install HSML and the mods there again.
- Longshot 4.x: romfs / exefs mods still go through the launcher's own mod list; only HSML mods go to `mods\` in the game folder.

**Linux**

1. Extract the Linux zip into the port's folder: the one holding `bin/`.
2. Extract each mod's Linux zip into the same folder.
3. Start the game with `sh hsml/hsml-start.sh`. A port other than Hookshot: `sh hsml/hsml-start.sh bin/<its program>`.
4. `hsml.log` in the game folder lists each mod as `loaded`, or why not.

**Switch / emulator**

1. Copy the Switch zip's folder `HSML` into the game's mod folder. fritchii: `%APPDATA%\fritchii\load\0400486024DEC000\`.
2. Enable HSML once in the game's Add-Ons list: a new mod folder starts disabled.
3. Each mod goes in its own folder beside `HSML`.
4. Start the game and press R3 twice: the HSML Mod Menu opens.

| | Windows | Linux | Switch / emulator |
|---|---|---|---|
| Starts HSML | `mfplat.dll`, `bin\mfplat.dll`, `dwmapi.dll` (ReKarina) | `hsml/hsml-start.sh`, `hsml/libhsml_preload.so` | the system |
| Core | `hsml\hsml.dll` | `hsml/libhsml.so` | `HSML/exefs/subsdk3` |
| Menu | `hsml\hsml-ui.dll` | `hsml/libhsml-ui.so` | in `subsdk3` |
| A mod | `mods\<name>\hsml\<mod>.dll` | `mods/<name>/hsml/<mod>.so` | `<mod folder>/exefs/subsdkN` |
| A mod's info | `mods\<name>\mod.txt`, `banner.png` | the same | built into the module |
| Log | `hsml.log`, `hsml\hsml-1.log`, `hsml\hsml-2.log` | the same | the emulator's log, lines tagged `[hsml]` |
| Menu settings | `hsml\hsml.txt` | `hsml/hsml.txt` | `sdmc:/OoT-Mods/mod_menu.txt` |
| Update | extract over the old version | extract over the old version | replace the folder `HSML` |
| Uninstall | delete `mfplat.dll` (root and `bin\`), `dwmapi.dll`, `hsml\` and the mods | delete `hsml/` and the mods | delete the folder `HSML` |

- Windows, from 1.2 or older: first delete `dbghelp.dll` and `winmm.dll` (root and `bin\`).
- Windows, Linux: a mod is off when its folder name starts with `_` or `-`.
- Linux: started any other way (the port's launcher, the AppImage's Play) the game runs without HSML.
- Linux, Steam (the game as a non-Steam game), launch options:
  `LD_PRELOAD="/full/path/hsml/libhsml_preload.so:$LD_PRELOAD" %command%`
- Linux: the ports need glibc 2.35 or newer; so does HSML.
- Switch, a mod's log says `no Mod Menu: HSML not installed`, or a mod is missing: another mod folder ships `subsdk3`
  too. Rename `HSML\exefs\subsdk3` to a slot no other folder uses (`subsdk0` to `subsdk9`).

## Menu

| Input | Action | Where |
|---|---|---|
| R3 twice | Open / close the menu | all |
| Insert | Open / close the menu | Windows, Linux |
| R / L, Page Down / Page Up | Next / previous mod | all (keys: Windows, Linux) |
| A, double click on a name | The mod's settings | all |
| B, Esc | Back to the list | all |
| Minus, F2 | Mod list at the side or in the top line | all |
| Title bar arrow | Fold the menu to its bar; the game has the controller while folded | Windows, Linux |
| Title bar X | Close the menu | Windows, Linux |
| Touch | Works the menu; drag the panel's title bar to move it, its right or bottom edge to resize it | Switch / emulator |

| To | Go to |
|---|---|
| Change the open buttons (1 or 2 buttons, tap / double tap / hold, time, PC key) | HSML Settings, Controls |
| Let the game keep the controller while the menu is open | HSML Settings, Controller input in menu |
| Read the log (live, filter by level and by mod; PC: Copy, Open folder) | HSML Settings, Show log |
| Turn a mod off (PC) | its info, untick Enabled; it takes effect at the next start |
| See why a mod did not load (PC) | the red cross in the list; its info says "Not loaded:" and the reason |

- Windows, Linux: the keyboard and the mouse keep playing the game while the menu is open; the mouse works the menu.
- Windows, Linux: when a mod did not load, one line shows at start: "1 mod did not load: open the menu, Log". On / off: HSML Settings, Start notice.
- Every "Not loaded" reason: [docs/MOD-TXT.md](docs/MOD-TXT.md).

## Write a mod

### What a mod is

| | Windows | Linux | Switch / emulator |
|---|---|---|---|
| File | a DLL: `mods\<Name>\hsml\<mod>.dll` | a `.so`: `mods/<Name>/hsml/<mod>.so` | an exlaunch module: `<mod folder>/exefs/subsdkN` |
| Loaded by | HSML | HSML | the system |
| Entry | the export `HsmlInit(api, modDir)` | the same | `exl_main`, then `HsmlNxInstall()` |
| Hooks | `HookGuest(name, HS_MAIN + offset, detour)`: a game function by its Switch address | the same | exlaunch hooks at main + offset |
| Menu page | `HsmlMenuRegister(...)`, drawn with Dear ImGui 1.91.9 | the same | the same call |
| Name, version, links | `mod.txt` | `mod.txt` | the `HSML_NX_*` defines |
| Settings | the mod's own text file | the same | the same, on the SD card |
| Model to copy | `example/example.cpp`, `example/mod.txt` | the same source | `example/switch/main.cpp` |

One source can build all three: both mods above do.

### Quick start (Windows)

1. Install: Git Bash, msys2 with ucrt64 g++ (`C:\msys64\ucrt64\bin`), the Vulkan SDK (headers), Python 3.
2. Get the source and Dear ImGui:
   ```sh
   git clone https://github.com/ClaudioSchmidt/hsml && cd hsml
   git clone --depth 1 -b v1.91.9 https://github.com/ocornut/imgui vendor/imgui
   ```
3. Build: `sh build.sh`. Result in `out/`: HSML itself and `hsml-example.dll`.
4. Install HSML in a port (the PC zip, or the files of `out/` as in the table above).
5. Copy `out/hsml-example.dll` to `<game>\mods\HSML Example\hsml\`, and `example/mod.txt` and `example/banner.png` to
   `<game>\mods\HSML Example\`.
6. Start the game and load a save. `hsml.log` lists the mod as `loaded`; `<game>\hsml-example.log` has Link's
   position; the menu lists "HSML Example" with its page.
7. Copy `example/` to your own folder, change `example.cpp` and `mod.txt`, and build it with the `hsml-example.dll`
   line of `build.sh`.

Linux: `sh build.sh linux` (in the repo, on Linux or in WSL) builds `out/linux/hsml-example.so`. Switch:
`sh example/switch/build.sh` builds `out/switch/HSML Example/exefs/subsdk4`.

### What you build against

| File | Gives |
|---|---|
| `hsml.h` | the C API: `HsmlApi`, `HsmlMenuPage`, `HsmlMenuFrame`, `HSML_VERSION` |
| `sdk/hsml_mod.hpp`, `.cpp` | `HsmlModStart`, guest memory (`P`, `Rd`), `HookGuest`, `HostOfGuest`, guest calls (`CallGuest`, `ToGuest`, `FromGuest`, `InHook`), `HsLog`, `Ticks`, `GameDir`, `PortName` |
| `sdk/hsml_menu.hpp`, `.cpp` | `HsmlMenuRegister`, `HsmlMenuExtra` (overlay, input), `HsmlMenuOpen`, `HsmlMenuIsOpen`, `HsmlMenuTakesPad`, `HsmlMenuScale` |
| `sdk/hsml_kit.hpp` | the menu kit (header only, namespace `hsk`): sections, label column and rows, tick, slider, choice, tabs, help box, binding rows, a button that asks first |
| `sdk/hsml_imconfig.h` | the Dear ImGui config every PC mod builds with |
| `switch/client/hsml_client.inc` | Switch: what a mod includes; gives the same `HsmlApi` |
| `switch/hsml_nx.h`, `switch/nx_fs.hpp`, `switch/nx_imconfig.h` | Switch: the contract between modules, SD card files, the Dear ImGui config |

### The smallest mod

```cpp
#include "hsml_mod.hpp"

const u64 F_LINK = HS_MAIN + 0x2c215e0;   // Link's update: Switch main + 0x2c215e0
GuestFn o_link;

u64 D_link(Ctx* c, u64 a, u64 b, u64 d) {
    static int calls;
    const float* pos = P<float>(c->x[0] + 0x31c);   // x0 = his actor
    if (calls++ % 300 == 0) HsLog("Link at %.1f %.1f %.1f", pos[0], pos[1], pos[2]);
    return o_link(c, a, b, d);
}

extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char* modDir) {
    if (!HsmlModStart(api, "my-mod", "my-mod.log")) return 0;
    o_link = HookGuest("link", F_LINK, reinterpret_cast<void*>(D_link));
    return o_link ? 1 : 0;
}
```

```
# mods\My Mod\mod.txt
name = My Mod
version = 1.0.0
author = you
about = Logs Link's position.
requires = hsml 2.1
```

### Rules

- Hook only from `HsmlInit`. After the last mod's `HsmlInit`, `Hook` returns 0.
- Detours sit at function starts only.
- Guest calls (`CallGuest`, `ToGuest`) work only inside a detour, within an `InHook` scope.
- `HsmlInit` returns 0: HSML takes the mod's hooks out and names it as not loaded.
- Dear ImGui 1.91.9 with `sdk/hsml_imconfig.h` only: a page built with another version or config is refused.
- A page's measures are in font-size units (`hsk::Em()`), never pixels.
- Switch: no `nn::fs` call that can fail, no new sdk imports, small bss, a free `subsdk` slot.

### Check without a game

| Command | Checks |
|---|---|
| `sh build.sh test h<guest address> ...` | the port's exe has each function and HSML can hook it |
| `sh build.sh ui-check-mod <mod dll> <mod folder>` | the mod's page at 8 Menu sizes: no text cut off, no overlap, every control reached by the pad |
| `sh build.sh ui-preview-mod <mod dll> <mod folder>` | PNGs of each tab of the page |

### Where to read on

| Question | File |
|---|---|
| A mod with a menu page, step by step, PC and Switch | [docs/WRITING-A-MOD.md](docs/WRITING-A-MOD.md) |
| Every `mod.txt` key, the load order, the failure texts | [docs/MOD-TXT.md](docs/MOD-TXT.md) |
| How the loader, the hooks and the menu work | [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) |
| Building HSML itself, every offline check | [docs/CONTRIBUTING.md](docs/CONTRIBUTING.md) |
| Working with an LLM: what to give it, in which order | [AGENTS.md](AGENTS.md) |
| A full mod on all three platforms | the two mods' repos |

## How it works

### Windows

1. Every port imports Media Foundation, so Windows loads the proxy `mfplat.dll` from beside the exe. Its `DllMain`
   fills the forwarders to `System32\mfplat.dll` and writes a 14-byte jump over the exe's entry point. ReKarina
   imports no `mfplat`: there `dwmapi.dll` does the same. Both in one process: the core starts once.
2. At the entry point, on the main thread and outside the loader lock, the proxy puts the 14 bytes back and loads
   `hsml\hsml.dll`.
3. The core reads the exe's `f_<guest address>` symbols (COFF table, or `<exe>.map` with a matching timestamp), loads
   the menu `hsml\hsml-ui.dll`, reads every mod's `mod.txt`, sorts the mods (dependencies first, then folder name) and
   loads each DLL. It calls the mod's `HsmlInit`; the mod places its hooks and registers its menu page there.
4. After the last `HsmlInit` the core refuses further hooks and the exe's own start-up code runs.
5. The menu draws Dear ImGui over the game's picture. It sits in the process between the port and the Vulkan loader
   (`vulkan-1.dll`'s `vkGetInstanceProcAddr`, taken before the port loads it), not in the environment, so it also
   works when the game runs as administrator (2.1.1). Each mod draws its page with its own Dear ImGui copy into the
   menu's context.
6. Where the entry point can't be patched, the core starts inside `DllMain`; `hsml.log` says which path ran.

The port's files stay untouched.

### Linux

1. `hsml/hsml-start.sh` starts the port with `hsml/libhsml_preload.so` in `LD_PRELOAD`.
2. The preloaded stage 0 runs in its constructor, before the exe's static constructors and before `main`. It starts
   the core only in a port (an exe whose `.symtab` has `f_` functions) and not in the port's helper runs
   (`--crash-watch`, `--crash-show`, `--prepare-shaders`, `--compile-shaders`).
3. It takes itself out of `LD_PRELOAD`: processes the game starts run without HSML. The port's Restart starts the
   game with the environment it began with, so HSML is there again.
4. The core (`hsml/libhsml.so`, the same `core.cpp` as on Windows) reads the symbols from the ELF's `.symtab` and
   hooks as on Windows (`mmap` near the exe, `mprotect`).
5. Guest functions take their context in `rdi` there (`rcx` on Windows): a detour written in C++ through the SDK
   compiles right for both.
6. The menu (`hsml/libhsml-ui.so`) is the same Vulkan layer. It takes keyboard and mouse from the port's SDL event
   calls (`hos_sdl_wait_event`, `hos_sdl_poll_event`, `hos_sdl_keys`). Where a port lacks them or lays its events out
   differently, `hsml.log` has a line starting `input:` and the menu stays closed.

### Switch / emulator

1. The system loads every mod module (one `subsdk` file each) and relocates them all before the first one starts.
2. Each module exports the data symbol `hsml_nx_mod_v1`, a struct with its name, info and menu version. Every module
   reads the others' structs and works out the same host: the highest menu version, the lowest address on a tie.
3. HSML carries menu version 4 and hosts. It hooks the game's pad loop: it reads the raw pads, makes the menu's
   frames, and clears the game's copy while the menu has the pads. It mounts the SD card as `hsmlsd` and keeps a
   64 KB log ring.
4. A mod built for 2.1 is a client (menu version 0): it carries no menu, puts its page into HSML's menu and sends
   its log lines to HSML's Log page. Without the HSML module it logs `no Mod Menu: HSML not installed` and has no
   menu.
5. The menu's pixels and Dear ImGui's memory come from growing the process heap by 26 MB at the first opening;
   HSML's own bss stays under 1 MB. The menu is painted on the CPU and shown through the game's screen path.
6. HSML finds itself by its own address, so any `subsdk` slot works.

Details: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Layout

| Path | What |
|---|---|
| `hsml.h` | the C API, all platforms: `HSML_VERSION` 4, `HsmlApi`, the two menu structs |
| `loader/` | proxy (`proxy.cpp`, `entry_stub.S`, forwarders from `gen_fwd.py`), core (`core.cpp`), x86-64 length decoder and relocator (`x64len.hpp`), what differs per OS (`os.hpp`: `os_win.hpp`, `linux/os_linux.hpp`) |
| `loader/linux/` | stage 0 (`preload.c`), ELF symbols (`syms_elf.hpp`), the launcher script, `glibc_compat.h`, the Linux build (`build.sh`) |
| `ui/` | the menu, all platforms (`menu.cpp`); PC host (`ui_vk.cpp`, shared, with `ui_win.cpp` or `ui_linux.cpp`; `ui_host.hpp` between them); CPU painter (`ui_paint.cpp`); offline preview (`preview.cpp`) |
| `sdk/` | the mod side: guest memory, guest calls, detours (`hsml_mod.hpp`), menu page (`hsml_menu.hpp`), menu kit (`hsml_kit.hpp`), Dear ImGui config (`hsml_imconfig.h`) |
| `switch/` | the contract `hsml_nx.h`, the HSML module (`host/`), what a mod builds in (`client/hsml_client.inc`), SD card helpers (`nx_fs.hpp`), Dear ImGui config (`nx_imconfig.h`), the menu's Switch host (`modmenu_nx.inc`) |
| `example/` | the PC example mod (a hook, a menu page with every kit pattern, `mod.txt`); `example/switch/`: a minimal Switch client |
| `tests/` | offline tests and in-game test mods (never packed) |
| `release/` | the zips' texts, `pack.py` |
| `docs/` | the documentation |

## Build

| Needs | For | Where |
|---|---|---|
| msys2 ucrt64 g++ | Windows: everything | `C:\msys64\ucrt64\bin` |
| Vulkan SDK headers | the menu | `VULKAN_SDK` |
| Dear ImGui v1.91.9 | the menu, the example | `vendor/imgui` |
| devkitPro (devkitA64), exlaunch at `f9f4b0d` | the Switch module | `C:\devkitPro`, `vendor/exlaunch` |
| g++ 12 or newer, `stb_image.h` | Linux | `vendor/stb_image.h` |

```sh
git clone --depth 1 -b v1.91.9 https://github.com/ocornut/imgui vendor/imgui
git clone https://github.com/shadowninja108/exlaunch vendor/exlaunch && git -C vendor/exlaunch checkout f9f4b0d
curl -L -o vendor/stb_image.h https://raw.githubusercontent.com/nothings/stb/master/stb_image.h

# Windows (Git Bash)
sh build.sh                  # out/: mfplat.dll, hsml.dll, hsml-ui.dll, hsml-example.dll, ui_preview.exe
sh build.sh test all         # offline: how many f_ functions HSML can hook in a port's exe
sh build.sh ui-check         # offline: the menu at 8 sizes, layout and pad checks
python release/pack.py       # release/hsml-windows-v2.1.5.zip and release/hsml-mod-menu-switch-v2.1.5.zip

# Switch (Git Bash)
sh switch/host/build.sh      # out/switch/HSML/exefs/subsdk3
sh example/switch/build.sh   # out/switch/HSML Example/exefs/subsdk4

# Linux, or WSL
sh build.sh linux            # out/linux/hsml/ (stage 0, core, hsml-start.sh, libhsml-ui.so), out/linux/hsml-example.so
sh build.sh linux ui-check   # offline: the Linux menu at 8 sizes
sh build.sh linux ui-test    # offline: the Linux menu's input in a stand-in port
python release/pack.py linux # release/hsml-linux-v2.1.5.zip
```

Every check and what it proves: [docs/CONTRIBUTING.md](docs/CONTRIBUTING.md).

## Limits

- No hot reload, no unhooking at run time, no sandbox. A crash in a mod's `HsmlInit` is named in `hsml.log`, not survived.
- No config API. Each mod keeps its own settings file.
- Not a loader on Switch: the system loads the mods there.
- Dear ImGui 1.91.9 is fixed. Every mod's page is built against it.
- Switch: run in the emulators Fritchii and Lichii only. Real Switch 2 hardware is not tested.
- Linux: tested in WSL with a software renderer only (see [Tested](#tested)); Steam not tested.
- The Windows build under Proton or Wine (`WINEDLLOVERRIDES="mfplat=n,b"`): not tested.
- Windows: a tool that also ships `mfplat.dll` (or, in ReKarina, `dwmapi.dll`) cannot run beside HSML.

## Docs

| File | For |
|---|---|
| [docs/WRITING-A-MOD.md](docs/WRITING-A-MOD.md) | a mod with a menu page, PC and Switch, from an empty folder |
| [docs/MOD-TXT.md](docs/MOD-TXT.md) | every `mod.txt` key, the load order, what the menu shows for a failure |
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | how HSML works on every platform; what a mod is built against |
| [docs/CONTRIBUTING.md](docs/CONTRIBUTING.md) | build, offline checks, Switch code rules, runs, commit style |
| [docs/CHANGELOG.md](docs/CHANGELOG.md) | what changed per release |
| [AGENTS.md](AGENTS.md) | the entry file for an LLM that writes a mod |

## Credits

- [Dear ImGui](https://github.com/ocornut/imgui) by Omar Cornut (MIT), with `stb_truetype` by Sean Barrett (public domain)
- [stb_image](https://github.com/nothings/stb) by Sean Barrett (public domain or MIT): the Linux menu's image decoder (`vendor/stb_image.h`)
- [exlaunch](https://github.com/shadowninja108/exlaunch) by shadowninja108 (GPL-2.0): the Switch module is built with it (not in this repo)
- Switch menu screen path from [Fast Travel](https://github.com/afiaka87/oots2-release) by HanSoloBlaster and afiaka87 (MIT)
- Not part of, or made by the authors of, Hookshot, Longshot, Triforce or ReLink

Code written with Claude Opus 5.5 and Claude Fable 5.2 (Anthropic); idea, design, decisions and testing by
ClaudioSchmidt. Breakdown on the [GameBanana page](https://gamebanana.com/tools/25276).
