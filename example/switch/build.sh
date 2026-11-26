#!/bin/sh
# Build the HSML example mod for Switch -> out/switch/HSML Example/exefs/subsdk4 (the install: the folder "HSML Example"
# beside HSML's, e.g. <emulator>/load/0400486024DEC000/HSML Example/exefs/subsdk4). Code: example/switch/main.cpp.
# Usage (from Git Bash, in any folder): sh example/switch/build.sh
# Needs, as the HSML module's build (switch/host/build.sh):
#   devkitPro with devkitA64 in C:\devkitPro (make runs in devkitPro's own msys2 shell)
#   exlaunch at f9f4b0d in vendor/exlaunch (EXLAUNCH_DIR to override):
#     git clone https://github.com/shadowninja108/exlaunch vendor/exlaunch && git -C vendor/exlaunch checkout f9f4b0d
#   Dear ImGui v1.91.9 in vendor/imgui (IMGUI_DIR to override), configured by switch/nx_imconfig.h: the same file in
#   every Switch mod, so the page draws with this module's ImGui into the HSML module's context
# A mod of your own copies this script and changes what is copied as main.cpp (its sources) and OUT (its folder and a
# free subsdk slot: HSML takes 3; on the author's install 0 to 2 and 6 to 9 are taken).
set -e
cd "$(dirname "$0")/../.."
EXL="${EXLAUNCH_DIR:-vendor/exlaunch}"
I="${IMGUI_DIR:-vendor/imgui}"
OUT="out/switch/HSML Example/exefs/subsdk4"
[ -f "$EXL/Makefile" ] || { echo "exlaunch not found in $EXL (see the top of example/switch/build.sh)"; exit 1; }
[ -f "$I/imgui.h" ] || { echo "Dear ImGui not found in $I (see the top of example/switch/build.sh)"; exit 1; }
# exlaunch's Makefile breaks on a path with spaces: build in the temp folder then
B=out/switch-example-exl
case "$PWD" in *" "*) B="$(cygpath -u "${TEMP:-/tmp}")/hsml-example-exl" ;; esac
rm -rf "$B" && mkdir -p "$(dirname "$B")" && cp -r "$EXL" "$B" && rm -rf "$B/.git"
P="$B/source/program"
cp example/switch/main.cpp "$P/main.cpp"
# what a client builds in: the contract, the client file, the SD card helpers, the page's side of the menu, hsml.h one
# folder above (hsml_nx.h and hsml_menu.hpp include "../hsml.h"), Dear ImGui with HSML's configuration
cp switch/hsml_nx.h switch/nx_fs.hpp switch/client/hsml_client.inc sdk/hsml_menu.cpp sdk/hsml_menu.hpp "$P/"
cp hsml.h "$B/source/"
cp $I/imgui.cpp $I/imgui_draw.cpp $I/imgui_tables.cpp $I/imgui_widgets.cpp $I/imgui_demo.cpp $I/imgui.h $I/imgui_internal.h \
   $I/imstb_rectpack.h $I/imstb_textedit.h $I/imstb_truetype.h "$P/"
cp switch/nx_imconfig.h "$P/imconfig.h"
# the build folder's absolute path (with the Windows user name) stays out of the binary's assert texts
MAP="-ffile-prefix-map=$(cygpath -m "$(cd "$B" && pwd)")=build"
/c/devkitPro/msys2/usr/bin/bash.exe -lc "export DEVKITPRO=/opt/devkitpro; cd '$(cygpath -m "$B")' && make -j8 LIBS=-lm CXX_FLAGS=\"$MAP -Wno-non-c-typedef-for-linkage -Wno-unused-function -Wno-error=array-bounds -Wno-error=format-truncation\""
mkdir -p "$(dirname "$OUT")"
cp "$B/deploy/subsdk9" "$OUT"
ls -l "$OUT"
python -c "import struct,sys; d=open(sys.argv[1],'rb').read(0x40); print('bss %.3f MB' % (struct.unpack_from('<I', d, 0x3c)[0] / 1048576))" "$OUT"
