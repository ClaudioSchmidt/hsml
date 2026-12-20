#!/bin/sh
# HSML's Linux build: `sh build.sh linux [target]` (the top build.sh hands everything after "linux" to this file).
# On Linux, or in WSL on a checkout under /mnt/c (a path with spaces works; g++ 12 or newer). Into out/linux/:
#   hsml/libhsml_preload.so   stage 0 (loader/linux/preload.c): goes to <game>/hsml/, started through LD_PRELOAD
#   hsml/libhsml.so           the core (loader/core.cpp, the same file as hsml.dll): goes to <game>/hsml/
#   hsml/hsml-start.sh        the launcher line as a script: goes to <game>/hsml/
#   hsml-example.so           the example mod: goes to <game>/mods/HSML Example/hsml/
#   hsml/libhsml-ui.so        the shared menu (ui/ui_vk.cpp + ui/ui_linux.cpp + ui/menu.cpp, the same code as hsml-ui.dll
#                             but for its host part), also the Vulkan layer: goes to <game>/hsml/. Needs Dear ImGui (as
#                             on Windows), vendor/stb_image.h (github.com/nothings/stb, public domain or MIT) and
#                             Vulkan's headers: the system's (libvulkan-dev, vulkan-headers), $VULKAN_SDK, or in WSL the
#                             Windows SDK's (/mnt/c/VulkanSDK/<version>/Include)
# Every .so: -fvisibility=hidden (only HsmlInit / HsmlCoreStartFrom / the menu's HsmlUi* are exported), libstdc++ and
# libgcc linked in (no C++ runtime of the system's is needed), -z defs (a missing symbol is a build error, not a load
# error).
# The menu, offline (no game, no GPU; after a build):
#   sh build.sh linux ui-check [mods folder | -]          as on Windows: the preview's pad walks and layout probes at the
#                                                           eight Menu sizes, Classic text (Sharp's font is not Segoe UI here)
#   sh build.sh linux ui-check-mod <mod .so | .dll> <mod folder>   a mod's page, as on Windows (Classic text); a .dll
#                                                           goes through the PE loader, as the core loads it
#   sh build.sh linux ui-check-example-dll                the example mod as a DLL (mingw g++ and llvm-mingw, static, the kit's
#                                                           flags), checked at all eight Menu sizes
#   sh build.sh linux ui-preview-mod <mod .so or .dll> <mod folder> [menu size %]   the same with PNGs
#   sh build.sh linux ui-test                             the Linux host's input and layer guard in a stand-in port
#                                                           (tests/linux/uitest.cpp)
#   sh build.sh linux layout-probe                        Dear ImGui's struct layout here equals mingw's (after a build), and a
#                                                           page built without -mms-bitfields is refused (tests/linux/layout/)
set -e
cd "$(dirname "$0")/../.."
L=out/linux; mkdir -p $L/hsml $L/obj
CXX="${CXX:-g++}"; CC="${CC:-gcc}"
# (-Wno-format-truncation: g++ on Linux checks every bounded snprintf of a path against PATH_MAX; cutting there is
# what the bound is for, as on Windows with MAX_PATH, where mingw's g++ does not warn)
COMPAT="-include loader/linux/glibc_compat.h"   # (every compile: what glibc 2.35 has, see there)
FLAGS="-O2 -std=c++17 -Wall -Wno-unused-function -Wno-format-truncation -fPIC -fvisibility=hidden $COMPAT"
SO="-shared -static-libstdc++ -static-libgcc -Wl,-z,defs -Wl,-z,noexecstack"
IMGUI="${IMGUI_DIR:-vendor/imgui}"
# (-mms-bitfields: every translation unit that includes a Dear ImGui header lays its bitfields out the Microsoft way, as
# mingw g++ and llvm-mingw do, so a DLL page and the menu agree on ImGuiContext and the other structs; the layout-probe
# target proves it. Not the core or the PE loader, except loader/linux/pe/pages.cpp: it reads ImGuiContext's PlatformIO
# (header only, no ImGui function is linked into the core), so it is built with these flags, apart from the glob below)
IMFLAGS="-mms-bitfields -include sdk/hsml_imconfig.h -I$IMGUI"
ELF="${HOOKSHOT_ELF:-$HOME/hs/out/bin/hookshot}"
standin() {   # standin <out>: the stand-in port (tests/linux/standin.c)
    $CC -O1 -Wall $COMPAT -fPIE -pie -rdynamic -o "$1" tests/linux/standin.c
}
imflags_stamp() {   # the cached ImGui objects are dropped when IMFLAGS (or the compiler's flags here) change
    st=$L/obj/imflags.txt
    echo "$CXX $COMPAT $IMFLAGS -O2 -std=c++17 -fPIC -fvisibility=hidden" | cmp -s - $st || {
        rm -f $L/obj/imgui*.o; echo "$CXX $COMPAT $IMFLAGS -O2 -std=c++17 -fPIC -fvisibility=hidden" > $st; }
}
imgui() {   # ImGui for the mods' pages (their pages register only where a menu host runs; they still link it)
    imflags_stamp
    for f in imgui imgui_draw imgui_tables imgui_widgets imgui_demo; do
        o=$L/obj/$f.o
        [ -f $o ] && [ $o -nt $IMGUI/$f.cpp ] && [ $o -nt sdk/hsml_imconfig.h ] && [ $o -nt loader/linux/glibc_compat.h ] || $CXX -O2 -std=c++17 -fPIC -fvisibility=hidden $COMPAT $IMFLAGS -c $IMGUI/$f.cpp -o $o
    done
    IMOBJ="$L/obj/imgui.o $L/obj/imgui_draw.o $L/obj/imgui_tables.o $L/obj/imgui_widgets.o $L/obj/imgui_demo.o"
}
PEFILES=$(ls loader/linux/pe/*.cpp | grep -v '/pages\.cpp$')   # (pages.cpp has its own flags: IMFLAGS)
core() {   # core <out> [flags]
    o=$1; shift
    $CXX $FLAGS $IMFLAGS "$@" -c loader/linux/pe/pages.cpp -o "$o.pages.o"
    $CXX $FLAGS "$@" $SO -o "$o" loader/core.cpp $PEFILES "$o.pages.o"
    rm -f "$o.pages.o"
}
stage0() {
    $CC -O2 -Wall -Wextra $COMPAT -fPIC -fvisibility=hidden -shared -Wl,-z,defs -Wl,-z,noexecstack -o "$1" loader/linux/preload.c
}
vkinc() {   # VKINC: where vulkan/vulkan.h is (empty: the system's include folder)
    for d in "${VULKAN_SDK:-/nonexistent}/include" "${VULKAN_SDK:-/nonexistent}/Include"; do
        [ -f "$d/vulkan/vulkan.h" ] && { VKINC="-I$d"; return 0; }
    done
    [ -f /usr/include/vulkan/vulkan.h ] && { VKINC=""; return 0; }
    for d in /mnt/c/VulkanSDK/*/Include; do [ -f "$d/vulkan/vulkan.h" ] && { VKINC="-I$d"; return 0; }; done
    echo "no Vulkan headers (vulkan/vulkan.h): install libvulkan-dev (or vulkan-headers), or set VULKAN_SDK"; return 1
}
ui() {   # ui <out> [flags]: the menu host (after imgui)
    o=$1; shift
    vkinc || exit 1
    [ -f vendor/stb_image.h ] || { echo "no vendor/stb_image.h: curl -L -o vendor/stb_image.h https://raw.githubusercontent.com/nothings/stb/master/stb_image.h"; exit 1; }
    BKFLAGS="-DIMGUI_IMPL_VULKAN_NO_PROTOTYPES -I$IMGUI/backends $VKINC"
    imflags_stamp
    b=$L/obj/imgui_impl_vulkan.o
    [ -f $b ] && [ $b -nt $IMGUI/backends/imgui_impl_vulkan.cpp ] && [ $b -nt sdk/hsml_imconfig.h ] && [ $b -nt loader/linux/glibc_compat.h ] || $CXX -O2 -std=c++17 -fPIC -fvisibility=hidden $COMPAT $IMFLAGS $BKFLAGS -c $IMGUI/backends/imgui_impl_vulkan.cpp -o $b
    $CXX $FLAGS $IMFLAGS $BKFLAGS -Isdk "$@" $SO -o "$o" ui/ui_vk.cpp ui/ui_linux.cpp ui/menu.cpp $IMOBJ $b
}
preview() {   # the menu preview (ui/preview.cpp, CPU painted), for ui-check
    # (+ the PE loader, so a .dll mod's page checks like a .so's: the same files the core links, pages.cpp with IMFLAGS)
    $CXX $FLAGS $IMFLAGS -c loader/linux/pe/pages.cpp -o $L/obj/preview_pages.o
    $CXX $FLAGS $IMFLAGS -Isdk -o $L/ui_preview ui/preview.cpp ui/menu.cpp ui/ui_paint.cpp $PEFILES $L/obj/preview_pages.o $IMOBJ -static-libstdc++ -static-libgcc
}

