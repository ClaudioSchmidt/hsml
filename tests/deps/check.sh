#!/bin/sh
# sh build.sh test-deps: mod.txt (id, requires, depends, optional, conflicts) and the load order. Runs the stand-in port
# (tests/start/host.cpp, built by build.sh) in <folder> with test mods made here from one DLL (tests/deps/depmod.cpp).
# The core in <folder>/bin is built with HSML_RELEASE 2.10.0, so "requires = hsml 2.9" tests 2.10 against 2.9 whatever
# the real release is. Run 1: every case (spec test T11 first), with a stand-in menu that logs the state and reason it
# gets. Run 2: the same with a menu from before 2.1 (HsmlUiMod only). Run 3: mods without the new keys give the same
# hsml.log as the core of Phase 3 (06ad849, before mod.txt was read), when build.sh could build that one.
# Linux (sh build.sh linux test-deps, second argument "linux"): the same cases with .so files, / in the paths and the
# Linux stand-in port (tests/linux/standin.c in <folder>/bin, started with stage 0 in LD_PRELOAD); run 3's comparison
# with the Phase 3 core is Windows only (that core has no Linux build).
cd "$1" || exit 1
if [ "$2" = linux ]; then
    X=so; B=/; CORE=libhsml.so; UI=libhsml-ui.so; BAD=""
    host() { LD_PRELOAD=./hsml/libhsml_preload.so ./bin/standin > /dev/null; }   # (relative: LD_PRELOAD splits at spaces)
else
    X=dll; B='\'; CORE=hsml.dll; UI=hsml-ui.dll; BAD="Windows error 193"
    host() { ./host.exe > /dev/null; }
