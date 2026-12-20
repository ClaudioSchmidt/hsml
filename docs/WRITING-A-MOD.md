# Writing a mod

From an empty folder to a mod with a menu page, on PC and on Switch. How HSML works underneath:
[ARCHITECTURE.md](ARCHITECTURE.md). `mod.txt`: [MOD-TXT.md](MOD-TXT.md). Building HSML itself:
[CONTRIBUTING.md](CONTRIBUTING.md).

The models to copy:

| Platform | Model | Build |
|---|---|---|
| PC | `example/example.cpp`, `example/mod.txt` | the `hsml-example.dll` line of `build.sh` |
| Switch | `example/switch/main.cpp` | `example/switch/build.sh` |

Two released mods use both: [Immersive Camera](https://github.com/ClaudioSchmidt/oot-immersive-camera) and
[Ragdoll Button](https://github.com/ClaudioSchmidt/oot-ragdoll-button). One source builds the Switch module and the
PC DLL (`build.sh` and `hookshot/build.sh` in each).

## PC

### Files

| File | What |
|---|---|
| `<mod>.cpp` | the mod: `HsmlInit`, its detours, its page |
| `mod.txt` | what the menu shows, and the loader's keys ([MOD-TXT.md](MOD-TXT.md)) |
| `banner.png` / `.jpg` | optional: the info's picture (also `banner2` to `banner6`) |

Installed: `<game>\mods\<Name>\hsml\<mod>.dll`, with `mod.txt` and the banners in `<game>\mods\<Name>\`.

### Build

The example is built by these lines of `build.sh` (msys2 ucrt64 g++; `$IMOBJ` is Dear ImGui 1.91.9 compiled with
`-include sdk/hsml_imconfig.h`: `imgui`, `imgui_draw`, `imgui_tables`, `imgui_widgets`, `imgui_demo`, no backend):

```sh
FLAGS="-O2 -std=c++17 -Wall -Wno-unused-function"
LINK="-shared -static -static-libgcc -static-libstdc++"
IMFLAGS="-include sdk/hsml_imconfig.h -I$IMGUI"
g++ $FLAGS $IMFLAGS -Isdk $LINK -o out/hsml-example.dll example/example.cpp sdk/hsml_mod.cpp sdk/hsml_menu.cpp $IMOBJ
```

A mod's own build does the same with HSML's folder as a path (the two mods keep HSML beside them, `../hsml`, and
build in `hookshot/build.sh`). A mod without a page needs neither Dear ImGui nor `sdk/hsml_menu.cpp`.

On Linux, a `.so` mod with its own build adds `-mms-bitfields` to every file that includes a Dear ImGui header (the
menu is built with it, so that a mingw-built DLL page and a `.so` page both see the same `ImGuiContext`; without it
gcc lays the bitfields out differently and the menu refuses the page, "built for another Dear ImGui layout").
`loader/linux/build.sh` already has it in `IMFLAGS`.

### HsmlInit

The one export. It runs once, at the exe's entry point, before the game's own code and outside the loader lock
(where the entry point can't be patched: inside the proxy's `DllMain`). Keep it short: place the hooks, register the
page, read the settings. Don't wait there for a thread you start.

```cpp
extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char* modDir) {
    if (!HsmlModStart(api, "hsml-example", "hsml-example.log")) return 0;
    HsLog("hsml-example from %s", modDir);
    g_saved = g_set;
    static const HsmlMenuExtra extra = {nullptr, nullptr, Input};
    HsLog("menu page: %s", HsmlMenuRegister(api, "hsml-example", Page, Dirty, Save, nullptr, &extra) ? "registered" : "no shared menu here");
    o_link = HookGuest("link", F_LINK, reinterpret_cast<void*>(D_link));
    return o_link ? 1 : 0;   // 0: hsml.log lists the mod as not installed
}
```

- `HsmlModStart` (`sdk/hsml_mod.hpp`) keeps the mod off when the port's memory layout differs from what the SDK is
  built for (guest base `0x100000000000`, main `0x80020000`), and opens the mod's own log `<game>\<logName>`.
- Return 0 and HSML takes every hook the mod placed out of its chain and drops its page; `hsml.log` and the menu name
  the mod as not loaded.
- `api->version` and `api->size` say which fields exist ([ARCHITECTURE.md](ARCHITECTURE.md), last section). A field
  of version 4 (`LogLevel`) is there when `api->size > offsetof(HsmlApi, LogLevel)`.

### Hooks

A Switch function at `main+off` is the port's `f_<0x80020000 + off>`; the SDK names that `HS_MAIN + off`. A detour
gets the guest registers in `Ctx` and calls on with what `HookGuest` returned:

```cpp
const u64 F_LINK = HS_MAIN + 0x2c215e0;
GuestFn o_link;   // what to go on with: the original, or another mod's detour on the same function

u64 D_link(Ctx* c, u64 a, u64 b, u64 d) {
    uintptr_t actor = c->x[0];                   // guest registers at entry: the arguments
    const float* pos = P<float>(actor + 0x31c);  // guest memory (P / Rd)
    ...
    return o_link(c, a, b, d);
}
```

- Hook only from `HsmlInit`. After the last mod's `HsmlInit` returned, `Hook` returns 0 and logs a warning.
- Several mods may hook one function: the mod loaded last runs first.
- Detours sit at function starts only. A Switch hook in the middle of a function becomes a detour on a function it
  calls, filtered by the return address (`c->lr`): after the call when the Switch hook sat after a `bl X`, before it
  when it sat before one.
- A function that branches back to its own start from later in its body runs the detour again on each such branch
  (a loop, a self tail call). Count calls with that in mind.
- Guest calls (`CallGuest`) and `ToGuest` work only inside a detour, within an `InHook` scope.
- A function the port does not have: `HookGuest` returns 0 and logs it. `HostOfGuest(guest)` asks first.

### The log

| Call | Goes to |
|---|---|
| `HsLog(fmt, ...)` (SDK) | the mod's own file `<game>\<logName>`. `%lx` / `%lu` are 64-bit, as on Switch (inside a conversion only; plain text stays as written). No compiler format check. |
| `api->Log(mod, text)` | `hsml.log` and the menu's Log page, level info |
| `api->LogLevel(mod, level, text)` | the same with `HSML_LOG_INFO` / `_WARNING` / `_ERROR` (version 4) |

### Settings file

HSML has no config API. A mod keeps its own text file:

| Platform | Where (advice) |
|---|---|
| PC | in the mod's folder, `modDir` as `HsmlInit` gets it (`<game>\mods\<Name>\`), so uninstalling the mod removes it. `GameDir()` gives `<game>`. |
| Switch | `sdmc:/OoT-Mods/<file>.txt`, through an SD card mount name of the mod's own |

The two mods differ: Ragdoll Button keeps `mods\Ragdoll Button\oot_ragdoll.txt`, Immersive Camera
`<game>\oot_immersive_camera.txt` (older than this advice). The menu's own settings are `hsml\hsml.txt` (PC) and
`sdmc:/OoT-Mods/mod_menu.txt` (Switch); a mod does not write them.

### Linux (HSML 2.1)

The same source builds a `.so` for a port's own Linux build. What an author must know:

| | |
|---|---|
| Export | `HSML_EXPORT int HsmlInit(...)` (`sdk/hsml_mod.hpp`). `extern "C" __declspec(dllexport)` works too: on Linux the SDK defines `__declspec(x)` as "exported" |
| Detours | nothing to change: guest functions are `u64 f(Ctx*)` on both, the compiler puts the context where each port expects it (`rcx` on Windows, `rdi` on Linux). Only hand-written assembly must know which |
| Paths | `/`, and file names are case-sensitive: `<game>/mods/<Name>/hsml/<mod>.so` beside a `.dll` is fine (each OS loads its own; Linux loads the `.dll` only when the folder has no `.so`) |
| Windows calls | none in the SDK; a mod's own (`windows.h`, `GetTickCount`, `FindFirstFile`, ...) need a Linux body. The two released mods keep theirs in one block at the top of `hookshot/hs_rt.cpp`; `src/` (the game logic) is the same file for Switch, Windows and Linux |
| Keys | the menu passes Windows virtual keys on every system (`HSML_IN_KEY_*`) |
| Build | `-fPIC -fvisibility=hidden -shared -static-libstdc++ -static-libgcc -Wl,-z,defs` and `-include <hsml>/loader/linux/glibc_compat.h` (the ports need glibc 2.35; without it a build on a newer system asks for 2.38). The example's lines: `loader/linux/build.sh`; a mod's: `hookshot/build.sh linux` in either mod |
| Check | `sh build.sh linux test <your list>` against the port's ELF; `sh build.sh linux try-mod <mod .so>` shows how far `HsmlInit` gets in a stand-in; `sh build.sh linux glibc <your out/linux>` |

The menu on Linux is `hsml/libhsml-ui.so`: a page registers as on
Windows; keys come as Windows virtual keys (`HSML_IN_KEY_*`, from SDL's scancodes as the port maps them). Without it
`HsmlMenuRegister` returns 0 and the mod runs from its settings file, as on Windows without `hsml-ui.dll`; where it
can't take the port's input (a port without those input calls: logged) the page registers but the menu stays closed. A page
check on Linux: `sh build.sh linux ui-check-mod <mod .so or .dll> <folder>` (the `.dll` goes through the PE loader, as in
the game).

#### A mod with only a `.dll`

On Linux, a mod folder with no `.so` has its `.dll` loaded through a PE loader: a fallback, so that DLL-only mods
can run at all, with limits. Ship a `.so` to support Linux; the fallback is not a target to build for. A DLL is
refused, with one line in hsml.log naming the reason, and none of its code runs, when it has:

- an import outside the loader's short list of KERNEL32, UCRT and bcrypt calls (`DLL!function` in the line). That
  rules out MSVC's runtimes (`MSVCR120.dll`, `VCRUNTIME140.dll`) and USER32 or GDI32 (windows, key polling);
- an import of the MSVC exception handlers (`__C_specific_handler`, `__CxxFrameHandler*`) or of any C++ runtime DLL
  (`libstdc++-6.dll`, `libc++.dll`, `MSVCP140.dll`): link the runtime statically (below);
- delay-load imports, or managed (CLR) code.

C++ works when the runtime is linked into the DLL: mingw-w64 g++ with `-static -static-libgcc -static-libstdc++`, or
llvm-mingw with `-static` (libc++ and libunwind), both tested. Exceptions thrown and caught inside the DLL work
(`throw`, rethrow, `catch (...)`, destructors on the way, `std::runtime_error`'s text), and so do `std::thread` with
`thread_local` data (its destructors run at the thread's end; the DLL's `DllMain` gets `DLL_THREAD_ATTACH` and
`DLL_THREAD_DETACH` for every thread the game or the DLL starts, with or without thread-local data, unless the DLL called
`DisableThreadLibraryCalls`; a thread's TLS callbacks run before its `DLL_THREAD_ATTACH`), `<cmath>` and `std::wstring`. An exception that would leave
the DLL's own code (uncaught, or thrown through a callback such as `qsort`'s comparator into HSML) cannot pass into
HSML or the game: hsml.log gets one line, `unhandled C++/SEH exception 0x<code> raised at <dll>+0x<offset>; on Linux
it cannot pass into HSML or the game (<reason>)`, and the game ends. Smaller limits: `longjmp` runs no unwind handlers
or destructors on the frames it leaves; `FreeLibrary` does not unload; `FormatMessageA` knows only
`FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS` (and `ALLOCATE_BUFFER`); `_read` fails with `EBADF`; the
exception dispatcher keeps 72 dispatch records at once; a DLL's TLS is live before `HsmlInit` runs (as on Windows), and
after a refused `HsmlInit` its thread-local blocks stay until exit; a stack unwind at process exit stays as in the
exit path one line in hsml.log.

Still not supported: USER32, GDI32 and SHELL32 imports (windows, key polling, the Windows clipboard, `ShellExecuteW`),
DLLs built against the MSVC runtime.

A DLL's menu page works on Linux (as a fallback, with limits): `HsmlMenuRegister` registers it and the menu draws it with
its own Dear ImGui. What a page must know:

- `Save`, `Dirty`, `Input` and `OverlayWanted` run outside the menu's frame: they must not call Dear ImGui (on any system).
  Only `Draw` and `Overlay` may.
- The clipboard and `ShellExecuteW` of Windows are not there: build the DLL's Dear ImGui with
  `IMGUI_DISABLE_WIN32_DEFAULT_CLIPBOARD_FUNCTIONS` and `IMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS` (optional; the kit is not
  changed by this) and it never imports them. Without them the DLL's ImGui would import USER32 or SHELL32 and be refused.
  Copy and open-in-shell then go through the menu's own functions (SDL's clipboard, `xdg-open`).
- `ImDrawList::AddCallback` from a DLL page is not supported: the callback would run in the menu's renderer, not in the DLL.
- A page's text input, fonts and images are the menu's; the pad and the keys reach `Input` as on Windows.

A DLL that loads works within these limits: `Hook` detours of up to 12 integer or pointer arguments (a call of the trampoline passes on 8) and `HostSym`
functions of up to 8, no float arguments or results (they would be miscalled); writes only in its own mod folder
(`CreateFileW` fails with error 5 elsewhere, `fopen` with `EACCES`); a menu page as described above; `GetModuleHandleW(NULL)` matches no game build, so a mod that checks the build should
refuse itself.

## The menu page

`HsmlMenuRegister(api, name, draw, dirty, save, user, extra)` from `HsmlInit` (`sdk/hsml_menu.hpp`). `draw` runs on
the render thread whenever the page shows, with ImGui's context set to the menu's: plain Dear ImGui calls inside the
menu's window. The head (the mod's name, Save, Info) and the unsaved mark are the menu's. `dirty` returns 1 while
changes are not saved; `save` is the Save button. `extra` (optional): an overlay on the game's picture, and `input`
for keys, wheel and pads (`HSML_IN_*` in `hsml.h`). It returns false when there is no menu (`hsml-ui.dll` missing or
off) or the mod's Dear ImGui (its version, its settings or, on Linux, its struct layout: see Build) differs from the menu's; the mod then runs from its settings file.

### The kit

`sdk/hsml_kit.hpp` (header only, namespace `hsk`) holds the layout patterns of HSML's own pages, so every page has
one style and fits every Menu size and window size. Include it in the file that draws the page (PC: `-Isdk`; Switch:
copy it beside the sources). Its top comment states the rules; the header is the reference for exact signatures, and
`example/example.cpp` shows each pattern once. The kit is compiled into the mod: a later HSML never changes a
released page.

The rules it decides once: measures in font-size units (`Em()`), never pixels; a page is narrow under 48 letters
(tables become blocks, a row's control goes under its label); one label column per block of rows.

Each pattern, as the example uses it:

**Label column and rows.** One column per block, measured where the rows start; a label turns amber while its value
is not saved; the control gets a reset that is greyed at the default.

```cpp
static const char* const LABELS[] = {"Log position", "Every", "Decimals", "Shows"};
const hsk::Rows rows = hsk::LabelColumn(LABELS, 4);
hsk::Section("Log");
hsk::Row(rows, "Log position", hL, 0.f, g_set.log != g_saved.log);
hsk::Tick("##log", &g_set.log, hL, &DEF.log);
hsk::Row(rows, "Every", hE, 0.f, g_set.every != g_saved.every);
hsk::SliderF("##every", &g_set.every, 0.5f, 30.f, "%.1f s", hE, &DEF.every);
```

**A choice.** Its control is never narrower than its longest name: pass that as the row's least width.

```cpp
hsk::Row(rows, "Shows", hS, hsk::ChoiceW(SHOWS, 2), g_set.shows != g_saved.shows);
hsk::Choice("##shows", &g_set.shows, SHOWS, 2, hS, &DEF.shows);
```

**A state with its mark.** A shape as well as a colour (dot, ring, cross), the text wrapped under its word.

```cpp
hsk::StateLine(hsk::MARK_DOT, hsk::GOOD, "Link:", t);
```

**Hints, a button row that wraps, a button that asks first.**

```cpp
hsk::Hint("A change works at once. Save (at the top) keeps it; a yellow label is not saved yet.");
if (hsk::Button("Log now", "One line now, whatever the settings say.")) g_logNow = true;
hsk::SameLineIfFits(hsk::ButtonW("All back to default"));
if (hsk::Confirm("All back to default", "Every setting of this page back to its default?", &g_resetAsk, "Yes", "..."))
    g_set = DEF;
```

**Tabs and a help box.** ZL / ZR step the tabs; each `Tip` also writes its text into the help box under the page.

```cpp
hsk::helpTo = &g_help;
const char* help = g_help; g_help = nullptr;   // (last frame's)
if (int step = hsk::TabStep()) g_goTab = (g_tab + step + 2) % 2;
if (hsk::BeginTabs("tabs")) {
    for (int i = 0; i < 2; i++) {
        if (!hsk::Tab(TABS[i], g_goTab == i)) continue;
        ...
        hsk::EndTab();
    }
    hsk::EndTabs();
}
hsk::HelpBox(help);
```

**A binding row.** Buttons, trigger, time and a PC key: a table when wide, a block per action when narrow. `BindSet`
returns what was pressed (`BIND_SET`, `BIND_CANCEL`, `BIND_CLEAR`, `BIND_RESET`); the page records the buttons from
its `input` callback (`HSML_IN_PAD`, returning 1 while it records so the menu does not act on the press).

```cpp
hsk::Binds b;
if (!hsk::BeginBinds(b, "binds", true, ImGui::CalcTextSize(bt).x, ImGui::CalcTextSize("press a key").x, HELP)) return;
hsk::BindCell(b, 0); hsk::BindAction("Log now", "One line now, in play.", unsaved);
hsk::BindCell(b, 1);
switch (hsk::BindSet(b, 1, bt, g_rec == 1 || g_rec == 2, "press, let go", g_set.buttons != 0, g_set.buttons == DEF.buttons, dbt, HELP[1])) { ... }
hsk::BindCell(b, 2); hsk::Choice("##trigger", &g_set.trigger, hsk::TRIGGER_NAMES, 3, HELP[2], &DEF.trigger);
hsk::BindCell(b, 3); hsk::SliderF("##time", &g_set.time, 0.2f, 2.f, "%.2f s", HELP[3], &DEF.time);
hsk::BindCell(b, 4); /* BindSet for the PC key */
hsk::EndBinds();
```

These lines are cut from `example/example.cpp`; the file has them whole, with the input callback.

### Checking a page at every size

The menu preview loads a mod's DLL and calls its `HsmlInit` with `api->port` = `"offline"` and no game: `HostOf` and
`HostSym` answer 0, `Hook` does nothing. A mod that looks for game functions in `HsmlInit` registers its page first
and returns before that (the kit's rule):

```cpp
if (!strcmp(PortName(), "offline")) return menu ? 1 : 0;   // menu: what HsmlMenuRegister returned
```

Then, after `sh build.sh` in HSML and the mod's own PC build, from HSML's folder:

```sh
sh build.sh ui-check-mod <mod dll> <mod folder>     # 16 runs: 8 Menu sizes, Classic and Sharp text
sh build.sh ui-preview-mod <mod dll> <mod folder>   # PNGs of each tab in out/ui-preview-mod/<folder>/
```

`<mod folder>` holds the `mod.txt` and the settings file `HsmlInit` reads: give it a copy (Save writes there). The
check opens the page in both list layouts, wide and 360 px wide, steps every tab with ZR, and fails on text cut off
at an edge, items on top of each other, and controls the pad can't reach. Kit items report themselves; a plain ImGui
item of the mod's own can with `hsk::Probed()`.

## Switch

A Switch mod is an exlaunch module (one `subsdk` file) that includes `switch/client/hsml_client.inc`. It carries no
menu: HSML's module hosts it.

### Files

| File | What |
|---|---|
| `main.cpp` | the mod: the `HSML_NX_*` defines, the page, its settings file, `exl_main` |
| `build.sh` | a copy of `example/switch/build.sh` with the mod's sources and `OUT` changed |

What the build copies in from HSML: `switch/client/hsml_client.inc`, `switch/hsml_nx.h`, `switch/nx_fs.hpp`,
`sdk/hsml_menu.cpp`, `sdk/hsml_menu.hpp`, `hsml.h` (one folder above `source/program`), Dear ImGui 1.91.9 with
`switch/nx_imconfig.h` as `imconfig.h` (the same file in every Switch mod), and `sdk/hsml_kit.hpp` when the page uses
the kit. Needs devkitPro (devkitA64) and exlaunch `f9f4b0d` in `vendor/exlaunch` (commands at the top of the build
script).

### The client

```cpp
#define HSML_NX_LOG(...) Logging.Log(__VA_ARGS__)   // exlaunch's log: the emulator's log window and file
#define HSML_NX_TAG "[hsml_example]"
#define HSML_NX_NAME "HSML Example"
#define HSML_NX_VERSION "2.1.0"
#define HSML_NX_AUTHOR "ClaudioSchmidt"
#define HSML_NX_ABOUT "The smallest Switch mod with a page in HSML's Mod Menu: a tick box and a slider, saved to its own file."
#define HSML_NX_META "license = MIT\n"
#include "hsml_client.inc"   // after lib.hpp and nn/fs.hpp

extern "C" void exl_main(void*, void*) {
    exl::hook::Initialize();   // (a real mod installs its game hooks after this)
    Load();
    g_api = HsmlNxInstall();   // finds HSML's module; without it: one log line, and every menu call answers 0
    bool page = HsmlMenuRegister(g_api, "hsml-example", Page, Dirty, Save);
    ...
}
```

- `HSML_NX_NAME`, `_VERSION`, `_AUTHOR`, `_ABOUT` are what the list and the info show; `HSML_NX_META` adds more
  info rows as `mod.txt` lines (`license`, `link`, `url`, ...).
- `HsmlNxInstall()` returns the same `HsmlApi` as on PC; `HsmlMenuRegister` and the page code are the same as on PC.
- `api->Log` / `LogLevel` write the mod's own log line and, with HSML 2.1 hosting, a line on HSML's Log page.
- Without HSML: `<tag> no Mod Menu: HSML not installed (...)` once, `HsmlMenuRegister` returns false, the mod runs
  from its settings file.
- `HsmlNxPad` and `HsmlNxFrame` do nothing in a client (HSML reads the pads and makes the frames); `HsmlNxDot` asks
  the host for a dot at the screen's centre while the menu is closed.

### Rules

- No `nn::fs` call that can fail while the game starts (it ends the game): `hsnx::ReadText`, `hsnx::WriteAt`,
  `hsnx::MakeDir` look each part of a path up first. Mount the SD card under a name of the mod's own.
- No new sdk imports: an sdk function the game's modules have but the mod does not import is found by name
  (`hsnx::Sym`).
- A free `subsdk` slot: a game has 0 to 9; HSML takes 3. Two folders with the same slot drop one without an error.
- Keep the bss small: all mod modules together have about 37 MB.

### Install and check

1. HSML's folder `HSML` (with `exefs/subsdk3`) in the game's mod folder, enabled.
2. The mod's folder beside it (the example: `HSML Example/exefs/subsdk4`). In fritchii a new folder starts disabled:
   enable it in the game's Add-Ons.
3. Open the menu (R3 twice): the mod is in the list.

Switch runs so far: the emulators Fritchii and Lichii. Real hardware is not tested.

## Recommended structure for a mod

Advice, not a rule HSML checks. It keeps a mod readable as it grows, and lets one source build for PC and Switch.

| Part | Holds | Size (advice) |
|---|---|---|
| Game logic, one file per subject (camera, input, settings, ...) | what the mod does to the game; no platform calls, no ImGui | up to about 600 lines per file |
| Platform layer (PC and Switch apart) | `HsmlInit` or `exl_main`, the hook table, guest memory and calls, ticks, the log, file access | up to about 600 lines per file |
| Settings | one table of every setting: key, default, range; reading and writing the file | up to about 600 lines |
| Menu page | the page only, built from the kit; it reads and writes the settings table, it calls no game code | up to about 800 lines per file; split by tab beyond that |

- A file past 1,000 lines is due for a split.
- Game logic reaches the platform through one small header (both mods: `src/platform.hpp`), so a subject compiles
  unchanged for both platforms.
- The page never hooks and never calls the game; the logic never draws.

Where the models stand today (their refactor is a later spec):

| Model | Follows | Does not follow yet |
|---|---|---|
| `example/example.cpp` | one subject; the page built from the kit, apart from the detour | one file holds the detour, the binding's input and the page (231 lines: small enough, but not split by part) |
| `example/switch/main.cpp` | small (89 lines) | its page is plain Dear ImGui, not the kit |
| Immersive Camera | `src/*.inc` one per subject; `src/platform.hpp`; PC in `hookshot/`, Switch in `src/hooks_switch.inc` | `src/menu.inc` is over 3,000 lines; several logic files are past 600 (`settings.inc`, `cutscenes.inc`); `hookshot/hs_rt.cpp` about 900 |
| Ragdoll Button | `src/*.inc` per subject; `src/config.inc` holds the settings table; `src/platform.hpp`; PC in `hookshot/` | `src/menu.inc` about 700 lines, near the limit |
