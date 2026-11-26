#!/bin/sh
# Build the HSML module for Switch -> out/switch/HSML/exefs/subsdk3 (the install: the folder HSML beside the mods' folders,
# e.g. <emulator>/load/0400486024DEC000/HSML/exefs/subsdk3). Design: switch/DESIGN.md; code: switch/host/main.cpp.
# Usage (from Git Bash, in any folder): sh switch/host/build.sh          the module, menu version 4
#                                       sh switch/host/build.sh probe    the probe (no menu) -> out/switch-probe/HSML/exefs/subsdk3
# Needs, as the mods' Switch builds:
#   devkitPro with devkitA64 in C:\devkitPro (make runs in devkitPro's own msys2 shell)
#   exlaunch at f9f4b0d in vendor/exlaunch (EXLAUNCH_DIR to override):
#     git clone https://github.com/shadowninja108/exlaunch vendor/exlaunch && git -C vendor/exlaunch checkout f9f4b0d
#   Dear ImGui v1.91.9 in vendor/imgui (IMGUI_DIR to override; the PC build's copy), configured by
#   switch/nx_imconfig.h: the same file in every Switch mod, so the mods' pages draw into this module's context
# Prints the module's bss from its NSO header (offset 0x3c): it must stay under 1 MB (the menu's 26 MB come from the
# heap at run time; the bss of all mod modules together has a ceiling near 37 MB).
set -e
cd "$(dirname "$0")/../.."
EXL="${EXLAUNCH_DIR:-vendor/exlaunch}"
I="${IMGUI_DIR:-vendor/imgui}"
UI="${UI_DIR:-ui}"   # the menu (ui/menu.*, ui/ui_paint.*); UI_DIR: another copy, e.g. a commit's
[ -f "$EXL/Makefile" ] || { echo "exlaunch not found in $EXL (see the top of switch/host/build.sh)"; exit 1; }
PROBE=""; OUT=out/switch/HSML/exefs/subsdk3
if [ "$1" = probe ]; then PROBE="-DHSML_HOST_PROBE"; OUT=out/switch-probe/HSML/exefs/subsdk3; fi
[ -n "$PROBE" ] || [ -f "$I/imgui.h" ] || { echo "Dear ImGui not found in $I (see the top of switch/host/build.sh)"; exit 1; }
# exlaunch's Makefile breaks on a path with spaces: build in the temp folder then
B=out/switch-exl
case "$PWD" in *" "*) B="$(cygpath -u "${TEMP:-/tmp}")/hsml-switch-exl" ;; esac
rm -rf "$B" && mkdir -p "$(dirname "$B")" && cp -r "$EXL" "$B" && rm -rf "$B/.git"
P="$B/source/program"
cp switch/host/main.cpp "$P/main.cpp"
cp hsml.h "$B/source/"   # (hsml_nx.h and menu.hpp include "../hsml.h")
cp switch/hsml_nx.h switch/nx_fs.hpp "$P/"
if [ -z "$PROBE" ]; then
    cp $I/imgui.cpp $I/imgui_draw.cpp $I/imgui_tables.cpp $I/imgui_widgets.cpp $I/imgui_demo.cpp $I/imgui.h $I/imgui_internal.h \
       $I/imstb_rectpack.h $I/imstb_textedit.h $I/imstb_truetype.h "$P/"
    cp switch/nx_imconfig.h "$P/imconfig.h"
    cp "$UI/menu.cpp" "$UI/menu.hpp" "$UI/ui_paint.cpp" "$UI/ui_paint.hpp" sdk/hsml_kit.hpp switch/modmenu_nx.inc "$P/"   # (menu.cpp is built from the kit, sdk/hsml_kit.hpp)
fi
# the build folder's absolute path (with the Windows user name) stays out of the binary's assert texts
MAP="-ffile-prefix-map=$(cygpath -m "$(cd "$B" && pwd)")=build"
/c/devkitPro/msys2/usr/bin/bash.exe -lc "export DEVKITPRO=/opt/devkitpro; cd '$(cygpath -m "$B")' && make -j8 LIBS=-lm CXX_FLAGS=\"$MAP -Wno-non-c-typedef-for-linkage -Wno-unused-function -Wno-error=array-bounds -Wno-error=format-truncation -DHSML_NX_MENU_VERSION=4 $PROBE\""
mkdir -p "$(dirname "$OUT")"
cp "$B/deploy/subsdk9" "$OUT"
ls -l "$OUT"
python -c "import struct,sys; d=open(sys.argv[1],'rb').read(0x40); print('bss %.3f MB' % (struct.unpack_from('<I', d, 0x3c)[0] / 1048576))" "$OUT"