case "$1" in
"")
    stage0 $L/hsml/libhsml_preload.so
    core $L/hsml/libhsml.so
    cp loader/linux/hsml-start.sh $L/hsml/hsml-start.sh; chmod +x $L/hsml/hsml-start.sh
    [ -f "$IMGUI/imgui.h" ] || { echo "no Dear ImGui in $IMGUI: the example not built (see the top of build.sh)"; exit 1; }
    imgui
    $CXX $FLAGS $IMFLAGS -Isdk $SO -o $L/hsml-example.so example/example.cpp sdk/hsml_mod.cpp sdk/hsml_menu.cpp $IMOBJ
    ui $L/hsml/libhsml-ui.so
    preview
    echo "built $L/hsml/libhsml_preload.so $L/hsml/libhsml.so $L/hsml/hsml-start.sh $L/hsml-example.so $L/hsml/libhsml-ui.so $L/ui_preview"
    ;;
ui-check)   # as on Windows (build.sh ui-check), Classic text only: Sharp's font differs from Windows' Segoe UI here
    fail=0
    for sc in 75 100 125 143 150 187 215 300; do
        rm -rf $L/ui-preview; mkdir -p $L/ui-preview
        r=$($L/ui_preview $L/ui-preview "${2:--}" $L/hsml-example.so example $sc 2>&1) || fail=1
        echo "$sc %: $(echo "$r" | tail -1)"; echo "$r" | grep -E "^(strip|list):|did not|WRONG|imgui assert:|^T17|^T20|^settings text" || true
    done
    [ $fail -eq 0 ] && echo "ui check: ok" || echo "ui check: FAILED"
    exit $fail
    ;;
