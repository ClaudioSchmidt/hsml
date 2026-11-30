#!/bin/sh
# sh build.sh linux test-pe: the .dll mods of a Linux core. Runs the stand-in port (tests/linux/standin.c, in
# <folder>/bin) with stage 0 and the real core, in mod folders made here from one test .so (tests/deps/depmod.cpp)
# and placeholder .dll files (text: this slice's PE back end refuses every .dll before it reads a byte of it).
# Cases: the per-folder choice (a .dll only where a folder holds no .so, hsml/ and hookshot/ together), the refusal
# lines (hsml.log and the menu's text), and the HSML_LINUX_DLL switch (0 = off, empty or 1 = on, one line only).
cd "$1" || exit 1
fail=0
ok() { echo "ok   $1"; }
no() { echo "FAIL $1"; fail=1; }
has() { if grep -qF -- "$1" hsml.log; then ok "$2"; else no "$2 (no \"$1\" in hsml.log)"; fi; }
hasnt() { if grep -qF -- "$1" hsml.log; then no "$2 (\"$1\" in hsml.log)"; else ok "$2"; fi; }
count() {   # count <text> <n> <what>: the text is in hsml.log exactly n times
    n=$(grep -cF -- "$1" hsml.log)
    if [ "$n" = "$2" ]; then ok "$3"; else no "$3 ($n lines with \"$1\", not $2)"; fi
}
host() { LD_PRELOAD=./hsml/libhsml_preload.so ./bin/standin > /dev/null; }   # (relative: LD_PRELOAD splits at spaces)
mod() {   # mod <folder> <file> ...: files are bin/depmod.so (a .so) or a placeholder (a .dll), in hsml/ or hookshot/
    f=$1; shift
    for p in "$@"; do
        mkdir -p "mods/$f/${p%/*}"
        case "$p" in *.so) cp bin/depmod.so "mods/$f/$p" ;; *) echo "placeholder, not a PE file" > "mods/$f/$p" ;; esac
    done
}
cp bin/libhsml.so hsml/libhsml.so; cp bin/stubui.so hsml/libhsml-ui.so

mod a hsml/a.so hsml/a.dll                 # both in one folder: the .so only
mod b hsml/b.dll                           # a .dll only: tried, and refused
mod c hookshot/c.so hsml/c.dll             # .so in the other subfolder: still the .so only (per mod folder)
mod d hookshot/d.dll                       # a second .dll-only folder, in the 1.0 layout
mod _e hsml/e.dll                          # an off folder is off, whatever it holds

# ---- run 1: HSML_LINUX_DLL unset ----
host
has "a/hsml/a.so: loaded" "a: its .so loads"
hasnt "a.dll" "a: nothing about its .dll"
has "c/hookshot/c.so: loaded" "c: its .so loads (the .dll is in hsml/, the .so in hookshot/)"
hasnt "c.dll" "c: nothing about its .dll"
has "b/hsml/b.dll: loading" "b: its .dll is tried"
has "b/hsml/b.dll: load failed (the PE loader is not built yet)" "b: the failure line names the file and why"
has "[stub-ui] b: state 2 (HsmlUiModStatus): b.dll did not load (the PE loader is not built yet)" "b: the menu row says why"
has "d/hookshot/d.dll: load failed (the PE loader is not built yet)" "d: a .dll in hookshot/ is tried too"
has "_e/hsml/e.dll: off (folder name starts with _)" "_e: an off folder is off"
hasnt "loaded through the PE loader" "no .dll counted as loaded"
hasnt "fallback off" "the switch is not mentioned while it is on"
has "2 mod(s) loaded, some failed" "the count: a and c loaded, b and d failed"

# ---- runs 2 and 3: the switch ----
HSML_LINUX_DLL=0 host
has "a/hsml/a.so: loaded" "HSML_LINUX_DLL=0: a's .so still loads"
hasnt "b.dll" "HSML_LINUX_DLL=0: b (a .dll-only folder) is not a mod"
hasnt "d.dll" "HSML_LINUX_DLL=0: d is not a mod either"
count ".dll fallback off (HSML_LINUX_DLL=0)" 1 "HSML_LINUX_DLL=0: the line is there once, for two .dll-only folders"
has "2 mod(s) loaded" "HSML_LINUX_DLL=0: a and c, no failures"
HSML_LINUX_DLL= host
has "b/hsml/b.dll: load failed" "HSML_LINUX_DLL= (empty): on"
hasnt "fallback off" "HSML_LINUX_DLL= (empty): no line"
HSML_LINUX_DLL=1 host
has "b/hsml/b.dll: load failed" "HSML_LINUX_DLL=1: on"
hasnt "fallback off" "HSML_LINUX_DLL=1: no line"
HSML_LINUX_DLL=00 host
has "b/hsml/b.dll: load failed" "HSML_LINUX_DLL=00: on (only exactly 0 turns it off)"

# ---- a mod folder with no .dll at all, the switch off: no line ----
rm -rf mods/b mods/d mods/_e
HSML_LINUX_DLL=0 host
hasnt "fallback off" "HSML_LINUX_DLL=0 and no .dll-only folder: no line"

[ $fail -eq 0 ] && echo "test-pe: ok" || echo "test-pe: FAILED"
exit $fail
