#!/bin/sh
# HSML build (msys2 ucrt64 g++), into out/:
#   hsml.dll            the loader core: goes to <game>\hsml\
#   <proxy>.dll         one per line of loader/proxies.txt (mfplat; winmm, dbghelp as spares): the DLLs the ports load, which load the core
#   hsml-ui.dll         the shared menu (ui/): goes to <game>\hsml\. Needs Dear ImGui v1.91.9 in vendor/imgui
#                       (git clone --depth 1 -b v1.91.9 https://github.com/ocornut/imgui vendor/imgui; IMGUI_DIR to
#                       override) and the Vulkan SDK's headers (VULKAN_SDK)
#   hsml-example.dll    example mod with a menu page (example/): goes to <game>\mods\HSML Example\hsml\, example/mod.txt beside hsml\
#                       Its page is drawn with the menu kit, sdk/hsml_kit.hpp (header only, -Isdk), as HSML's own pages are
# Offline test, no game needed (HOOKSHOT_EXE = the port's exe to test against: hookshot.exe, relink-game.exe, ...):
#   sh build.sh test [h<guest> | <guest> | @<host symbol> | all] ...
# checks the symbols, then each argument: h<guest> = f_<guest> will be hooked (its first bytes must be movable),
# <guest> = must exist (called), @name = port function that will be hooked, all = how many of all f_ functions HSML
# could hook (a survey, no result code). No arguments: the example's. Mods run it with their own list (their build.sh test).
# More offline checks, no game needed (tests/, into out/tests/; nothing there is shipped):
#   sh build.sh test-reloc   hand-made functions, one per instruction kind the relocator rewrites, hooked through the
#                            core's own Hook code and called through their trampolines; chaining, a failed mod's hooks
#                            taken out, Hook after start-up refused; decoder edge cases
#   sh build.sh test-log     the SDK's HsLog: "%lx" made 64-bit inside a conversion only, plain text as written
#   sh build.sh test-start   a tiny exe that imports mfplat.dll, run with the proxy, the core and a test mod: the core
#                            starts at the exe's entry point, outside the loader lock (and inside DllMain when the proxy
#                            is loaded by LoadLibrary); the last three logs are kept; a crash in HsmlInit is named
#   sh build.sh test-deps    mod.txt's id, requires, depends, optional, conflicts and the load order (spec test T11 and
#                            more): the same stand-in port with test mods and a stand-in menu that logs each mod's
#                            state and reason; mods without those keys must log as the core before them (06ad849)
#   sh build.sh test-mods    the in-game test mods (tests/mods/) into out/tests/mods/<name>/hsml/<name>.dll
# Menu preview, no game needed (after a build):
#   sh build.sh ui-preview [mods folder | -] [menu size %]
# the menu with the mods of that folder listed (nothing is loaded from it) and the example mod loaded for real, so its
# page registers and draws through the API; pad presses walk it; PNGs in out/ui-preview/ (painted on the CPU).
#   sh build.sh ui-check-mod <mod dll> <mod folder>   any mod's page checked like HSML's own (see there; ui-preview-mod: PNGs)
# Linux (HSML 2.1; on Linux or in WSL, g++ 12 or newer; outputs in out/linux/, the game's folder layout under
# out/linux/game/; the menu host is not built here yet):
#   sh build.sh linux               hsml/libhsml_preload.so (stage 0, in LD_PRELOAD), hsml/libhsml.so (the core),
#                                   hsml/hsml-start.sh (the launcher line), hsml-example.so; 0 warnings
#   sh build.sh linux test [...]    as `test` above, against the ELF (HOOKSHOT_ELF, default ~/hs/out/bin/hookshot)
#   sh build.sh linux test-reloc | test-log | test-deps   as on Windows (test-deps: the stand-in below in place of host.exe)
#   sh build.sh linux test-start    a stand-in PIE with f_ functions and a static constructor, started with LD_PRELOAD:
#                                   stage 0 before the exe's constructors, test mods (.so) load, hook, chain, a failed
#                                   mod's hook taken out, a late Hook refused, a child gets no LD_PRELOAD, the logs kept,
#                                   a crash in HsmlInit named with signal and module; and a helper run starts nothing
#   sh build.sh linux test-mods     the in-game test mods (tests/mods/) as .so into out/linux/tests/mods/
#   sh build.sh linux glibc         the newest glibc symbol version each built .so needs (the ports need 2.35)
set -e
cd "$(dirname "$0")"
if [ "$1" = linux ]; then shift; HSML_FROM="$OLDPWD" exec sh loader/linux/build.sh "$@"; fi   # (all Linux targets are there; HSML_FROM: where it was called from)
export PATH=/c/msys64/ucrt64/bin:$PATH
FLAGS="-O2 -std=c++17 -Wall -Wno-unused-function"
LINK="-shared -static -static-libgcc -static-libstdc++"
mkdir -p out
EXE="${HOOKSHOT_EXE:-D:\Gaming\EmulationLibrary\Switch 2\Ocarina of Time Remake\windows\ports\Hookshot\bin\hookshot.exe}"
if [ "$1" = test ]; then
    shift
    [ $# -gt 0 ] || set -- h82c415e0   # the example's hook: Link's update
    g++ $FLAGS -DHS_TEST -o out/hsmltest.exe loader/core.cpp
    out/hsmltest.exe "$EXE" "$@"
    exit $?
fi
proxy() {   # proxy <name> <out dll>
    g++ $FLAGS $LINK -DHSML_PROXY_NAME=$1 -DHSML_NAMES_INC="\"${1}_names.inc\"" -Iloader -o $2 loader/proxy.cpp loader/${1}_fwd.S loader/entry_stub.S loader/$1.def
}
if [ "$1" = test-reloc ]; then
    mkdir -p out/tests
    g++ $FLAGS -static -o out/tests/test_reloc.exe tests/reloc.cpp tests/reloc_fns.S && out/tests/test_reloc.exe
    exit $?
fi
if [ "$1" = test-log ]; then
    mkdir -p out/tests
    g++ $FLAGS -Wformat -static -o out/tests/test_log.exe tests/log.cpp sdk/hsml_mod.cpp && out/tests/test_log.exe out/tests
    exit $?
fi
if [ "$1" = test-mods ]; then   # (after a build: links the menu's ImGui objects, out/obj)
    IMGUI="${IMGUI_DIR:-vendor/imgui}"; OBJ=out/obj
    for m in tests/mods/*/; do
        n=$(basename $m); mkdir -p out/tests/mods/$n/hsml
        g++ $FLAGS $LINK -include sdk/hsml_imconfig.h -I$IMGUI -Isdk -o out/tests/mods/$n/hsml/$n.dll $m$n.cpp sdk/hsml_mod.cpp sdk/hsml_menu.cpp             $OBJ/imgui.o $OBJ/imgui_draw.o $OBJ/imgui_tables.o $OBJ/imgui_widgets.o $OBJ/imgui_demo.o
        cp $m/mod.txt out/tests/mods/$n/
        echo built out/tests/mods/$n/hsml/$n.dll
    done
    exit 0
fi
if [ "$1" = test-start ]; then
    T=out/tests/start; rm -rf $T; mkdir -p $T/hsml $T/mods/start-check/hsml $T/off
    g++ $FLAGS $LINK -o $T/hsml/hsml.dll loader/core.cpp
    proxy mfplat $T/mfplat.dll
    g++ $FLAGS -static -o $T/host.exe tests/start/host.cpp -lmfplat
    g++ $FLAGS -static -DHOST_DYNAMIC -o $T/dynhost.exe tests/start/host.cpp
    g++ $FLAGS $LINK -o $T/mods/start-check/hsml/start-check.dll tests/start/startmod.cpp
    mkdir -p $T/off/crash-init/hsml
    g++ $FLAGS $LINK -Isdk -o $T/off/crash-init/hsml/crash-init.dll tests/mods/crash-init/crash-init.cpp sdk/hsml_mod.cpp
    sh tests/start/check.sh $T
    exit $?
fi
if [ "$1" = test-deps ]; then
    T=out/tests/deps; rm -rf $T; mkdir -p $T/hsml $T/bin
    # (its own release, so the checks of "requires = hsml" don't follow HSML_RELEASE)
    g++ $FLAGS $LINK -DHSML_RELEASE='"2.10.0"' -o $T/bin/hsml.dll loader/core.cpp
    if git archive 06ad849 loader hsml.h 2>/dev/null | (mkdir -p $T/ref && tar -x -C $T/ref); then   # the core before mod.txt was read
        g++ $FLAGS $LINK -o $T/bin/hsml-ref.dll $T/ref/loader/core.cpp
    fi
    proxy mfplat $T/mfplat.dll
    g++ $FLAGS -static -o $T/host.exe tests/start/host.cpp -lmfplat
    g++ $FLAGS $LINK -o $T/bin/depmod.dll tests/deps/depmod.cpp
    g++ $FLAGS $LINK -o $T/bin/stubui.dll tests/deps/stubui.cpp
    g++ $FLAGS $LINK -DOLD_MENU -o $T/bin/stubui-old.dll tests/deps/stubui.cpp
    sh tests/deps/check.sh $T
    exit $?
fi
# Menu check, no game needed (after a build): sh build.sh ui-check [mods folder | -]
# the preview's pad walks (list and strip, into every page and back) at eight Menu sizes: some faults only show at
# fractional sizes (143 %: a name's box a pixel outside its strip, and the d-pad lost the focus). Each run also probes
# HSML's pages and the example mod's page (both tabs; its kit items report through the kit's probe hook) at three
# window sizes, both list layouts: wide, the page 360 px wide (T20 / T21's narrow) and 300 x 300 (lines "T20 ...")
if [ "$1" = ui-check ]; then
    fail=0
    for sc in 75 100 125 143 150 187 215 300; do
        rm -rf out/ui-preview; mkdir -p out/ui-preview
        r=$(out/ui_preview.exe out/ui-preview "${2:--}" out/hsml-example.dll example $sc 2>&1) || fail=1
        echo "$sc %: $(echo "$r" | tail -1)"; echo "$r" | grep -E "^(strip|list):|did not|WRONG|imgui assert:|^T17|^T20|^settings text" || true
    done
    # the same with Text: Sharp (Windows' Segoe UI at the menu's own size, as ui.cpp builds it)
    for sc in 75 100 125 143 150 187 215 300; do
        rm -rf out/ui-preview; mkdir -p out/ui-preview
        r=$(HSML_PREVIEW_SHARP=1 out/ui_preview.exe out/ui-preview "${2:--}" out/hsml-example.dll example $sc 2>&1) || fail=1
        echo "sharp $sc %: $(echo "$r" | tail -1)"; echo "$r" | grep -E "^(strip|list):|did not|WRONG|imgui assert:|^T17|^T20" || true
    done
    [ $fail -eq 0 ] && echo "ui check: ok" || echo "ui check: FAILED"
    exit $fail
fi
# A mod's page, no game needed (after a build here and the mod's own PC build; spec test T21):
#   sh build.sh ui-check-mod <mod dll> <mod folder>
# the preview loads the mod's DLL for real; its HsmlInit gets the port "offline" (PortName(), no game: HostOf answers 0,
# Hook does nothing), where a mod registers its page and hooks nothing (sdk/hsml_kit.hpp, top comment). Its page is
# opened in both list layouts, wide and 360 px wide, and every tab of its tab strip (stepped with ZR, as the pad does) is
# probed like HSML's own pages: no text cut off at an edge, nothing on top of something else (a line's tools, the kit's
# LineTools, may lie on their line, never on its text), every control the pad can't reach named (a search over every
# sequence of d-pad presses and A on tree lines; lines "T21 ..."). Eight Menu sizes, Classic and Sharp text. <mod folder>: its mod.txt and the
# settings file its HsmlInit reads; give it a copy (a Save on the page would write there). No pictures; for those:
#   sh build.sh ui-preview-mod <mod dll> <mod folder> [menu size %]   a PNG per tab and layout in out/ui-preview-mod/<folder>/
if [ "$1" = ui-check-mod ] || [ "$1" = ui-preview-mod ]; then
    abs() { case "$1" in /*|?:*) echo "$1" ;; *) echo "$OLDPWD/$1" ;; esac; }   # (build.sh runs in its own folder)
    dll=$(abs "$2"); dir=$(abs "${3%/}")
    [ -n "$2" ] && [ -f "$dll" ] && [ -d "$dir" ] || { echo "usage: sh build.sh $1 <mod dll> <mod folder> (not found: $dll / $dir)"; exit 255; }
    if [ "$1" = ui-preview-mod ]; then
        O="out/ui-preview-mod/$(basename "$dir")"; rm -rf "$O"; mkdir -p "$O"
        exec out/ui_preview.exe "$O" - "$dll" "$dir" "${4:-150}" mod-png
    fi
    O="out/ui-check-mod/$(basename "$dir")"; fail=0
    for sharp in 0 1; do
        for sc in 75 100 125 143 150 187 215 300; do
            rm -rf "$O"; mkdir -p "$O"
            r=$(HSML_PREVIEW_SHARP=$sharp out/ui_preview.exe "$O" - "$dll" "$dir" $sc mod 2>&1) || fail=1
            if [ $sharp = 1 ]; then t="sharp $sc %"; else t="$sc %"; fi
            echo "$t: $(echo "$r" | tail -1)"; echo "$r" | grep -E "did not|could not|imgui assert:|^T21( |: [0-9])" || true
        done
    done
    [ $fail -eq 0 ] && echo "ui check mod: ok" || echo "ui check mod: FAILED"
    exit $fail
fi
if [ "$1" = ui-preview ]; then
    rm -rf out/ui-preview; mkdir -p out/ui-preview
    exec out/ui_preview.exe out/ui-preview "${2:--}" out/hsml-example.dll example "${3:-150}"
fi
g++ $FLAGS $LINK -o out/hsml.dll loader/core.cpp
for p in $(grep -v '^#' loader/proxies.txt | awk 'NF {print $1}'); do
    proxy $p out/$p.dll
    echo built out/$p.dll
done
# the shared menu and everything that draws into it: one Dear ImGui build, the same settings on both sides
IMGUI="${IMGUI_DIR:-vendor/imgui}"
VKSDK="${VULKAN_SDK:-/c/VulkanSDK/1.4.341.1}"
[ -f "$IMGUI/imgui.h" ] || { echo "no Dear ImGui in $IMGUI: hsml-ui.dll and the example not built (see the top of build.sh)"; exit 1; }
IMFLAGS="-include sdk/hsml_imconfig.h -I$IMGUI"
BKFLAGS="-DIMGUI_IMPL_VULKAN_NO_PROTOTYPES -DIMGUI_IMPL_WIN32_DISABLE_GAMEPAD -I$IMGUI/backends -I$VKSDK/Include"
OBJ=out/obj; mkdir -p $OBJ
for f in imgui imgui_draw imgui_tables imgui_widgets imgui_demo backends/imgui_impl_vulkan backends/imgui_impl_win32; do
    o=$OBJ/$(basename $f).o
    [ -f $o ] && [ $o -nt $IMGUI/$f.cpp ] && [ $o -nt sdk/hsml_imconfig.h ] || g++ -O2 -std=c++17 $IMFLAGS $BKFLAGS -c $IMGUI/$f.cpp -o $o
done
IMOBJ="$OBJ/imgui.o $OBJ/imgui_draw.o $OBJ/imgui_tables.o $OBJ/imgui_widgets.o $OBJ/imgui_demo.o"
g++ $FLAGS $IMFLAGS $BKFLAGS -Isdk $LINK -o out/hsml-ui.dll ui/ui_vk.cpp ui/ui_win.cpp ui/menu.cpp $IMOBJ $OBJ/imgui_impl_vulkan.o $OBJ/imgui_impl_win32.o -ldwmapi -lgdi32 -limm32 -lgdiplus -lshell32
g++ $FLAGS $IMFLAGS -Isdk $LINK -o out/hsml-example.dll example/example.cpp sdk/hsml_mod.cpp sdk/hsml_menu.cpp $IMOBJ
g++ $FLAGS $IMFLAGS -Isdk -static -static-libgcc -static-libstdc++ -o out/ui_preview.exe ui/preview.cpp ui/menu.cpp ui/ui_paint.cpp $IMOBJ -lgdiplus
echo built out/hsml.dll out/hsml-ui.dll out/hsml-example.dll out/ui_preview.exe
# this PC only: the fresh build into every port it is installed in (replaces files, see the script; not part of the repo)
[ -f ../deploy-ports.py ] && python ../deploy-ports.py hsml || true