ui-check-example-dll)   # the example mod built as a Windows DLL (mingw g++, llvm-mingw: static, the kit's flags of the Windows build), its page checked at all eight Menu sizes
    [ -f $L/ui_preview ] || { echo "ui-check-example-dll: run sh build.sh linux first"; exit 1; }
    [ -f "$IMGUI/imgui.h" ] || { echo "no Dear ImGui in $IMGUI"; exit 1; }
    ran=0; bad=0
    exdll() {   # exdll <name> <compiler> <flag>...: example/example.cpp + the kit + ImGui as $L/example-dll/<name>/hsml-example.dll, then the eight-size check
        n=$1; c=$2; shift 2
        D=$L/example-dll/$n; rm -rf "$D"; mkdir -p "$D"
        KF="-O2 -std=c++17 -include sdk/hsml_imconfig.h -I$IMGUI -Isdk -DIMGUI_DISABLE_WIN32_FUNCTIONS $*"
        o=""
        for f in imgui imgui_draw imgui_tables imgui_widgets imgui_demo; do $c $KF -c $IMGUI/$f.cpp -o "$D/$f.o" || return 1; o="$o $D/$f.o"; done   # (ImGui itself without -Wall, as the Windows build)
        $c $KF -Wall -Wno-unused-function -shared -static -o "$D/hsml-example.dll" example/example.cpp sdk/hsml_mod.cpp sdk/hsml_menu.cpp $o || return 1
        rm -f $D/*.o
        echo "== $n: $(basename "$c")"
        sh "$0" ui-check-mod "$PWD/$D/hsml-example.dll" "$PWD/example"
    }
    for c in x86_64-w64-mingw32ucrt-g++ x86_64-w64-mingw32-g++; do
        if command -v $c >/dev/null 2>&1 && echo '#include <cstdio>' | $c -x c++ -E -dM - 2>/dev/null | grep -q '_UCRT'; then
            ran=$((ran + 1)); exdll mingw $c -static-libgcc -static-libstdc++ || bad=1; break
        fi
    done
    [ -n "${c:-}" ] && [ $ran -gt 0 ] || echo "not run (no x86_64-w64-mingw32 ucrt g++): the example as a mingw g++ DLL"
    LM="${HSML_LLVM_MINGW:-}"
    if [ -n "$LM" ] && [ -x "$LM/bin/x86_64-w64-mingw32-clang++" ]; then
        ran=$((ran + 1)); exdll llvm "$LM/bin/x86_64-w64-mingw32-clang++" -stdlib=libc++ || bad=1
    else
        echo "not run (HSML_LLVM_MINGW unset or without clang++): the example as an llvm-mingw DLL"
    fi
    [ $ran -eq 0 ] && { echo "ui check example dll: FAILED (no DLL toolchain found)"; exit 1; }
    [ $bad -eq 0 ] && echo "ui check example dll: ok ($ran of 2 toolchains)" || echo "ui check example dll: FAILED"
    exit $bad
    ;;
ui-check-mod|ui-preview-mod)   # as on Windows (build.sh ui-check-mod), Classic text only
    abs() { case "$1" in /*) echo "$1" ;; *) echo "${HSML_FROM:-$OLDPWD}/$1" ;; esac; }   # (this script runs in hsml/)
    so=$(abs "$2"); dir=$(abs "${3%/}")
    [ -n "$2" ] && [ -f "$so" ] && [ -d "$dir" ] || { echo "usage: sh build.sh linux $1 <mod .so or .dll> <mod folder> (not found: $so / $dir)"; exit 255; }
    if [ "$1" = ui-preview-mod ]; then
        O="$L/ui-preview-mod/$(basename "$dir")"; rm -rf "$O"; mkdir -p "$O"
        exec $L/ui_preview "$O" - "$so" "$dir" "${4:-150}" mod-png
    fi
    O="$L/ui-check-mod/$(basename "$dir")"; fail=0
    for sc in 75 100 125 143 150 187 215 300; do
        rm -rf "$O"; mkdir -p "$O"
        r=$(HSML_PREVIEW_SHARP=0 $L/ui_preview "$O" - "$so" "$dir" $sc mod 2>&1) || fail=1
        echo "$sc %: $(echo "$r" | tail -1)"; echo "$r" | grep -E "did not|could not|imgui assert:|^T21( |: [0-9])" || true
    done
    [ $fail -eq 0 ] && echo "ui check mod: ok" || echo "ui check mod: FAILED"
    exit $fail
    ;;
layout-probe)   # Dear ImGui's struct layout here equals mingw's (tests/linux/layout/probe.py), and a page built without it is refused
    T=$L/tests/layout; rm -rf $T; mkdir -p $T
    [ -f "$IMGUI/imgui.h" ] || { echo "no Dear ImGui in $IMGUI"; exit 1; }
    [ -f $L/ui_preview ] && [ -f $L/hsml-example.so ] || { echo "layout-probe: run sh build.sh linux first"; exit 1; }
    # (the headers' own text, preprocessed with the menu's flags, is what the member list is made from)
    printf '#include "imgui.h"\n#include "imgui_internal.h"\n' > $T/pre.cpp
    $CXX -E -P -std=c++17 $COMPAT $IMFLAGS -x c++ $T/pre.cpp -o $T/pre.ii
    python3 -I -B tests/linux/layout/probe.py gen $T/pre.ii $T || exit 1
    PF="-O0 -std=c++17 -Wall -Wno-invalid-offsetof -I$IMGUI -Isdk"
    # table <name> <compiler> <objcopy> [flags]: compile the probe, pull its .hsmlp section out as raw bytes
    table() { n=$1; c=$2; oc=$3; shift 3
        $c $PF "$@" -c $T/probe.cpp -o $T/$n.o && $oc -O binary --only-section=.hsmlp $T/$n.o $T/$n.bin; }
    # (this compiler with the flag is the reference's subject; without it, the negative case below)
    table linux $CXX objcopy $IMFLAGS -fPIC $COMPAT || exit 1   # (the flags every ImGui file here gets)
    table linux-plain $CXX objcopy $(echo "$IMFLAGS" | sed 's/-mms-bitfields//') -fPIC $COMPAT || exit 1
    fail=0; ran=0
    W=
    for c in x86_64-w64-mingw32ucrt-g++ x86_64-w64-mingw32-g++; do
        command -v $c > /dev/null 2>&1 || continue
        echo '#include <_mingw.h>' | $c -dM -E -x c++ - 2> /dev/null | grep -qw '_UCRT' && { W=$c; break; }
    done
    if [ -z "$W" ]; then
        echo "not run (no x86_64-w64-mingw32 ucrt g++): the mingw g++ table"
    else
        table mingw $W ${W%-g++}-objcopy -include sdk/hsml_imconfig.h || exit 1
        echo "linux g++ -mms-bitfields vs mingw g++:"
        python3 -I -B tests/linux/layout/probe.py cmp $T/names.txt $T/linux.bin $T/mingw.bin || fail=1; ran=1
    fi
    LM="${HSML_LLVM_MINGW:-}"
    if [ -n "$LM" ] && [ -x "$LM/bin/x86_64-w64-mingw32-clang++" ] && [ -x "$LM/bin/llvm-objcopy" ]; then
        table llvm "$LM/bin/x86_64-w64-mingw32-clang++" "$LM/bin/llvm-objcopy" -include sdk/hsml_imconfig.h -stdlib=libc++ || exit 1
        echo "linux g++ -mms-bitfields vs llvm-mingw clang++:"
        python3 -I -B tests/linux/layout/probe.py cmp $T/names.txt $T/linux.bin $T/llvm.bin || fail=1; ran=1
    else
        echo "not run (HSML_LLVM_MINGW unset or without clang++): the llvm-mingw table"
    fi
    [ $ran = 1 ] || { echo "layout-probe: FAILED (no reference compiler: mingw g++ or llvm-mingw)"; exit 1; }
    # the guard bites: without the flag the same compiler's table must differ from the flagged one
    echo "linux g++ without -mms-bitfields vs with it (must differ):"
    if python3 -I -B tests/linux/layout/probe.py cmp $T/names.txt $T/linux-plain.bin $T/linux.bin; then
        echo "layout-probe: FAILED (the table does not change without the flag: the probe cannot tell)"; fail=1
    fi
    # a page built without the flag is refused by the menu, with the layout line and no crash; the flagged example registers
    mkdir -p $T/old/mod; O=$T/old/obj; mkdir -p $O
    for f in imgui imgui_draw imgui_tables imgui_widgets imgui_demo; do
        $CXX -O1 -std=c++17 -fPIC -fvisibility=hidden $COMPAT -include sdk/hsml_imconfig.h -I$IMGUI -c $IMGUI/$f.cpp -o $O/$f.o || exit 1
    done
    $CXX -O1 -std=c++17 -Wall -fPIC -fvisibility=hidden $COMPAT -include sdk/hsml_imconfig.h -I$IMGUI -Isdk $SO -o $T/old/old.so \
        example/example.cpp sdk/hsml_mod.cpp sdk/hsml_menu.cpp $O/*.o || exit 1
    r=$(HSML_PREVIEW_SHARP=0 timeout 120 $L/ui_preview $T/old/out - $T/old/old.so example 100 mod 2>&1) && rc=0 || rc=$?
    echo "$r" | grep -E "page not used|T21" || true
    case $rc in 1) ;; *) echo "old-layout page: exit $rc, expected a plain failure (1): a crash or a pass"; fail=1 ;; esac
    echo "$r" | grep -q "built for another Dear ImGui layout or version" || { echo "old-layout page: the new refusal line is missing"; fail=1; }
    echo "$r" | grep -q "T21: the mod's page did not register" || { echo "old-layout page: it was not refused"; fail=1; }
    r=$(HSML_PREVIEW_SHARP=0 timeout 120 $L/ui_preview $T/ok - $L/hsml-example.so example 100 mod 2>&1) || { echo "flagged page: preview failed"; fail=1; }
    echo "$r" | grep -E "^T21" || true
    echo "$r" | grep -q "^T21: ok" || { echo "flagged page: did not register"; fail=1; }
    [ $fail -eq 0 ] && echo "layout-probe: ok" || echo "layout-probe: FAILED"
    exit $fail
    ;;
ui-test)   # the Linux host's input and layer guard in a stand-in port, no GPU (tests/linux/uitest.cpp)
    T=$L/tests/ui; rm -rf $T; mkdir -p $T/game/hsml
    imgui
    ui $T/libhsml-ui-test.so -DHSML_UI_TEST
    vkinc || exit 1
    $CXX -O2 -std=c++17 -Wall $COMPAT $VKINC -o $T/uitest tests/linux/uitest.cpp
    fail=0
    for m in normal layout names; do
        rm -rf $T/game; mkdir -p $T/game/hsml
        $T/uitest $T/libhsml-ui-test.so "$(pwd -P)/$T/game" $m || fail=1
    done
    [ $fail -eq 0 ] && echo "ui-test (linux): ok" || echo "ui-test (linux): FAILED"
    exit $fail
    ;;
test)
    shift
    [ $# -gt 0 ] || set -- h82c415e0   # the example's hook: Link's update
    $CXX -O2 -std=c++17 -Wall -Wno-unused-function -Wno-format-truncation $COMPAT $IMFLAGS -DHS_TEST -c loader/linux/pe/pages.cpp -o $L/obj/pages_test.o
    $CXX -O2 -std=c++17 -Wall -Wno-unused-function -Wno-format-truncation $COMPAT -DHS_TEST -o $L/hsmltest loader/core.cpp $PEFILES $L/obj/pages_test.o
    exec $L/hsmltest "$ELF" "$@"
    ;;
test-reloc)
    mkdir -p $L/tests
    $CXX -O2 -std=c++17 -Wall -Wno-unused-function -Wno-format-truncation $COMPAT -o $L/tests/test_reloc tests/reloc.cpp tests/reloc_fns.S
    exec $L/tests/test_reloc
    ;;
test-log)
    mkdir -p $L/tests
    $CXX -O2 -std=c++17 -Wall -Wno-unused-function -Wformat $COMPAT -o $L/tests/test_log tests/log.cpp sdk/hsml_mod.cpp
    exec $L/tests/test_log $L/tests
    ;;
test-mods)
    imgui
    for m in tests/mods/*/; do
        n=$(basename $m); mkdir -p $L/tests/mods/$n/hsml
        $CXX $FLAGS $IMFLAGS -Isdk $SO -o $L/tests/mods/$n/hsml/$n.so $m$n.cpp sdk/hsml_mod.cpp sdk/hsml_menu.cpp $IMOBJ
        cp $m/mod.txt $L/tests/mods/$n/
        echo "built $L/tests/mods/$n/hsml/$n.so"
    done
    ;;
test-start)
    T=$L/tests/start; rm -rf $T; mkdir -p $T/bin $T/hsml $T/off/crash-init/hsml
    stage0 $T/hsml/libhsml_preload.so
    core $T/hsml/libhsml.so
    standin $T/bin/standin
    $CXX $FLAGS $SO -Isdk -o $T/bin/startmod.so tests/linux/startmod.cpp
    for m in a-chain b-fails start-check; do mkdir -p $T/mods/$m/hsml; cp $T/bin/startmod.so $T/mods/$m/hsml/$m.so; done
    $CXX $FLAGS $SO -Isdk -o $T/off/crash-init/hsml/crash-init.so tests/mods/crash-init/crash-init.cpp sdk/hsml_mod.cpp
    exec sh tests/linux/check.sh $T
    ;;
