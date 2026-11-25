# HSML development notes

For mod authors and people who build HSML. Players: see the [README](../README.md).

## How it works

1. Proxy: `mfplat.dll` in the root and in `bin\`. Every port imports Media Foundation, so Windows loads the proxy from beside the exe. It forwards all exports to `System32\mfplat.dll` and loads the core. No other mod tool (OptiScaler, ASI loaders, ReShade) uses this name. `loader/proxies.txt` lists the proxies; `winmm` and `dbghelp` are built as spares for a port that stops importing `mfplat.dll`, but are not shipped.
2. Core: `hsml\hsml.dll`. Runs once per process (a mutex). It reads the exe's `f_<guest addr>` symbols (COFF symbol table, or `<exe>.map` with a matching timestamp), loads `mods\<name>\hsml\*.dll` in folder-name order (folders starting with `_` or `-` are skipped; `hookshot\` folders are still read) and calls each mod's `int HsmlInit(const HsmlApi*, const char* modDir)`. The API is in `hsml.h`: `HostOf`, `Hook`, `HookHost`, `HostSym`, `Log`, memory base, port name, release, and the menu calls.
3. Hooks: the first 5+ bytes of the function become a `jmp` to a relay near the exe; the moved instructions go to a trampoline, relocated by `loader/x64len.hpp`. Functions under 5 bytes, `loop` / `jrcxz` and branches back into the moved bytes are refused and logged. The last hook installed runs first and chains to the previous one.
4. Mods: built with `sdk/`. A detour is `u64 D(Ctx* c, ...)` with the guest registers in `c`. `HsmlModStart` checks the memory layout and keeps the mod off on a mismatch.
5. Menu: `hsml\hsml-ui.dll` (`ui/`), loaded by the core before the mods and told about each mod. It is a Vulkan layer (`ui/ui.cpp`) that draws the menu (`ui/menu.cpp`) with Dear ImGui and hooks the pad reads. Settings: `hsml\hsml.txt`. On / Off wishes: `hsml\onoff.txt`, carried out by the core at the next start (a loaded mod's folder cannot be renamed).

Another Hookshot-derived port works if it keeps:

- the `f_` symbols (COFF table or `<exe>.map`)
- the `mfplat.dll` import (otherwise the spare `winmm` / `dbghelp` proxies)
- the exe in the root or `bin\`
- guest memory at `0x100000000000`, main at `0x80020000`
- the register context (x0.. +0, lr +0xf0, sp +0xf8, v0.. +0x110)

## Layout

| Folder | What |
|---|---|
| `hsml.h` | the C API, `HSML_VERSION` 3 |
| `loader/` | core, proxies, x86-64 length decoder and relocator |
| `sdk/` | mod runtime (`hsml_mod.*`), menu page registration (`hsml_menu.*`), ImGui config |
| `ui/` | the shared menu (`menu.cpp`), its PC host (`ui.cpp`), CPU painter and offline preview |
| `nx/` | the same menu for Switch / emulator mods (see below) |
| `example/` | example mod with a menu page, `mod.txt`, banners |
| `tools/hsport.py` | where a Switch hook offset can go |
| `release/` | release text, banners, `pack.py` |
| `vendor/imgui` | Dear ImGui v1.91.9, not in git: `git clone --depth 1 -b v1.91.9 https://github.com/ocornut/imgui vendor/imgui` |

## Build and test

- Build: `sh build.sh` (msys2 ucrt64 g++) into `out\`. Needs `vendor/imgui` and the Vulkan SDK headers (`VULKAN_SDK`).
- Offline hook test against a port's exe (`HOOKSHOT_EXE`): `sh build.sh test all`, or `sh build.sh test h<guest> <guest> @<host symbol>` (`h<guest>`: f_<guest> will be hooked, its first bytes must be movable; `<guest>`: must exist; `@name`: a port function that will be hooked).
- Menu without a game: `sh build.sh ui-preview [mods folder | -] [menu size %]` writes PNGs to `out/ui-preview/`; `sh build.sh ui-check` walks the pad through the menu at eight sizes.
- Release zip: `python release/pack.py` (version from `HSML_RELEASE` in `loader/core.cpp`).

## Writing a mod

A mod is a DLL with `extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char* modDir)`; 0 means not installed. It calls `HsmlModStart` (`sdk/hsml_mod.hpp`), then `HookGuest` for each function. `example/example.cpp` is the smallest useful mod. Guest calls and `ToGuest` work only inside a detour, within an `InHook` scope.

A menu page: build Dear ImGui at the SDK's version with `-include sdk/hsml_imconfig.h`, link `sdk/hsml_menu.cpp`, call `HsmlMenuRegister(api, "name", Draw, Dirty, Save, user, extra)` from `HsmlInit`. `Draw` runs on the render thread, inside the menu's window. Optional parts: an overlay on the game's picture while the menu is closed, and `Input` for keys, wheel and pad buttons. A page built with another ImGui is refused and the mod's entry says so. Without `hsml-ui.dll` the call returns 0.

For the mod list: `mods\<name>\mod.txt` (`name`, `version`, `author`, `about`, `link = <text> | <address>` up to 4 times (its pages or its source: the Source row, a click opens them on PC; the older `url = <address>` is one link named after its site), `license`; a key left out shows no row) and `banner.png` / `.jpg` (also `banner2` to `banner6`) beside the `hsml\` folder.

## Porting a Switch hook

A Switch function at `main+off` is `f_<0x80020000 + off>`. HSML detours sit at function starts only. `python tools/hsport.py <offset>[:x19,x29,...]` names the function an offset lies in and the calls around it; a hook after a `bl X` becomes a detour on X filtered by the return address, a hook before a `bl` the same, pre. Registers the hook reads that are written in between are flagged. Needs capstone, msys2 `nm`, the game's main NSO and the port's exe.

## Switch / emulator

No loader there: each mod is its own module and carries the menu (`nx/modmenu_nx.inc`). Each module exports `hsml_nx_mod_v1` (`nx/hsml_nx.h`); the module with the highest menu version hosts, lowest address on a tie. A client's page is read at the menu's first opening. At that opening the process heap grows by 26 MB for the menu's pixels and ImGui. Design and as-built notes: `nx/DESIGN.md`. Tested in fritchii only; not known whether the heap can grow on real hardware.
