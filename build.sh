#!/bin/sh
# HSML build (msys2 ucrt64 g++), into out/:
#   hsml.dll            the loader core: goes to <game>\hsml\
#   <proxy>.dll         one per line of loader/proxies.txt (mfplat; winmm, dbghelp as spares): the DLLs the ports load, which load the core
#   hsml-ui.dll         the shared menu (ui/): goes to <game>\hsml\. Needs Dear ImGui v1.91.9 in vendor/imgui
#                       (git clone --depth 1 -b v1.91.9 https://github.com/ocornut/imgui vendor/imgui; IMGUI_DIR to
#                       override) and the Vulkan SDK's headers (VULKAN_SDK)
#   hsml-example.dll    example mod with a menu page (example/): goes to <game>\mods\HSML Example\hsml\, example/mod.txt beside hsml\
# Offline test, no game needed (HOOKSHOT_EXE = the port's exe to test against: hookshot.exe, relink-game.exe, ...):
#   sh build.sh test [h<guest> | <guest> | @<host symbol> | all] ...
# checks the symbols, then each argument: h<guest> = f_<guest> will be hooked (its first bytes must be movable),
# <guest> = must exist (called), @name = port function that will be hooked, all = how many of all f_ functions HSML
# could hook (a survey, no result code). No arguments: the example's. Mods run it with their own list (their build.sh test).
# Menu preview, no game needed (after a build):
#   sh build.sh ui-preview [mods folder | -] [menu size %]
# the menu with the mods of that folder listed (nothing is loaded from it) and the example mod loaded for real, so its
# page registers and draws through the API; pad presses walk it; PNGs in out/ui-preview/ (painted on the CPU).
set -e
cd "$(dirname "$0")"
export PATH=/c/msys64/ucrt64/bin:$PATH
FLAGS="-O2 -std=c++17 -Wall -Wno-unused-function -Wno-format"
LINK="-shared -static -static-libgcc -static-libstdc++"
mkdir -p out
EXE="${HOOKSHOT_EXE:-D:\Gaming\EmulationLibrary\Switch 2\Hookshot\bin\hookshot.exe}"
if [ "$1" = test ]; then
    shift
    [ $# -gt 0 ] || set -- h82c415e0   # the example's hook: Link's update
    g++ $FLAGS -DHS_TEST -o out/hsmltest.exe loader/core.cpp
    out/hsmltest.exe "$EXE" "$@"
    exit $?
fi
# Menu check, no game needed (after a build): sh build.sh ui-check [mods folder | -]
# the preview's pad walks (list and strip, into every page and back) at eight Menu sizes: some faults only show at
# fractional sizes (143 %: a name's box a pixel outside its strip, and the d-pad lost the focus)
if [ "$1" = ui-check ]; then
    fail=0
    for sc in 75 100 125 143 150 187 215 300; do
        rm -rf out/ui-preview; mkdir -p out/ui-preview
        r=$(out/ui_preview.exe out/ui-preview "${2:--}" out/hsml-example.dll example $sc 2>&1) || fail=1
        echo "$sc %: $(echo "$r" | tail -1)"; echo "$r" | grep -E "^(strip|list):|did not|WRONG|imgui assert:" || true
    done
    [ $fail -eq 0 ] && echo "ui check: ok" || echo "ui check: FAILED"
    exit $fail
fi
if [ "$1" = ui-preview ]; then
    rm -rf out/ui-preview; mkdir -p out/ui-preview
    exec out/ui_preview.exe out/ui-preview "${2:--}" out/hsml-example.dll example "${3:-150}"
fi
g++ $FLAGS $LINK -o out/hsml.dll loader/core.cpp
for p in $(grep -v '^#' loader/proxies.txt | awk 'NF {print $1}'); do
    g++ $FLAGS $LINK -DHSML_PROXY_NAME=$p -DHSML_NAMES_INC="\"${p}_names.inc\"" -Iloader -o out/$p.dll loader/proxy.cpp loader/${p}_fwd.S loader/$p.def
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
g++ $FLAGS $IMFLAGS $BKFLAGS $LINK -o out/hsml-ui.dll ui/ui.cpp ui/menu.cpp $IMOBJ $OBJ/imgui_impl_vulkan.o $OBJ/imgui_impl_win32.o -ldwmapi -lgdi32 -limm32 -lgdiplus -lshell32
g++ $FLAGS $IMFLAGS -Isdk $LINK -o out/hsml-example.dll example/example.cpp sdk/hsml_mod.cpp sdk/hsml_menu.cpp $IMOBJ
g++ $FLAGS $IMFLAGS -static -static-libgcc -static-libstdc++ -o out/ui_preview.exe ui/preview.cpp ui/menu.cpp ui/ui_paint.cpp $IMOBJ -lgdiplus
echo built out/hsml.dll out/hsml-ui.dll out/hsml-example.dll out/ui_preview.exe