test-deps)
    T=$L/tests/deps; rm -rf $T; mkdir -p $T/hsml $T/bin
    stage0 $T/hsml/libhsml_preload.so
    core $T/bin/libhsml.so -DHSML_RELEASE='"2.10.0"'   # (its own release, as on Windows)
    standin $T/bin/standin
    $CXX $FLAGS $SO -o $T/bin/depmod.so tests/deps/depmod.cpp
    $CXX $FLAGS $SO -o $T/bin/stubui.so tests/deps/stubui.cpp
    $CXX $FLAGS $SO -DOLD_MENU -o $T/bin/stubui-old.so tests/deps/stubui.cpp
    exec sh tests/deps/check.sh $T linux
    ;;
test-pe)   # the .dll mods of a Linux core (tests/linux/pe/check.sh): placeholder .dll files for the refusal cases, and test
           # DLLs built from tests/linux/pe/testdll.cpp with mingw's ucrt g++ (x86_64-w64-mingw32ucrt-g++, or the plain
           # x86_64-w64-mingw32-g++ when its headers define _UCRT); without one, those cases print "not run" and are skipped
    T=$L/tests/pe; rm -rf $T; mkdir -p $T/hsml $T/bin $T/dll
    stage0 $T/hsml/libhsml_preload.so
    # (the test core has the hooks of files.cpp's HSML_PE_TEST block: a swap between mapping and open(), a lowered Find budget, a
    # CloseHandle inside ReadFile; the plain core is the shipped one, which check.sh proves has none of them)
    core $T/bin/libhsml.so -DHSML_PE_TEST
    core $T/bin/libhsml-ship.so
    standin $T/bin/standin
    $CXX $FLAGS $SO -o $T/bin/depmod.so tests/deps/depmod.cpp
    $CXX $FLAGS $SO -o $T/bin/stubui.so tests/deps/stubui.cpp
    $CXX $FLAGS $SO -o $T/bin/dlclosespy.so tests/linux/pe/dlclosespy.cpp -ldl
    $CXX $FLAGS $SO -Isdk -o $T/bin/startmod.so tests/linux/startmod.cpp   # (a .so mod hooking f_80001000, the chain partner of the DLL)
    $CXX $FLAGS $SO -o $T/bin/menuui.so tests/linux/pe/menuui.cpp         # (a hsml-ui that answers 1 to IsOpen and TakesPad)
    imgui
    # (a hsml-ui with a real Dear ImGui context that draws the DLL pages of slice 02: tests/linux/pe/pageui.cpp)
    $CXX $FLAGS $IMFLAGS -Isdk $SO -o $T/bin/pageui.so tests/linux/pe/pageui.cpp $IMOBJ
    # (the call bridges alone, against Windows x64 code written in assembly there: tests/linux/pe/abitest.cpp)
    $CXX -O1 -std=c++17 -Wall -Wno-format-truncation $COMPAT -o $T/bin/abitest tests/linux/pe/abitest.cpp loader/linux/pe/winabi.cpp loader/linux/pe/tls.cpp
    # (the mapper alone, files read at the end of a guard page: no ASan, UBSan or valgrind here; tests/linux/pe/pemap.cpp)
    $CXX -O1 -std=c++17 -Wall -Wno-format-truncation $COMPAT -o $T/bin/pemap tests/linux/pe/pemap.cpp loader/linux/pe/image.cpp
    # (the sized function symbols of an ELF, crafted files: tests/linux/pe/funcsymtest.cpp)
    # (the path mapper alone, symlinks and hostile paths on the real disk: tests/linux/pe/winfstest.cpp)
    $CXX -O1 -std=c++17 -Wall -Wno-format-truncation $COMPAT -DHSML_PE_TEST -o $T/bin/winfstest tests/linux/pe/winfstest.cpp loader/linux/pe/winfs.cpp
    $CXX -O1 -std=c++17 -Wall -Wno-format-truncation $COMPAT -o $T/bin/funcsymtest tests/linux/pe/funcsymtest.cpp loader/linux/pe/funcsyms.cpp
    W=
    for c in x86_64-w64-mingw32ucrt-g++ x86_64-w64-mingw32-g++; do
        command -v $c > /dev/null 2>&1 || continue
        echo '#include <_mingw.h>' | $c -dM -E -x c++ - 2> /dev/null | grep -qw '_UCRT' && { W=$c; break; }
    done
    if [ -z "$W" ]; then
        echo "not run (no x86_64-w64-mingw32 ucrt g++): the test DLL cases"
    else
        D=$T/dll; P=${W%-g++}
        # (freestanding: no CRT start-up, which would add a TLS directory and imports of its own)
        WF="-O1 -std=c++17 -Wall -I. -fno-builtin -fno-tree-loop-distribute-patterns -fno-exceptions -fno-asynchronous-unwind-tables -shared -nostartfiles -nostdlib -Wl,-e,DllMain -Wl,--dynamicbase -Wl,--image-base=0x10000000"
        # one import library per DLL name: dlltool makes it from a .def (NONAME @77: an import by ordinal)
        printf 'LIBRARY KERNEL32.dll\nEXPORTS\nGetLastError\nSetLastError\n' > $D/k32.def
        printf 'LIBRARY KERNEL32.dll\nEXPORTS\nCreateWindowExW\nGetLastError\nSetLastError\n' > $D/fake.def
        printf 'LIBRARY KERNEL32.dll\nEXPORTS\nGetLastError\nSetLastError\nHsmlTestOrdinal @77 NONAME\n' > $D/ord.def
        for n in k32 fake ord; do $P-dlltool -d $D/$n.def -l $D/lib$n.a; done
        $W $WF -DMARK='"marker-good"' -o $D/good.dll tests/linux/pe/testdll.cpp $D/libk32.a
        $W $WF -DMARK='"marker-bad"' -o $D/bad.dll tests/linux/pe/testdll.cpp $D/libk32.a
        $W $WF -DMARK='"marker-null"' -DNULLINIT -o $D/null.dll tests/linux/pe/testdll.cpp $D/libk32.a
        $W $WF -DMARK='"marker-fake"' -DFAKEIMP=CreateWindowExW -o $D/fake.dll tests/linux/pe/testdll.cpp $D/libfake.a
        $W $WF -DMARK='"marker-ord"' -DORDIMP -o $D/ord.dll tests/linux/pe/testdll.cpp $D/libord.a
        $W $WF -DMARK='"marker-noinit"' -DNOINIT -o $D/noinit.dll tests/linux/pe/testdll.cpp $D/libk32.a
        $W $WF -DMARK='"marker-dmcrash"' -DDMCRASH -o $D/dmcrash.dll tests/linux/pe/testdll.cpp $D/libk32.a
        $W $WF -DMARK='"marker-dmfalse"' -DDMFALSE -o $D/dmfalse.dll tests/linux/pe/testdll.cpp $D/libk32.a
        $W $WF -DMARK='"marker-hdr"' -DHDRWRITE -o $D/hdr.dll tests/linux/pe/testdll.cpp $D/libk32.a
        $W $WF -DMARK='"marker-hook"' -DHOOKDLL -o $D/hookdll.dll tests/linux/pe/testdll.cpp $D/libk32.a
        $W $WF -DMARK='"marker-hookfail"' -DHOOKDLL -DHOOKFAIL -o $D/hookfail.dll tests/linux/pe/testdll.cpp $D/libk32.a
        $W $WF -DMARK='"marker-hooktwice"' -DHOOKDLL -DHOOKTWICE -o $D/hooktwice.dll tests/linux/pe/testdll.cpp $D/libk32.a
        $W $WF -DMARK='"marker-api"' -DAPIDLL -o $D/apidll.dll tests/linux/pe/testdll.cpp $D/libk32.a
        $W $WF -DMARK='"marker-tls"' -DTLSDLL -o $D/tlsdll.dll tests/linux/pe/testdll.cpp $D/libk32.a
        $W $WF -DMARK='"marker-tlsfalse"' -DTLSDLL -DDMFALSE -o $D/tlsfalse.dll tests/linux/pe/testdll.cpp $D/libk32.a
        $W $WF -DMARK='"marker-tlsnoinit"' -DTLSDLL -DNOINIT -o $D/tlsnoinit.dll tests/linux/pe/testdll.cpp $D/libk32.a
        $W $WF -DMARK='"marker-tlsinit0"' -DTLSDLL -DINIT0 -o $D/tlsinit0.dll tests/linux/pe/testdll.cpp $D/libk32.a
        $W $WF -DMARK='"marker-tlscrash"' -DTLSDLL -DTLSCRASH -o $D/tlscrash.dll tests/linux/pe/testdll.cpp $D/libk32.a
        $W $WF -DMARK='"marker-hookmany"' -DHOOKMANY -o $D/hookmany.dll tests/linux/pe/testdll.cpp $D/libk32.a
        $W $WF -DMARK='"marker-hookodd"' -DHOOKMANY -DPOOLODD -o $D/hookodd.dll tests/linux/pe/testdll.cpp $D/libk32.a
        # the shim groups (tests/linux/pe/testdll.cpp SHIMDLL): one import library per DLL name it takes imports from
        printf 'LIBRARY KERNEL32.dll\nEXPORTS\nGetLastError\nSetLastError\nVirtualAlloc\nVirtualProtect\nVirtualFree\nInitializeSRWLock\nAcquireSRWLockExclusive\nReleaseSRWLockExclusive\nTryAcquireSRWLockExclusive\nInitializeCriticalSection\nEnterCriticalSection\nTryEnterCriticalSection\nLeaveCriticalSection\nDeleteCriticalSection\nTlsAlloc\nTlsSetValue\nTlsGetValue\nTlsFree\nGetTickCount64\nSleep\nGetCurrentProcess\nWriteProcessMemory\nRtlLookupFunctionEntry\nCreateFileMappingA\nMapViewOfFile\nUnmapViewOfFile\nCloseHandle\n' > $D/shk32.def
        printf 'LIBRARY api-ms-win-crt-string-l1-1-0.dll\nEXPORTS\nstrncmp\nstrcspn\n' > $D/shstr.def
        printf 'LIBRARY api-ms-win-crt-stdio-l1-1-0.dll\nEXPORTS\n__stdio_common_vsprintf\n__stdio_common_vfprintf\n__acrt_iob_func\n' > $D/shio.def
        printf 'LIBRARY api-ms-win-crt-runtime-l1-1-0.dll\nEXPORTS\n_initialize_onexit_table\n_register_onexit_function\n_execute_onexit_table\n' > $D/shrt.def
        printf 'LIBRARY bcrypt.dll\nEXPORTS\nBCryptHash\n' > $D/shbc.def
        # the file calls (tests/linux/pe/testdll.cpp FILEDLL)
        printf 'LIBRARY KERNEL32.dll\nEXPORTS\nGetLastError\nSetLastError\nCreateFileW\nCreateFileA\nReadFile\nWriteFile\nFindFirstFileW\nFindFirstFileA\nFindNextFileW\nFindNextFileA\nFindClose\nGetFileAttributesW\nGetFileAttributesA\nCloseHandle\nGetModuleHandleW\n' > $D/filek32.def
        printf 'LIBRARY api-ms-win-crt-stdio-l1-1-0.dll\nEXPORTS\nfopen\nfclose\nfread\nfgets\n_fseeki64\n_ftelli64\n__acrt_iob_func\n__stdio_common_vfprintf\n' > $D/filecrt.def
        # (names the table does not have: a CRT call that is not ported, and a bcrypt function that is not SHA-256)
        printf 'LIBRARY api-ms-win-crt-stdio-l1-1-0.dll\nEXPORTS\nremove\n' > $D/fakecrt.def
        printf 'LIBRARY bcrypt.dll\nEXPORTS\nBCryptGenRandom\n' > $D/fakebc.def
        printf 'LIBRARY KERNEL32.dll\nEXPORTS\nGetLastError\nSetLastError\nCreateFileA\nReadFile\nWriteFile\nFindFirstFileA\nFindNextFileA\nFindClose\nCloseHandle\nVirtualAlloc\n' > $D/ownk32.def
        for n in shk32 shstr shio shrt shbc filek32 filecrt ownk32 fakecrt fakebc; do $P-dlltool -d $D/$n.def -l $D/lib$n.a; done
        $W $WF -DMARK='"marker-shim"' -DSHIMDLL -o $D/shim.dll tests/linux/pe/testdll.cpp $D/libshk32.a $D/libshstr.a $D/libshio.a $D/libshrt.a $D/libshbc.a
        $W $WF -DMARK='"marker-file"' -DFILEDLL -o $D/filedll.dll tests/linux/pe/testdll.cpp $D/libfilek32.a $D/libfilecrt.a
        # (who may use an open stream or handle, tests/linux/pe/testdll.cpp OWNDLL: the owner and another mod)
        $W $WF -DMARK='"marker-ownown"' -DOWNDLL -DROLE_OWN -o $D/ownown.dll tests/linux/pe/testdll.cpp $D/libownk32.a $D/libfilecrt.a
        $W $WF -DMARK='"marker-ownusr"' -DOWNDLL -DROLE_USR -o $D/ownusr.dll tests/linux/pe/testdll.cpp $D/libownk32.a $D/libfilecrt.a
        $W $WF -DMARK='"marker-owndm"' -DOWNDLL -DROLE_DM -DNOINIT -o $D/owndm.dll tests/linux/pe/testdll.cpp $D/libownk32.a $D/libfilecrt.a
        $W $WF -DMARK='"marker-owndmf"' -DOWNDLL -DROLE_DM -DDMFREAD -DNOINIT -o $D/owndmf.dll tests/linux/pe/testdll.cpp $D/libownk32.a $D/libfilecrt.a
        $W $WF -DMARK='"marker-fakecrt"' -DFAKEIMP=remove -o $D/fakecrt.dll tests/linux/pe/testdll.cpp $D/libk32.a $D/libfakecrt.a
        $W $WF -DMARK='"marker-fakebc"' -DFAKEIMP=BCryptGenRandom -o $D/fakebc.dll tests/linux/pe/testdll.cpp $D/libk32.a $D/libfakebc.a
        # the C runtime and KERNEL32 calls C++ runtimes need at load (tests/linux/pe/cxxrt.cpp): one import library per DLL name
        printf 'LIBRARY KERNEL32.dll\nEXPORTS\nFlsAlloc\nFlsGetValue\nFlsSetValue\nFlsFree\nInitOnceExecuteOnce\nSleepConditionVariableSRW\nWakeConditionVariable\nWakeAllConditionVariable\nSwitchToThread\nQueryPerformanceCounter\nQueryPerformanceFrequency\nGetSystemTimeAsFileTime\nGetLocalTime\nGetTickCount\nGetProcAddress\nGetModuleHandleA\nIsDebuggerPresent\nOutputDebugStringA\nGlobalAlloc\nGlobalFree\nGlobalLock\nGlobalUnlock\nMultiByteToWideChar\nWideCharToMultiByte\nGetLastError\nSetLastError\nInitializeSRWLock\nAcquireSRWLockExclusive\nReleaseSRWLockExclusive\n' > $D/cxk32.def
        printf 'LIBRARY api-ms-win-crt-heap-l1-1-0.dll\nEXPORTS\n_aligned_malloc\n_aligned_free\n' > $D/cxheap.def
        printf 'LIBRARY api-ms-win-crt-runtime-l1-1-0.dll\nEXPORTS\n_errno\nstrerror\n' > $D/cxrun.def
        printf 'LIBRARY api-ms-win-crt-string-l1-1-0.dll\nEXPORTS\nstrchr\nstrstr\nstrncpy\nstrnlen\nstrcat\n_strdup\n_strnicmp\nwcslen\nwcsnlen\n' > $D/cxstr.def
        printf 'LIBRARY api-ms-win-crt-convert-l1-1-0.dll\nEXPORTS\natoi\natof\nstrtol\nstrtoll\nstrtoul\nstrtoull\nstrtof\nwcstol\nwcstoll\nwcstoul\nwcstoull\nwcstod\nmbrtowc\nmbsrtowcs\nwcrtomb\n' > $D/cxconv.def
        printf 'LIBRARY api-ms-win-crt-utility-l1-1-0.dll\nEXPORTS\nqsort\n' > $D/cxutil.def
        printf 'LIBRARY api-ms-win-crt-locale-l1-1-0.dll\nEXPORTS\nlocaleconv\n___lc_codepage_func\n___mb_cur_max_func\n' > $D/cxloc.def
        printf 'LIBRARY api-ms-win-crt-stdio-l1-1-0.dll\nEXPORTS\nfflush\nfputc\nfputs\nfseek\nftell\n_lock_file\n_unlock_file\nfopen\n_wfopen\nfclose\nfread\nfputwc\n__stdio_common_vfwprintf\n__stdio_common_vsscanf\n' > $D/cxio.def
        printf 'LIBRARY api-ms-win-crt-math-l1-1-0.dll\nEXPORTS\nsinf\ncosf\nacosf\natan2f\nceilf\nfmodf\nlogf\npowf\nsqrtf\nlog\npow\n' > $D/cxmath.def
        for n in cxk32 cxheap cxrun cxstr cxconv cxutil cxloc cxio cxmath; do $P-dlltool -d $D/$n.def -l $D/lib$n.a; done
        $W $WF -DMARK='"marker-cxxrt"' -o $D/cxxrt.dll tests/linux/pe/cxxrt.cpp $D/libcxk32.a $D/libcxheap.a $D/libcxrun.a $D/libcxstr.a $D/libcxconv.a $D/libcxutil.a $D/libcxloc.a $D/libcxio.a $D/libcxmath.a
        # threads (loader/linux/pe/threads.cpp): tests/linux/pe/threaddll.cpp, and the same source with only SuspendThread
        printf 'LIBRARY KERNEL32.dll\nEXPORTS\nGetLastError\nSetLastError\nFlsAlloc\nFlsSetValue\nFlsFree\nCreateThread\nExitThread\nGetCurrentThread\nGetCurrentThreadId\nGetThreadId\nGetCurrentProcess\nCloseHandle\nWaitForSingleObject\nWaitForMultipleObjects\nCreateEventA\nSetEvent\nResetEvent\nCreateSemaphoreA\nReleaseSemaphore\nDuplicateHandle\nGetHandleInformation\nSuspendThread\nResumeThread\nGetThreadContext\nGetExitCodeThread\nSetThreadPriority\nGetThreadPriority\nOpenProcess\nGetCurrentProcessId\nGetProcessAffinityMask\nSetProcessAffinityMask\nSleep\nTlsAlloc\nTlsGetValue\n' > $D/thk32.def
        printf 'LIBRARY api-ms-win-crt-process-l1-1-0.dll\nEXPORTS\n_beginthreadex\n_endthreadex\n' > $D/thcrt.def
        for n in thk32 thcrt; do $P-dlltool -d $D/$n.def -l $D/lib$n.a; done
        $W $WF -DMARK='"marker-thr"' -o $D/threaddll.dll tests/linux/pe/threaddll.cpp $D/libthk32.a $D/libthcrt.a
        $W $WF -DMARK='"marker-sus"' -DS_NOSUSPEND -o $D/threadsus.dll tests/linux/pe/threaddll.cpp $D/libthk32.a $D/libthcrt.a
        # thread notifications to a DLL with no TLS directory (tests/linux/pe/dmthread.cpp), with and without DisableThreadLibraryCalls
        printf 'LIBRARY KERNEL32.dll\nEXPORTS\nCreateThread\nWaitForSingleObject\nCloseHandle\nDisableThreadLibraryCalls\n' > $D/dmk32.def
        $P-dlltool -d $D/dmk32.def -l $D/libdmk32.a
        $W $WF -DMARK='"marker-dmt"' -o $D/dmthread.dll tests/linux/pe/dmthread.cpp $D/libdmk32.a
        $W $WF -DMARK='"marker-dmn"' -DNODLLCALLS -o $D/dmthreadoff.dll tests/linux/pe/dmthread.cpp $D/libdmk32.a
        # a refused HsmlInit with a thread of its own still running (tls_refuse keeps that thread's TLS blocks)
        $W $WF -o $D/refusedll.dll tests/linux/pe/refusedll.cpp $D/libthk32.a
        # clipboard and shell (loader/linux/pe/clip.cpp): tests/linux/pe/clipdll.cpp, and the same source with only ShellExecuteW;
        # mingw g++ here, llvm-mingw's clang++ below (the same import libraries)
        printf 'LIBRARY KERNEL32.dll\nEXPORTS\nGetLastError\nSetLastError\nGlobalAlloc\nGlobalFree\nGlobalLock\nGlobalUnlock\nGlobalSize\nCreateThread\nWaitForSingleObject\nCloseHandle\n' > $D/clk32.def
        printf 'LIBRARY USER32.dll\nEXPORTS\nOpenClipboard\nCloseClipboard\nEmptyClipboard\nSetClipboardData\nGetClipboardData\n' > $D/clusr.def
        printf 'LIBRARY SHELL32.dll\nEXPORTS\nShellExecuteW\n' > $D/clshl.def
        for n in clk32 clusr clshl; do $P-dlltool -d $D/$n.def -l $D/lib$n.a; done
        $W $WF -o $D/clipdll.dll tests/linux/pe/clipdll.cpp $D/libclk32.a $D/libclusr.a $D/libclshl.a
        $W $WF -DS_SHELLONLY -o $D/shelldll.dll tests/linux/pe/clipdll.cpp $D/libclk32.a $D/libclusr.a $D/libclshl.a
        if [ -n "${HSML_LLVM_MINGW:-}" ] && [ -x "$HSML_LLVM_MINGW/bin/x86_64-w64-mingw32-clang++" ]; then
            LWF="-O1 -std=c++17 -Wall -I. -fno-builtin -fno-exceptions -fno-asynchronous-unwind-tables -shared -nostartfiles -nostdlib -Wl,-e,DllMain -Wl,--dynamicbase -Wl,--image-base=0x10000000"
            "$HSML_LLVM_MINGW/bin/x86_64-w64-mingw32-clang++" $LWF -o $D/clipdlll.dll tests/linux/pe/clipdll.cpp $D/libclk32.a $D/libclusr.a $D/libclshl.a
            "$HSML_LLVM_MINGW/bin/x86_64-w64-mingw32-clang++" $LWF -DS_SHELLONLY -o $D/shelldlll.dll tests/linux/pe/clipdll.cpp $D/libclk32.a $D/libclusr.a $D/libclshl.a
        fi
        # (what glibc's libm gives for the same inputs, as bit patterns: check.sh compares the DLL's line with it)
        $CC -O0 -fno-builtin -Wall $COMPAT -o $T/bin/libmbits tests/linux/pe/libmbits.c -lm
        $CC -O0 -fno-builtin -Wall $COMPAT -o $T/bin/cxxmath tests/linux/pe/cxxmath.c -lm
        # exception dispatch (loader/linux/pe/unwind.cpp): frames written by hand in tests/linux/pe/sehasm.S, chain.S and
        # hostile.S, driven by tests/linux/pe/sehdll.cpp (one scenario per -DS_<NAME>); these have unwind data (-fasynchronous-unwind-tables)
        printf 'LIBRARY KERNEL32.dll\nEXPORTS\nRaiseException\nRtlUnwindEx\nRtlCaptureContext\nRtlRestoreContext\nRtlVirtualUnwind\nRtlLookupFunctionEntry\nRtlPcToFileHeader\nVirtualProtect\n' > $D/sehk32.def
        printf 'LIBRARY VCRUNTIME140.dll\nEXPORTS\n_CxxThrowException\n' > $D/fakevcr.def
        for n in sehk32 fakevcr; do $P-dlltool -d $D/$n.def -l $D/lib$n.a; done
        SF="$WF -fasynchronous-unwind-tables -O0"
        sehdll() {   # name, scenario, extra source files, extra flags
            n=$1; s=$2; x=$3; shift 3
            $W $SF -DMARK="\"marker-$n\"" -DS_$s "$@" -o $D/$n.dll tests/linux/pe/sehdll.cpp tests/linux/pe/sehasm.S $x $D/libsehk32.a
        }
        printf 'LIBRARY KERNEL32.dll\nEXPORTS\nCreateThread\nWaitForSingleObject\nCreateEventA\nSetEvent\nGetCurrentThreadId\n' > $D/sehthr.def
        $P-dlltool -d $D/sehthr.def -l $D/libsehthr.a
        sehdll sehthree THREE ""
        sehdll sehtwo TWO "$D/libsehthr.a"
        sehdll sehchain CHAIN tests/linux/pe/chain.S
        sehdll sehresume RESUME ""
        sehdll sehinner INNER ""
        sehdll sehdeep DEEP ""
        sehdll sehnoh NOH ""
        sehdll sehlj LJ ""
        sehdll sehmxcsr MXCSR ""
        sehdll sehxstale XSTALE ""
        sehdll sehxstale0 XSTALE0 ""
        sehdll sehxgrow XGROW ""
        for ph in 0 1 2 3; do sehdll sehpoison$ph POISON "" -DPH=$ph; done
        sehdll sehcap CAP ""
        sehdll sehvu VU ""
        sehdll sehvupc VUPC ""
        sehdll sehtamper TAMPER tests/linux/pe/hostile.S -DHZ_TAMPER
        # the nesting cap (64), the chain cap (32) and the frame cap (10000): one DLL at the cap, one over it
        sehdll sehnest63 NEST "" -DNEST_LIM=63
        sehdll sehnest64 NEST "" -DNEST_LIM=64
        sehdll sehchl32 CHLONG tests/linux/pe/chainlong.S -DCHL_N=32
        sehdll sehchl33 CHLONG tests/linux/pe/chainlong.S -DCHL_N=33
        sehdll sehfrr9997 FRR "" -DFR_N=9997
        sehdll sehfrr9998 FRR "" -DFR_N=9998
        sehdll sehfru9996 FRU "" -DFR_N=9996
        sehdll sehfru9997 FRU "" -DFR_N=9997
        # the four unwind codes the .seh_ directives do not make (hand-written data in sehasm.S); MACH=1: with an error code
        sehdll sehcodes0 CODES "" -DMACH=0
        sehdll sehcodes1 CODES "" -DMACH=1
        # (HDRD: .hzx is the last section of the image, so the handler RVA at its end is past the image)
        sehdll hzHDRD HZ tests/linux/pe/hostile.S -DHZ_HDRD -Wl,--section-start,.hzx=0x10100000
        for h in CNT CHRD VER OP RSP SAVRSP CHIND FPREG RUN HOUT HDATA LOOP CHOUT CHEMPTY CHMIS CHINFOOUT RVA INDIRECT MISALIGN EMPTY OUTCODE UNSORT OVERLAP GOOD; do
            sehdll hz$h HZ tests/linux/pe/hostile.S -DHZ_$h
        done
        # the linker sorts .pdata: swap the last two 12-byte entries of hzUNSORT in the finished file
        set -- $($P-objdump -h $D/hzUNSORT.dll | awk '$2==".pdata"{print $3, $6}')
        a=$(( 0x$2 + 0x$1 - 24 ))
        dd if=$D/hzUNSORT.dll bs=1 skip=$a count=12 of=$D/hzu.e1 2> /dev/null
        dd if=$D/hzUNSORT.dll bs=1 skip=$((a + 12)) count=12 of=$D/hzu.e2 2> /dev/null
        dd if=$D/hzu.e2 of=$D/hzUNSORT.dll bs=1 seek=$a conv=notrunc 2> /dev/null
        dd if=$D/hzu.e1 of=$D/hzUNSORT.dll bs=1 seek=$((a + 12)) conv=notrunc 2> /dev/null
        rm -f $D/hzu.e1 $D/hzu.e2
        # real unwinder runtime, no C++ runtime: C with -fexceptions and cleanup attributes, mingw's libgcc_eh linked statically
        printf 'LIBRARY api-ms-win-crt-runtime-l1-1-0.dll\nEXPORTS\nabort\n' > $D/rtabort.def
        $P-dlltool -d $D/rtabort.def -l $D/librtabort.a
        for v in RAISE FORCED; do
            $P-gcc -O0 -Wall -I. -fexceptions -fasynchronous-unwind-tables -fno-builtin -shared -nostartfiles -nostdlib -static-libgcc \
                -Wl,-e,DllMain -Wl,--dynamicbase -Wl,--image-base=0x10000000 -DR_$v -o $D/rt$v.dll tests/linux/pe/rtdll.c \
                -Wl,--start-group -lgcc_eh -lgcc $D/librtabort.a $D/libsehk32.a -Wl,--end-group
        done
        # the same DLLs with llvm-mingw (clang, static libunwind, the real C runtime imports: fflush, getenv, __acrt_iob_func, ...)
        if [ -n "${HSML_LLVM_MINGW:-}" ] && [ -x "$HSML_LLVM_MINGW/bin/x86_64-w64-mingw32-clang" ]; then
            for v in RAISE FORCED; do
                "$HSML_LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -O0 -Wall -I. -fexceptions -fno-builtin -shared -static -nostartfiles \
                    -Wl,-e,DllMain -Wl,--dynamicbase -Wl,--image-base=0x10000000 -DR_$v -o $D/rtl$v.dll tests/linux/pe/rtdll.c -lunwind
            done
        fi
        $W $WF -DMARK='"marker-cxxthrow"' -DFAKEIMP=_CxxThrowException -o $D/cxxthrow.dll tests/linux/pe/testdll.cpp $D/libk32.a $D/libfakevcr.a
        # real C++ mods (tests/linux/pe/cxxdll.cpp): the whole runtime linked in statically, DllMain from the C runtime's startup;
        # cxxg* with mingw g++ (libstdc++, libgcc, winpthreads), cxxl* with llvm-mingw (libc++, libunwind) when HSML_LLVM_MINGW is set
        for v in "" UNCAUGHT QSORT; do
            $W -O1 -std=c++17 -Wall -I. -shared -static -static-libgcc -static-libstdc++ ${v:+-DC_$v} -o $D/cxxg$v.dll tests/linux/pe/cxxdll.cpp
            if [ -n "${HSML_LLVM_MINGW:-}" ] && [ -x "$HSML_LLVM_MINGW/bin/x86_64-w64-mingw32-clang++" ]; then
                "$HSML_LLVM_MINGW/bin/x86_64-w64-mingw32-clang++" -O1 -std=c++17 -Wall -I. -shared -static -stdlib=libc++ ${v:+-DC_$v} \
                    -o $D/cxxl$v.dll tests/linux/pe/cxxdll.cpp
            fi
        done
        # DLL menu pages (tests/linux/pe/pagedll.cpp and pageneg.cpp): the SDK's page helper and the vendored Dear ImGui linked
        # in statically, as a real mod has them (-DIMGUI_DISABLE_WIN32_FUNCTIONS: no user32/shell32 imports; the clipboard and
        # the open-in-shell go through the platform pointers the bridge swaps)
        # (the vendored sources are compiled without -Wall, as imgui() does for the host side; the test's own files with it)
        pgbuild() {   # pgbuild <compiler> <extra flags> <out prefix>
            c=$1; x=$2; g=$3
            PGF="-O1 -std=c++17 -I. -Isdk -I$IMGUI -include sdk/hsml_imconfig.h -DIMGUI_DISABLE_WIN32_FUNCTIONS -mms-bitfields $x"
            po=""
            for f in $IMGUI/imgui.cpp $IMGUI/imgui_draw.cpp $IMGUI/imgui_tables.cpp $IMGUI/imgui_widgets.cpp; do
                $c $PGF -c $f -o $D/pg$g-$(basename $f .cpp).o; po="$po $D/pg$g-$(basename $f .cpp).o"
            done
            $c $PGF -Wall -shared -static -o $D/pagedll$g.dll tests/linux/pe/pagedll.cpp sdk/hsml_menu.cpp $po
            $c $PGF -Wall -shared -static -o $D/pageneg$g.dll tests/linux/pe/pageneg.cpp
        }
        pgbuild $W "-static-libgcc -static-libstdc++" g
        if [ -n "${HSML_LLVM_MINGW:-}" ] && [ -x "$HSML_LLVM_MINGW/bin/x86_64-w64-mingw32-clang++" ]; then
            pgbuild "$HSML_LLVM_MINGW/bin/x86_64-w64-mingw32-clang++" "-stdlib=libc++" l
        fi
    fi
    exec sh tests/linux/pe/check.sh $T "$(pwd)"
    ;;
