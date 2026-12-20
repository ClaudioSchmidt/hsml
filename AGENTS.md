# AGENTS.md

For an LLM that writes or changes a mod for HSML. Humans: [README.md](README.md).

## What this repo is

| | |
|---|---|
| HSML | mod loader and shared Mod Menu for The Legend of Zelda: Ocarina of Time (Switch 2), game 1.1.1 |
| PC ports | Hookshot, Longshot, Triforce, ReLink (Windows and Linux): recompiled ports; each game function is the symbol `f_<guest address>` |
| Switch / emulator | the system loads the mods; HSML's module hosts the menu |
| A mod | native code: a DLL (Windows), a `.so` (Linux), an exlaunch module (Switch) |
| API version | `HSML_VERSION` 4 (`hsml.h`) |

## Read in this order

| # | File | Why |
|---|---|---|
| 1 | `hsml.h` | the whole C API (100 lines) |
| 2 | `sdk/hsml_mod.hpp` | what a mod calls: memory, hooks, guest calls, log |
| 3 | `example/example.cpp`, `example/mod.txt` | a complete PC mod with a menu page |
| 4 | `docs/WRITING-A-MOD.md` | every step, PC, Linux and Switch |
| 5 | `sdk/hsml_menu.hpp`, `sdk/hsml_kit.hpp` (its top comment) | the menu page and the layout kit |
| 6 | `docs/MOD-TXT.md` | `mod.txt` keys |
| 7 | `example/switch/main.cpp`, `example/switch/README.md` | a Switch client |
| 8 | `docs/ARCHITECTURE.md` | only when the task touches the loader, the hook engine or the Switch contract |

## Build and check

| Command | Result |
|---|---|
| `sh build.sh` | Windows: `out/hsml-example.dll` and HSML itself; must end with 0 warnings |
| `sh build.sh linux` | Linux / WSL: `out/linux/hsml-example.so` |
| `sh build.sh linux layout-probe` | Linux: Dear ImGui's layout equals mingw's (`-mms-bitfields`) |
| `sh build.sh linux ui-check-mod <mod .so or .dll> <mod folder>`, `sh build.sh linux ui-check-example-dll` | Linux: a mod's page (a `.dll` through the PE loader); the example as a DLL, mingw and llvm-mingw |
| `sh example/switch/build.sh` | Switch: `out/switch/HSML Example/exefs/subsdk4` |
| `sh build.sh test h<guest> ...` | each function exists in the port's exe (`HOOKSHOT_EXE`) and can be hooked |
| `sh build.sh ui-check-mod <mod dll> <mod folder>` | the mod's page: no text cut off, no overlap, pad reaches every control |
| `sh build.sh ui-preview-mod <mod dll> <mod folder>` | PNGs of the page in `out/ui-preview-mod/` |

Tools and their paths: `docs/CONTRIBUTING.md`, "Tools".

## Addresses

- A Switch function at `main + off` is the port's `f_<0x80020000 + off>`. In code: `HS_MAIN + off`.
- Guest memory: `P<T>(guestAddress)`, `Rd<T>(guestAddress)`.
- A detour: `u64 D(Ctx* c, u64, u64, u64)`. `c->x[0..28]` are the guest registers at entry, `c->lr` the return address.
- Offsets come from the game's Switch executable (1.1.1). This repo holds none but the example's.

## Rules for a mod

1. `HsmlInit` is the only export. Call `HsmlModStart` first; return 0 when it returns false.
2. Hook only inside `HsmlInit`. Later `Hook` calls return 0.
3. Detours sit at function starts. A Switch hook in the middle of a function becomes a detour on a function it
   calls, filtered by `c->lr`.
4. `CallGuest` and `ToGuest` only inside a detour, within an `InHook` scope.
5. Call on with what `HookGuest` returned; another mod may be hooked on the same function.
6. A function that branches back to its own start runs the detour again on each such branch.
7. The page: register it with `HsmlMenuRegister` from `HsmlInit`; draw with plain Dear ImGui 1.91.9 built with
   `-include sdk/hsml_imconfig.h`; build rows from `sdk/hsml_kit.hpp`; measure in `hsk::Em()`, never pixels.
8. For the offline page check, register the page first and return before looking for game functions:
   `if (!strcmp(PortName(), "offline")) return menu ? 1 : 0;`
9. Settings: the mod's own text file in `modDir` (PC) or `sdmc:/OoT-Mods/` (Switch). HSML has no config API.
10. `mod.txt`: `name`, `version`, `author`, `about`, `requires = hsml 2.1`.
11. Linux: no Windows calls without a Linux body; export with `HSML_EXPORT`; paths with `/`.
12. Switch: no `nn::fs` call that can fail (`hsnx::ReadText`, `WriteAt`, `MakeDir`), no new sdk imports
    (`hsnx::Sym`), no function-local statics that need a guard, no exceptions, no RTTI, small bss, a free `subsdk`
    slot.

## Do not change (released mods are built against these)

| Part | Rule |
|---|---|
| `HsmlApi`, `HsmlMenuPage`, `HsmlMenuFrame` (`hsml.h`) | fields are only appended; each new group raises `HSML_VERSION` |
| Dear ImGui version and config | fixed at 1.91.9, `sdk/hsml_imconfig.h`, `switch/nx_imconfig.h` |
| `switch/hsml_nx.h` | fields only at the end; the symbol `hsml_nx_mod_v1` and the election rule stay |

## When something does not load

| Symptom | Look at |
|---|---|
| No `hsml.log` in the game folder | HSML is not in the port's root folder |
| `hsml.log`: a warning or error line for the mod | the reason; every text: `docs/MOD-TXT.md` |
| `HookGuest` returned 0 | the mod's own log: the port has no such function, or its first bytes can't be moved |
| The page is refused | the mod's Dear ImGui version or config differs from the menu's |
| Switch: `no Mod Menu: HSML not installed` | the folder `HSML` is missing, disabled, or its `subsdk3` slot is taken |

## Reporting

- A check that was not run is "not run", with the reason.
- A run in a game or an emulator needs the user: give numbered steps that name the state (save loaded, first person
  on / off, item).
