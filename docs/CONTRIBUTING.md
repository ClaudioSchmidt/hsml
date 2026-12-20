# Contributing

How to build HSML, the checks that need no game, the rules for Switch code and for runs in a game or the emulator,
and how commits are written. How it works: [ARCHITECTURE.md](ARCHITECTURE.md).

## Tools

| Tool | For | Where the scripts look |
|---|---|---|
| Git Bash | running `sh build.sh` and the Switch build scripts | |
| msys2 ucrt64 g++ | PC: proxy, core, menu, example, preview, tests | `C:\msys64\ucrt64\bin` (`build.sh` puts it on `PATH`) |
| Vulkan SDK headers | `hsml-ui.dll` | `VULKAN_SDK`, default `C:\VulkanSDK\1.4.341.1` |
| Dear ImGui v1.91.9 | the menu, the example, both Switch builds | `vendor/imgui` (`IMGUI_DIR` to override) |
| devkitPro with devkitA64 | the Switch module and Switch mods | `C:\devkitPro` (make runs in devkitPro's own msys2 shell) |
| exlaunch at `f9f4b0d` | the Switch module and Switch mods | `vendor/exlaunch` (`EXLAUNCH_DIR` to override) |
| Python 3 | `release/pack.py`, the bss line of the Switch builds, `loader/gen_fwd.py` | |
| a port's exe | `sh build.sh test` | `HOOKSHOT_EXE`, default `D:\Gaming\EmulationLibrary\Switch 2\Ocarina of Time Remake\windows\ports\Hookshot\bin\hookshot.exe` |

`vendor/` and `out/` are not in git:

```sh
git clone --depth 1 -b v1.91.9 https://github.com/ocornut/imgui vendor/imgui
git clone https://github.com/shadowninja108/exlaunch vendor/exlaunch && git -C vendor/exlaunch checkout f9f4b0d
```

## Build

```sh
sh build.sh                  # out/: hsml.dll, mfplat.dll, winmm.dll, dbghelp.dll, hsml-ui.dll, hsml-example.dll, ui_preview.exe
sh switch/host/build.sh      # out/switch/HSML/exefs/subsdk3, and its bss
sh example/switch/build.sh   # out/switch/HSML Example/exefs/subsdk4, and its bss
python release/pack.py       # release/hsml-windows-v<V>.zip and hsml-mod-menu-switch-v<V>.zip (<V>: HSML_RELEASE in loader/core.cpp)
```

`sh build.sh` builds with `-Wall`; it should end with 0 warnings. exlaunch's Makefile breaks on a path with spaces, so
the Switch scripts then build in the temp folder. `release/pack.py` (`pc` or `switch` for one zip) stops when a built
file is missing or older than its sources, or when the Switch module's or `release/texts/README.txt`'s version differs.

## Offline checks

None of these needs the game. Run them from the repo's folder; the ones marked "after a build" need `sh build.sh`
first.

| Command | What it proves |
|---|---|
| `sh build.sh` | everything compiles with `-Wall`, 0 warnings |
| `sh build.sh test all` | the survey: how many of the port exe's `f_` functions HSML can hook (288340 of 295270 in Hookshot). A survey only, no result code |
| `sh build.sh test [h<guest> \| <guest> \| @<symbol>] ...` | each given function: `h<guest>` exists and its first bytes can be moved, `<guest>` exists, `@name` is a port function that can be hooked. No argument: the example's hook. Mods run it with their own list |
| `sh build.sh ui-check [mods folder \| -]` | after a build. The menu's pad walks (list and strip, into every page and back) at 8 Menu sizes (75 to 300 %), with Classic and Sharp text (16 runs); HSML's pages and the example's page probed wide, 360 px wide and 300 x 300: no text past its clip edge, no overlap, every control reached by the pad. Ends with `ui check: ok` |
| `sh build.sh ui-check-mod <mod dll> <mod folder>` | after a build and the mod's PC build. The same checks for one mod's page, every tab stepped with ZR ([WRITING-A-MOD.md](WRITING-A-MOD.md)). Ends with `ui check mod: ok` |
| `sh build.sh ui-preview [mods folder \| -] [menu size %]` | after a build. PNGs of the menu in `out/ui-preview/` (`ui-preview-mod <dll> <folder> [size]`: one mod's tabs) |
| `sh build.sh test-reloc` | hand-made functions, one per instruction kind the relocator rewrites (RIP-relative operand, `call` rel32, `jmp` rel32, `jcc` rel8, `jcc` rel32, a loop back to +0), hooked through the core's own `Hook` and called through their trampolines: every result equals the unhooked one, each detour runs once per call; chaining, a failed mod's hooks taken out, `Hook` after start-up refused, decoder edge cases |
| `sh build.sh test-log` | the SDK's `HsLog`: `%lx` made 64-bit inside a conversion only, plain text as written ("could not write old build %lx"), built with `-Wformat` |
| `sh build.sh test-start` | a small exe that imports `mfplat.dll`, run with the proxy, the core and a test mod: the core starts at the exe's entry point, outside the loader lock; inside `DllMain` when the proxy comes by `LoadLibrary`; "loading" and "init" lines; `LogLevel`; the last three logs kept; a crash in `HsmlInit` named |
| `sh build.sh test-deps` | `mod.txt`'s `id`, `requires`, `depends`, `optional`, `conflicts` and the load order, in a stand-in port with test mods: spec test T11, versions, cycles, dependents, doubled ids, off folders, malformed lines, a menu from before 2.1; mods without those keys log as the core of `06ad849` did. Ends with `test-deps: ok` |
| `sh build.sh test-mods` | after a build. Builds the in-game test mods `tests/mods/` (`crash-init`, `init-fails`, `late-hook`) into `out/tests/mods/<name>/hsml/`. They are for runs in a game and are never packed |
| `sh switch/host/build.sh` | the HSML module builds; prints its bss from the NSO header: it must stay under 1 MB |
| `sh switch/host/build.sh probe` | the probe of Phase 1 (the pad hook, raw pads, the mount, the log; no menu) into `out/switch-probe/` |
| `sh example/switch/build.sh` | a client builds against `switch/client/hsml_client.inc` |

A change to the menu: `ui-check`, and `ui-check-mod` for each mod page it can affect. A change to the loader:
`test-reloc`, `test-start`, `test-deps`, `test all`. A change under `switch/`: both Switch builds; check that the
module's bss stays under 1 MB.

### Linux (2.1)

On Linux, or in WSL on the Windows checkout (`/mnt/c/...`; a path with spaces works): g++ 12 or newer, Python 3 for
`pack.py`. The port's ELF for `test`: `HOOKSHOT_ELF`, default `~/hs/out/bin/hookshot` (the WSL distro
`hookshot-linux` holds Hookshot v2.3.2's Linux build there). Everything goes to `out/linux/`.

| Command | What it proves |
|---|---|
| `sh build.sh linux` | stage 0, the core, `hsml-start.sh`, the example, the menu (`hsml/libhsml-ui.so`; needs `vendor/stb_image.h` and Vulkan's headers: the system's, `VULKAN_SDK`, or in WSL the Windows SDK's) and `ui_preview`: 0 warnings |
| `sh build.sh linux ui-check` | L6: the menu preview as on Windows, at the 8 sizes, Classic text: the same lines as the Classic half of the Windows `ui-check`. Ends with `ui check: ok` |
| `sh build.sh linux ui-check-mod <mod .so or .dll> <mod folder>` | L6: a mod's page as on Windows (Classic text); the same lines as the Classic half of the Windows `ui-check-mod`. A `.dll` is loaded through the PE loader (the fallback, with its limits), its page registered through the bridge. Ends with `ui check mod: ok` |
| `sh build.sh linux ui-check-example-dll` | `ui-check-mod` on the example built as a DLL with mingw g++ and with llvm-mingw (`HSML_LLVM_MINGW`; a missing toolchain prints `not run (...)`), statically, at the 8 sizes. Needs `sh build.sh linux` first. Ends with `ui check example dll: ok (N toolchain(s))` |
| `sh build.sh linux ui-test` | the Linux menu host in a stand-in port (`tests/linux/uitest.cpp`, the host built with `-DHSML_UI_TEST`): the layer guard (no swapchain: the open key does not open it, one line), the open key, while open the port's handler gets no key, mouse, wheel or text and its key table reads empty, the open key never reaches the port, key ups from SDL's table, window units to pixels, the mouse let go and taken back (`WM_APP + 8`); a bigger event than v2.3.2's and a missing name: hands off, the menu stays closed. Ends with `ui-test (linux): ok` |
| `sh build.sh linux layout-probe` | the Linux build's Dear ImGui layout equals mingw's: `tests/linux/layout/probe.py` writes a probe from the headers (`sizeof` and `offsetof` of every member of `ImGuiContext`, `ImGuiIO`, `ImGuiStyle`, `ImGuiWindow`, `ImGuiPlatformIO`, `ImFont`, `ImFontAtlas`, `ImDrawList`, `ImDrawData`); g++ `-mms-bitfields` must give the same table as mingw g++ (and llvm-mingw when `HSML_LLVM_MINGW` is set), and g++ without the flag must differ (the guard bites). Also: an example `.so` built without the flag is refused by the menu with the "built for another Dear ImGui layout" line and no crash, and the one built with it registers. Needs `sh build.sh linux` first. Ends with `layout-probe: ok` |
| `sh build.sh linux glibc [<mod out/linux> ...]` | L7: no built `.so` needs a glibc symbol above `GLIBC_2.35` or the system's libstdc++. Ends with `glibc: ok` |
| `sh build.sh linux test all` | the survey against the ELF: 288340 of 295270, as on Windows |
| `sh build.sh linux test [...]` | as `test`, against the ELF (`.symtab`, the image mapped as the loader would). Mods: `sh hookshot/build.sh linux-test` |
| `sh build.sh linux test-reloc` | `test-reloc` on Linux: the same `tests/reloc.cpp` and `reloc_fns.S` (their functions declared `ms_abi`: they take x in `ecx`); the hook memory's rights read from `/proc/self/maps` |
| `sh build.sh linux test-log` | `test-log` on Linux |
| `sh build.sh linux test-start` | L3: a stand-in PIE (`tests/linux/standin.c`) started with stage 0 in `LD_PRELOAD`: the start line, `HsmlInit` before the exe's static constructors, three test mods (`tests/linux/startmod.cpp`): a hook, two chained in front, a failed mod's hook taken out, the result through all of them; a late `Hook` refused; a child gets no `LD_PRELOAD`; a helper run (`--crash-watch`) and a shell start nothing and keep it; the last three logs; a crash in `HsmlInit` named with signal, address and module + offset, exit status 139. Ends with `test-start (linux): ok` |
| `sh build.sh linux test-pe` | the `.dll` fallback ([ARCHITECTURE.md](ARCHITECTURE.md#dll-mods-on-linux-fallback)): the mapper on crafted and hostile files, the call bridges against Windows x64 assembly, the path mapper on the real disk, and test DLLs built from `tests/linux/pe/testdll.cpp` loaded into the stand-in (hooks, TLS, file calls and their confinement, stream and handle owners, refused loads). The test DLLs need mingw-w64's UCRT g++ (`x86_64-w64-mingw32ucrt-g++`); without it those cases print `not run`. The real C++ DLLs (`tests/linux/pe/cxxdll.cpp`: exceptions, `std::thread`, `<cmath>`, `std::wstring`; the thread cases run 20 times) are built with g++ and also with llvm-mingw when `HSML_LLVM_MINGW=<dir>` names it (its `bin/x86_64-w64-mingw32-clang++`); without that variable the llvm-mingw half prints `not run`, so set it for every run. Ends with `test-pe: ok` |
| `sh build.sh linux test-deps` | L4: `tests/deps/check.sh` with the same cases, `.so` files and `/` paths (its run 3 comparison with `06ad849` is Windows only). Ends with `test-deps: ok` |
| `sh build.sh linux try-mod <mod .so> [<file>[=<name>] ...]` | a mod in the stand-in: how far its `HsmlInit` gets without the game, `hsml.log` and its own log |
| `sh build.sh linux test-mods` | the in-game test mods as `.so` (`out/linux/tests/mods/`) |
| `python release/pack.py linux` | `release/hsml-linux-v<V>.zip` |

Not offline: the game itself (in WSL it runs with a software renderer), the menu's input on a real X11 or
Wayland session, Steam, Proton. A change to the loader or the SDK: the Windows checks above and these. A change under
`ui/`: the Windows `ui-check`, `ui-check-mod` and these `ui-*` targets (`ui_vk.cpp` is built into both hosts).

## Switch code rules

The Switch module and every Switch mod run inside the game's process from its start. These rules come from crashes
and freezes seen in the emulator:

- No `nn::fs` call that can fail: a failing one ends the game at start. `switch/nx_fs.hpp` (`hsnx::ReadText`,
  `WriteAt`, `MakeDir`) looks each part of a path up first.
- No new sdk imports. An sdk function the game's modules have is found by name (`hsnx::Sym`).
- Small bss: HSML's stays under 1 MB; all mod modules together have about 37 MB. Large memory comes from the heap at
  run time (the menu grows it by 26 MB at its first opening), never from the game's `malloc`.
- No guarded statics: no function-local statics that need a guard (the builds use `-fno-threadsafe-statics`);
  constant-initialised globals only.
- No exceptions, no RTTI (`-fno-exceptions -fno-rtti`). The kit `sdk/hsml_kit.hpp` and `ui/menu.cpp` keep to this so
  they compile unchanged for PC and Switch.
- The contract `switch/hsml_nx.h`: fields only at the end; a module finds itself by the address of its own struct.

## Runs in a game or the emulator

- Before any start of the emulator or a game: copy the whole save folder aside, and put it back afterwards, checked
  byte for byte. Never touch a player's own copies beside it.
- Back up every file of the game folder or the emulator's mod folders that a run replaces, and the settings files it
  touches (`hsml\hsml.txt`, `mod_menu.txt`, a mod's settings file); put each back after the run. Nothing of a test
  build stays installed.
- A test script or helper never outlives the run.
- Don't take focus from the player's window; a game started for a test starts without focus.
- Every Switch run so far is in an emulator (Fritchii, Lichii); name the emulator and its version in the result. A
  check that was not run is written "not run", with the reason.

## Commits

- Long and factual: what changed and why, in the project's words; the spec test it serves.
- What was checked, with the command and the number that shows it ("test all (288340 of 295270 hookable)", "bss
  0.391 MB").
- What was not run, and why.
- One commit per piece of work; no Claude attribution lines.

## Licence

HSML's source is MIT-0 (`LICENSE`, MIT No Attribution: no credit needed). Immersive Camera and Ragdoll Button are GPL-2.0. The Switch module is built with
exlaunch (GPL-2.0), which is not in this repo (`vendor/exlaunch`). Dear ImGui is MIT; the switch menu's screen path
comes from Fast Travel (MIT, `switch/LICENSE-fast-travel-MIT.txt`). The Switch zip carries all four texts (exlaunch's
as `LICENSE-exlaunch-GPL-2.0.txt`), and its `README.txt` names where the module's full source is (this repo's tag and
exlaunch's commit `f9f4b0d`).