try-mod)   # a mod in the stand-in port: how far its HsmlInit gets without the game (the stand-in has none of its f_
           # functions, so a mod that needs them stops there), hsml.log and the mod's own logs.
           #   sh build.sh linux try-mod <mod .so> [<file>[=<name>] ...]   files go beside hsml/ in its folder (absolute paths)
    so=$2; shift 2
    n=$(basename "$so" .so); T=$L/tests/try/$n; rm -rf $T; mkdir -p $T/bin $T/hsml $T/mods/$n/hsml
    stage0 $T/hsml/libhsml_preload.so
    core $T/hsml/libhsml.so
    standin $T/bin/standin
    [ -z "$HSML_TRY_UI" ] || cp $L/hsml/libhsml-ui.so $T/hsml/   # (HSML_TRY_UI=1: with the menu; its input calls are not in the stand-in)
    cp "$so" $T/mods/$n/hsml/
    for f in "$@"; do case "$f" in *=*) cp "${f%%=*}" "$T/mods/$n/${f##*=}";; *) cp "$f" $T/mods/$n/;; esac; done
    (cd $T && LD_PRELOAD=./hsml/libhsml_preload.so ./bin/standin) || echo "stand-in exit status $?"
    echo "--- hsml.log"; cat $T/hsml.log
    for f in $T/*.log $T/*.txt; do [ -f "$f" ] && [ "$f" != $T/hsml.log ] && { echo "--- $(basename "$f")"; head -40 "$f"; }; done
    ls -la $T $T/mods/$n
    ;;
glibc)   # L7: the newest GLIBC_ version each .so needs; Hookshot's Linux build needs 2.35, so nothing above it
    bad=0
    shift
    find out/linux "$@" -name '*.so' -not -path '*/tests/*' | sort -u > $L/glibc-list.txt   # (more folders: a mod's out/linux)
    while IFS= read -r f; do
        v=$(objdump -T "$f" | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1)
        cxx=$(objdump -T "$f" | grep -c 'GLIBCXX_\|CXXABI_' || true)
        echo "$f: needs ${v:-no versioned glibc symbol}, ${cxx} libstdc++ symbols from the system"
        m=${v#GLIBC_2.}; m=${m%%.*}
        [ -n "$v" ] || bad=1
        [ -z "$v" ] || [ "$m" -le 35 ] || bad=1
        [ "$cxx" = 0 ] || bad=1
    done < $L/glibc-list.txt
    [ $bad = 0 ] && echo "glibc: ok (nothing above GLIBC_2.35, no system libstdc++)" || { echo "glibc: FAILED"; exit 1; }
    ;;
*)
    echo "sh build.sh linux [test | test-reloc | test-log | test-start | test-pe | test-deps | test-mods | glibc | ui-check | ui-check-mod | ui-check-example-dll | ui-preview-mod | ui-test | layout-probe]"; exit 2 ;;
esac