fi
fail=0
ok() { echo "ok   $1"; }
no() { echo "FAIL $1"; fail=1; }
has() { if grep -qF -- "$1" hsml.log; then ok "$2"; else no "$2 (no \"$1\" in hsml.log)"; fi; }
hasnt() { if grep -qF -- "$1" hsml.log; then no "$2 (\"$1\" in hsml.log)"; else ok "$2"; fi; }
at() { grep -nF -- "$1" hsml.log | head -1 | cut -d: -f1; }
before() {   # before <folder a> <folder b>: a's DLL loads before b's
    a=$(at "$1${B}hsml${B}$1.$X: loading"); b=$(at "$2${B}hsml${B}$2.$X: loading")
    if [ -n "$a" ] && [ -n "$b" ] && [ "$a" -lt "$b" ]; then ok "$1 loads before $2"; else no "$1 loads before $2 (log lines '$a', '$b')"; fi
}
loaded() { has "$1${B}hsml${B}$1.$X: loaded" "$1 loads"; }
skipped() {   # skipped <folder> <reason>: one warning line with the reason, and its DLL is never loaded
    has "warning [hsml] $1: not loaded: $2" "$1 is skipped: $2"
    hasnt "$1${B}hsml${B}$1.$X: loading" "$1: its DLL is not loaded"
}
mod() {   # mod <folder> [mod.txt line] ...: a test mod; its DLL is named after the folder without a leading _
    f=$1; shift
    mkdir -p "mods/$f/hsml"; cp bin/depmod.$X "mods/$f/hsml/${f#_}.$X"
    [ $# -gt 0 ] && printf '%s\n' "$@" > "mods/$f/mod.txt"
    return 0
}
cp bin/$CORE hsml/$CORE; cp bin/stubui.$X hsml/$UI

# ---- run 1 ----
# T11
mod needs-missing "name = Needs Missing" "depends = no-such-mod"
mod needs-hsml9 "requires = hsml 9.0"
mod b "depends = z-later"
mod z-later "name = Z Later" "version = 1.0"
mod plain                                                   # no mod.txt: as in 2.0
# versions: 2.10 against 2.9, too old, can't be read
mod ver-new "version = 2.10"
mod ver-ok "depends = ver-new 2.9"
mod ver-old "depends = ver-new 2.11"
mod req-ok "requires = hsml 2.9"
mod req-new "requires = hsml 2.11"
mod ver-bad "version = abc"
mod needs-bad "depends = ver-bad 1.0"
mod "Space Mod" "version = 1.0"
mod needs-space "depends = space mod 1.0"                   # an id with a space (the default: the folder name), any case
mod case-dep "depends = Z-LATER"
# optional
mod a-opt "optional = z-opt"
mod z-opt
mod a-opt2 "optional = not-there"
mod opt-skipped "optional = needs-missing"
mod opt-self "optional = opt-self"                          # on itself: nothing (not a cycle)
# conflicts
mod c-states "conflicts = c-other"
mod c-other
mod c-off "conflicts = off-dep"                             # a mod that is off is no conflict
# cycles
mod cyc2-a "depends = cyc2-b"
mod cyc2-b "depends = cyc2-a"
mod cyc3-a "depends = cyc3-b"
mod cyc3-b "depends = cyc3-c"
mod cyc3-c "depends = cyc3-a"
# what a dependency's failure does to its dependents
mod dep-of-skipped "depends = needs-hsml9"
mod init-zero; : > mods/init-zero/fail                      # its HsmlInit returns 0
mod dep-of-zero "depends = init-zero"
mkdir -p mods/bad-dll/hsml; echo "not a DLL" > mods/bad-dll/hsml/bad-dll.$X
mod dep-of-bad "depends = bad-dll"
# ids
mod dup-1 "id = dup"
mod dup-2 "id = dup"
mod _off-dep
mod needs-off "depends = off-dep"
mod many "depends = zz-m1" "depends = zz-m2" "depends = zz-m3" "depends = zz-m4" "depends = zz-m5" "depends = zz-m6" "depends = zz-m7" "depends = zz-m8"
for i in 1 2 3 4 5 6 7 8; do mod zz-m$i; done
mod malformed "requires = 9.0" "id =" "depends ="
host
echo "-- run 1: T11"
skipped needs-missing "needs no-such-mod, which is not installed"
skipped needs-hsml9 "needs HSML 9.0 or newer; this is 2.10.0"
before z-later b
loaded b; loaded z-later; loaded plain
has "plain${B}hsml${B}plain.$X: init" "plain (no mod.txt): init line as before"
has "[stub-ui] needs-missing: state 2 (HsmlUiModStatus): needs no-such-mod, which is not installed" "the menu gets needs-missing's reason"
has "[stub-ui] needs-hsml9: state 2 (HsmlUiModStatus): needs HSML 9.0 or newer; this is 2.10.0" "the menu gets needs-hsml9's reason"
has "[stub-ui] b: state 1 (HsmlUiModStatus)" "the menu gets b as running"
echo "-- run 1: versions"
loaded ver-ok; before ver-new ver-ok
skipped ver-old "needs ver-new 2.11 or newer; the installed one is 2.10"
loaded req-ok
skipped req-new "needs HSML 2.11 or newer; this is 2.10.0"
loaded ver-bad
skipped needs-bad "needs ver-bad 1.0 or newer; its version \"abc\" can't be read (counted as 0)"
has "Space Mod${B}hsml${B}Space Mod.$X: loaded" "Space Mod loads"
loaded needs-space; loaded case-dep; before z-later case-dep
echo "-- run 1: optional, conflicts"
before z-opt a-opt; loaded a-opt; loaded a-opt2; loaded opt-skipped; loaded opt-self
skipped c-states "conflicts with c-other (mods${B}c-other); remove or switch off one of the two"
loaded c-other; loaded c-off
echo "-- run 1: cycles"
skipped cyc2-a "is in a dependency cycle: cyc2-a -> cyc2-b -> cyc2-a (each needs the next to load first, so none can)"
skipped cyc2-b "is in a dependency cycle: cyc2-b -> cyc2-a -> cyc2-b"
skipped cyc3-a "is in a dependency cycle: cyc3-a -> cyc3-b -> cyc3-c -> cyc3-a"
skipped cyc3-b "is in a dependency cycle: cyc3-b -> cyc3-c -> cyc3-a -> cyc3-b"
skipped cyc3-c "is in a dependency cycle: cyc3-c -> cyc3-a -> cyc3-b -> cyc3-c"
echo "-- run 1: dependents of a mod that did not load"
skipped dep-of-skipped "needs needs-hsml9, which did not load: needs HSML 9.0 or newer; this is 2.10.0"
has "init-zero${B}hsml${B}init-zero.$X: not installed (its HsmlInit returned 0" "init-zero's HsmlInit returns 0"
skipped dep-of-zero "needs init-zero, which did not load: init-zero.$X did not start (its HsmlInit returned 0; hsml.log has its lines)"
has "[stub-ui] init-zero: state 2 (HsmlUiModStatus): init-zero.$X did not start" "the menu gets init-zero's reason"
skipped dep-of-bad "needs bad-dll, which did not load: bad-dll.$X did not load ($BAD"
[ "$2" = linux ] && has "did not load ($(pwd -P)/mods/bad-dll/hsml/bad-dll.so: " "bad-dll: the loader's reason (dlerror: the file, then why) is in the line"
echo "-- run 1: ids, off, many, malformed lines"
loaded dup-1
skipped dup-2 "has the same id (dup) as the mod in mods${B}dup-1, which loads instead"
has "_off-dep${B}hsml${B}off-dep.$X: off (folder name starts with _)" "_off-dep is off, as before"
has "[stub-ui] _off-dep: state 0 (HsmlUiModStatus)" "the menu gets _off-dep as off"
skipped needs-off "needs off-dep, which is switched off"
loaded many; before zz-m1 many; before zz-m8 many
has "warning [hsml] malformed${B}mod.txt line 1: requires = 9.0: not \"hsml <version>\"; the line is ignored" "a malformed requires line: a warning"
has "warning [hsml] malformed${B}mod.txt line 2: id = : an empty id; the line is ignored" "an empty id: a warning"
has "warning [hsml] malformed${B}mod.txt line 3: depends = : no id; the line is ignored" "an empty depends: a warning"
loaded malformed
has "info    [hsml] load order (dependencies first): " "the load order is logged when dependencies change it"
has "mod(s) loaded, 16 skipped, some failed (see above)" "the summary line counts the 16 skipped"
n=$(grep -c ": not loaded: " hsml.log); [ "$n" = 16 ] && ok "one line per skipped mod (16)" || no "one line per skipped mod: $n lines, not 16"
grep -F ": not loaded: " hsml.log | sed 's/^/     /'

# ---- run 2: a menu from before 2.1 ----
cp bin/stubui-old.$X hsml/$UI
host
echo "-- run 2: a menu without HsmlUiModStatus"
has "[stub-ui] needs-missing: state 2 (HsmlUiMod)" "an older menu still gets the state (no reason)"
has "[stub-ui] plain: state 1 (HsmlUiMod)" "... and the mods that load"

# ---- run 3: mods without the new keys, against the core of Phase 3 ----
echo "-- run 3: mods without the new keys, as before mod.txt was read"
rm -rf mods hsml/$UI
mod plain
mod "Released Like" "name = Released Like" "version = 0.10.2" "author = someone" "about = Like the released mods' mod.txt" "link = Source | https://example.com" "license = MIT"
mod _off-one "name = Off One"
mod Zed
mod init-zero; : > mods/init-zero/fail
mkdir -p mods/bad-dll/hsml; echo "not a DLL" > mods/bad-dll/hsml/bad-dll.$X
mod twin; mkdir -p mods/twin/hookshot; cp bin/depmod.$X mods/twin/hookshot/twin.$X; cp bin/depmod.$X mods/twin/hookshot/extra.$X
norm() { sed -E 's/^[0-9:.]+ //; s/thread [0-9]+/thread N/; /\[hsml\] HSML [0-9]/d' "$1"; }
host; norm hsml.log > new.txt
hasnt "load order" "no load order line without dependencies"
if [ -f bin/hsml-ref.dll ] && [ "$2" != linux ]; then
    cp bin/hsml-ref.dll hsml/hsml.dll
    host; norm hsml.log > ref.txt
    if diff ref.txt new.txt > diff.txt; then ok "hsml.log is the same as with the Phase 3 core ($(wc -l < new.txt) lines)"
    else no "hsml.log differs from the Phase 3 core's:"; cat diff.txt; fi
elif [ "$2" = linux ]; then
    has "twin${B}hookshot${B}twin.$X: skipped (already loaded from hsml${B})" "run 3: a twin in hookshot/ loads once (from hsml/)"
    has "twin${B}hookshot${B}extra.$X: loaded" "run 3: hookshot/ (the 1.0 layout) is still read"
    has "_off-one${B}hsml${B}off-one.$X: off (folder name starts with _)" "run 3: a mod switched off"
    echo "skip the comparison with the Phase 3 core (Windows only)"
else echo "skip the comparison with the Phase 3 core (not built: no git here)"; fi
[ $fail -eq 0 ] && echo "test-deps: ok" || echo "test-deps: FAILED"
exit $fail
