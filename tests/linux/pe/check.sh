#!/bin/sh
# sh build.sh linux test-pe: the .dll mods of a Linux core. Runs the stand-in port (tests/linux/standin.c, in
# <folder>/bin) with stage 0 and the real core, in mod folders made here from one test .so (tests/deps/depmod.cpp),
# placeholder .dll files (text: not a PE file) and, when build.sh found a mingw ucrt g++, real test DLLs
# (tests/linux/pe/testdll.cpp, in <folder>/dll).
# Cases: the per-folder choice (a .dll only where a folder holds no .so, hsml/ and hookshot/ together, .dll and .DLL),
# the refusal lines (hsml.log and the menu's text), the HSML_LINUX_DLL switch (0 = off, empty or 1 = on, one line only),
# and with the test DLLs: a DLL that loads, relocates and logs through the bridge; imports refused by name or ordinal
# before its DllMain runs (a marker file DllMain would write is absent); a TLS directory; malformed headers; and a null
# dereference in HsmlInit that the crash line names as <dll>+0x<offset>.
cd "$1" || exit 1
fail=0
PY3=; command -v python3 > /dev/null 2>&1 && PY3=1   # (the cases built by byte edits need it)
ok() { echo "ok   $1"; }
no() { echo "FAIL $1"; fail=1; }
has() { if grep -qF -- "$1" hsml.log; then ok "$2"; else no "$2 (no \"$1\" in hsml.log)"; fi; }
hasnt() { if grep -qF -- "$1" hsml.log; then no "$2 (\"$1\" in hsml.log)"; else ok "$2"; fi; }
count() {   # count <text> <n> <what>: the text is in hsml.log exactly n times
    n=$(grep -cF -- "$1" hsml.log)
    if [ "$n" = "$2" ]; then ok "$3"; else no "$3 ($n lines with \"$1\", not $2)"; fi
}
host() { LD_PRELOAD=./hsml/libhsml_preload.so timeout 60 ./bin/standin > /dev/null; }   # (relative: LD_PRELOAD splits at spaces)
hostout() { LD_PRELOAD=./hsml/libhsml_preload.so timeout 60 ./bin/standin > standin.out; }   # (the same, keeping what the stand-in printed)
said() { if grep -qF -- "$1" standin.out; then ok "$2"; else no "$2 (no \"$1\" in the stand-in's output: $(grep 'main:' standin.out | tr '\n' ' '))"; fi; }
mod() {   # mod <folder> <file> ...: files are bin/depmod.so (a .so) or a placeholder (a .dll), in hsml/ or hookshot/
    f=$1; shift
    for p in "$@"; do
        mkdir -p "mods/$f/${p%/*}"
        case "$p" in *.so) cp bin/depmod.so "mods/$f/$p" ;; *) echo "placeholder, not a PE file" > "mods/$f/$p" ;; esac
    done
}
dll() { mkdir -p "mods/$1/hsml"; cp "dll/$2" "mods/$1/hsml/$3"; }   # dll <folder> <built dll> <name in the folder>
poke() { printf "$3" | dd of="$1" bs=1 seek="$2" conv=notrunc 2> /dev/null; }   # poke <file> <offset> <printf bytes>
lfanew() { od -An -tu4 -j60 -N4 "$1" | tr -d ' '; }
gone() { if [ -e "$1" ]; then no "$2 ($1 exists)"; else ok "$2"; fi; }
here() { if [ -e "$1" ]; then ok "$2"; else no "$2 ($1 is missing)"; fi; }
sehlines() { grep -a -F '[seh] ' hsml.log | sed 's/^.*\[seh\] //' | tr '\n' '/'; }
thost() { LD_PRELOAD=./hsml/libhsml_preload.so timeout 30 ./bin/standin > /dev/null; }   # (the thread cases: a deadlock ends as exit 124)
cp bin/libhsml.so hsml/libhsml.so; cp bin/stubui.so hsml/libhsml-ui.so

mod a hsml/a.so hsml/a.dll                 # both in one folder: the .so only
mod b hsml/b.dll                           # a .dll only: tried, and refused
mod c hookshot/c.so hsml/c.dll             # .so in the other subfolder: still the .so only (per mod folder)
mod d hookshot/d.dll                       # a second .dll-only folder, in the 1.0 layout
mod u hsml/u.DLL                           # an upper-case extension counts as a .dll (LoadLib compares it without case)
mod _e hsml/e.dll                          # an off folder is off, whatever it holds

# ---- run 1: HSML_LINUX_DLL unset ----
host
has "a/hsml/a.so: loaded" "a: its .so loads"
hasnt "a.dll" "a: nothing about its .dll"
has "c/hookshot/c.so: loaded" "c: its .so loads (the .dll is in hsml/, the .so in hookshot/)"
hasnt "c.dll" "c: nothing about its .dll"
has "b/hsml/b.dll: loading" "b: its .dll is tried"
has "b/hsml/b.dll: load failed (file too small for a DOS header)" "b: the failure line names the file and why"
has "[stub-ui] b: state 2 (HsmlUiModStatus): b.dll did not load (file too small for a DOS header)" "b: the menu row says why"
has "d/hookshot/d.dll: load failed (file too small for a DOS header)" "d: a .dll in hookshot/ is tried too"
has "u/hsml/u.DLL: load failed (file too small for a DOS header)" "u: an upper-case .DLL is tried too"
has "_e/hsml/e.dll: off (folder name starts with _)" "_e: an off folder is off"
hasnt "loaded through the PE loader" "no .dll counted as loaded"
hasnt "fallback off" "the switch is not mentioned while it is on"
has "2 mod(s) loaded, some failed" "the count: a and c loaded, b, d and u failed"

# ---- runs 2 and 3: the switch ----
HSML_LINUX_DLL=0 host
has "a/hsml/a.so: loaded" "HSML_LINUX_DLL=0: a's .so still loads"
hasnt "b.dll" "HSML_LINUX_DLL=0: b (a .dll-only folder) is not a mod"
hasnt "u.DLL" "HSML_LINUX_DLL=0: u (.DLL) is not a mod either"
hasnt "d.dll" "HSML_LINUX_DLL=0: d is not a mod either"
count ".dll fallback off (HSML_LINUX_DLL=0)" 1 "HSML_LINUX_DLL=0: the line is there once, for three .dll-only folders"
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
rm -rf mods/b mods/d mods/u mods/_e
HSML_LINUX_DLL=0 host
hasnt "fallback off" "HSML_LINUX_DLL=0 and no .dll-only folder: no line"

# ---- the test DLLs (built by build.sh with a mingw ucrt g++; without one this part is skipped) ----
if [ ! -f dll/good.dll ]; then
    echo "not run (no x86_64-w64-mingw32 ucrt g++): the test DLL cases"
else
    rm -rf mods; mod a hsml/a.so
    rm -f marker-*
    dll g good.dll g.dll                       # loads, relocates, logs through the bridge
    dll up good.dll x.DLL                      # the same under an upper-case extension
    dll f fake.dll f.dll                       # imports KERNEL32.dll!CreateWindowExW
    dll o ord.dll o.dll                        # imports KERNEL32.dll by ordinal 77
    cp dll/bad.dll t.dll; cp dll/bad.dll m1.dll; cp dll/bad.dll m2.dll; cp dll/bad.dll m3.dll; cp dll/bad.dll m4.dll; cp dll/bad.dll m5.dll
    L=$(lfanew dll/bad.dll); O=$((L + 24))
    poke t.dll $((O + 112 + 9 * 8)) '\000\020\000\000\050\000\000\000'   # data directory 9 (TLS): RVA 0x1000, size 0x28 (points at code: its fields read as garbage)
    head -c 40 dll/bad.dll > m1.dll                                           # cut inside the DOS header
    poke m2.dll 0 'X'                                                         # no MZ
    poke m3.dll 60 '\377\377\377\177'                                       # e_lfanew far outside the file
    poke m4.dll $((L + 4)) '\114\001'                                         # machine 0x14c (i386)
    poke m5.dll $((O + 56)) '\377\377\377\377'                              # SizeOfImage 4 GB
    for n in t m1 m2 m3 m4 m5; do dll $n bad.dll $n.dll; cp $n.dll mods/$n/hsml/$n.dll; done
    rm -f t.dll m1.dll m2.dll m3.dll m4.dll m5.dll
    host
    has "g/hsml/g.dll: loaded through the PE loader" "g: hsml.log says the PE loader loaded it"
    has "[alpha] relocated pointer reads 42, points at its own variable, string reads \"relocated string\"" "g: a relocated pointer and string read back right"
    has "moved from its preferred base 10000000" "g: the image sits elsewhere than its preferred base, and was relocated"
    has "[alpha] last error through KERNEL32: 1234" "g: SetLastError and GetLastError through the shims"
    hasnt "not available yet" "g: every API function is bridged now"
    has "[alpha] api version 4, HostOf returns 0, modDir ends ds/g" "g: HsmlApi v4, HostOf of an address the port has no function at is 0"
    has "g/hsml/g.dll: loaded" "g: HsmlInit returned 1"
    here marker-good "g: DllMain ran (process attach)"
    has "up/hsml/x.DLL: loaded through the PE loader" "up: an upper-case .DLL loads"
    has "f/hsml/f.dll: load failed (import KERNEL32.dll!CreateWindowExW is not supported)" "f: refused by DLL and name"
    has "[stub-ui] f: state 2 (HsmlUiModStatus): f.dll did not load (import KERNEL32.dll!CreateWindowExW is not supported)" "f: the menu row names the import"
    has "o/hsml/o.dll: load failed (import KERNEL32.dll!#77 is not supported)" "o: refused by DLL and ordinal"
    has "t/hsml/t.dll: load failed (TLS data outside the image)" "t: a TLS directory that points at code is read and refused"
    has "m1/hsml/m1.dll: load failed (file too small for a DOS header)" "m1: truncated file"
    has "m2/hsml/m2.dll: load failed (missing MZ signature)" "m2: no MZ"
    has "m3/hsml/m3.dll: load failed (e_lfanew outside the file)" "m3: e_lfanew outside the file"
    has "m4/hsml/m4.dll: load failed (not an x86-64 PE (machine type))" "m4: wrong machine"
    has "m5/hsml/m5.dll: load failed (SizeOfImage over the 64 MB cap)" "m5: SizeOfImage over the cap"
    has "3 mod(s) loaded, some failed" "the count: a, g and up loaded"
    count "loaded through the PE loader" 2 "only g and up were loaded through the PE loader"
    gone marker-fake "f: its DllMain never ran (marker absent)"
    gone marker-ord "o: its DllMain never ran (marker absent)"
    gone marker-bad "t, m1-m5: no DllMain ran"
    # a .so and a .dll in one folder: the .so only (the .dll here is a real, loadable DLL)
    rm -rf mods marker-*; mod s hsml/s.so; dll s good.dll s.dll
    host
    has "s/hsml/s.so: loaded" "s: its .so loads"
    hasnt "s.dll" "s: nothing about its .dll"
    gone marker-good "s: the .dll did not run"
    HSML_LINUX_DLL=0 host
    hasnt "loaded through the PE loader" "HSML_LINUX_DLL=0: no PE loader line"
    # a crash in HsmlInit is named by DLL file and offset
    rm -rf mods marker-*; dll n null.dll n.dll
    ( host ) 2> /dev/null || true   # (the guard logs, then the process dies of the signal)
    has "n/hsml/n.dll: CRASH in HsmlInit: signal 11 (segmentation fault, address 0) at " "n: the crash line names the signal"
    if grep -qE "n/hsml/n.dll: CRASH in HsmlInit: .* = n.dll\+0x[0-9a-f]+, thread" hsml.log; then ok "n: ... and the DLL file with an offset inside it"; else no "n: no \"= n.dll+0x<offset>\" in the crash line"; fi
    here marker-null "n: DllMain ran before HsmlInit"
    # a crash in DllMain is named by DLL file and offset, refuses the DLL, and the process goes on (zz loads after it)
    rm -rf mods marker-*; dll dc dmcrash.dll dc.dll; dll zz good.dll zz.dll
    host
    has "dc/hsml/dc.dll: load failed (DllMain crashed: signal 11 (segmentation fault, address 0) at dc.dll+0x" "dc: the log names the DllMain crash, the signal and the DLL"
    if grep -qE "dc/hsml/dc.dll: load failed \(DllMain crashed: .* at dc.dll\+0x[0-9a-f]+\)" hsml.log; then ok "dc: ... with an offset inside the DLL"; else no "dc: no \"at dc.dll+0x<offset>\" in the DllMain crash line"; fi
    if grep -qE "\[stub-ui\] dc: state 2 \(HsmlUiModStatus\): dc.dll did not load \(DllMain crashed at dc.dll\+0x[0-9a-f]+\)" hsml.log; then ok "dc: the menu row says so"; else no "dc: the menu row does not name the DllMain crash"; fi
    here marker-dmcrash "dc: DllMain ran (the marker is written before the fault)"
    has "zz/hsml/zz.dll: loaded through the PE loader" "dc: the process went on, zz loaded after it"
    hasnt "CRASH in" "dc: refused, not a crash of the process"
    # DllMain returning FALSE refuses the load, with its own message; a DLL with no HsmlInit is unloaded (not a mod)
    rm -rf mods marker-*; dll df dmfalse.dll df.dll; dll ni noinit.dll ni.dll
    host
    has "df/hsml/df.dll: load failed (DllMain returned FALSE)" "df: DllMain returning FALSE refuses the load"
    has "[stub-ui] df: state 2 (HsmlUiModStatus): df.dll did not load (DllMain returned FALSE)" "df: the menu row says so"
    here marker-dmfalse "df: DllMain ran"
    has "ni/hsml/ni.dll: no HsmlInit export: not a HSML mod (unloaded)" "ni: a DLL with no HsmlInit is not a mod"
    hasnt "ni/hsml/ni.dll: init" "ni: no init"
    here marker-noinit "ni: DllMain ran (it was loaded)"
    # ... and its handle never goes to dlclose (the spy preload records every dlclose of the process; a mutation of
    # FreeLib that closed a PE handle there would show up in it, glibc itself shrugs it off)
    rm -rf marker-* dlclose-calls; LD_PRELOAD=./hsml/libhsml_preload.so:./bin/dlclosespy.so ./bin/standin > /dev/null
    has "ni/hsml/ni.dll: no HsmlInit export: not a HSML mod (unloaded)" "ni: (again, under the spy) not a mod"
    gone dlclose-calls "ni: FreeLib did not dlclose the PE handle"
    # a DllMain crash in a DLL whose file name has " at " in it: module and offset are separate fields, never re-parsed
    rm -rf mods marker-*; mkdir -p "mods/xa/hsml"; cp dll/dmcrash.dll "mods/xa/hsml/x at y.dll"
    host
    if grep -qE "xa/hsml/x at y.dll: load failed \(DllMain crashed: signal 11 \(segmentation fault, address 0\) at x at y.dll\+0x[0-9a-f]+\)" hsml.log; then ok "xa: the log names module x at y.dll and its offset"; else no "xa: the log line garbles the module name"; fi
    if grep -qE "\[stub-ui\] xa: state 2 \(HsmlUiModStatus\): x at y.dll did not load \(DllMain crashed at x at y.dll\+0x[0-9a-f]+\)" hsml.log; then ok "xa: the menu row names it right"; else no "xa: the menu row garbles the module name"; fi
    # the thunk pool cannot be made (memfd_create fails): its own message, not "full"
    rm -rf mods marker-*; dll nm good.dll nm.dll
    HSML_TEST_NO_MEMFD=1 LD_PRELOAD=./hsml/libhsml_preload.so:./bin/dlclosespy.so ./bin/standin > /dev/null
    has "nm/hsml/nm.dll: load failed (call bridges unavailable (could not map the thunk pool: Too many open files))" "nm: a pool that cannot be made says so"
    hasnt "the thunk pool is full" "nm: ... and not that it is full"
    gone marker-good "nm: no code of it ran"
    # ---- the API bridged (loader/linux/pe/pe.cpp): a DLL hooks what a .so hooks, the two chain in load order ----
    # (the stand-in prints what its functions return: f_80001000 is 50 unhooked, a-chain adds 100, a b-chain .so 1000,
    # hookdll 20000; f_80001200 is 1432 unhooked, hookdll adds 5 and returns 0 if it was not given its four arguments)
    rm -rf mods marker-* standin.out; mkdir -p mods/a-chain/hsml mods/b-dll/hsml
    cp bin/startmod.so mods/a-chain/hsml/a-chain.so; dll b-dll hookdll.dll b.dll
    hostout
    has "[hookdll] hook f_80001200 at " "hook: the DLL's hook of a function nobody hooked goes in through Hook"
    has "[hookdll] hook f_80001000: chained (in front of a-chain)" "hook: the DLL chains in front of the .so mod (load order: a-chain, then b-dll)"
    said "f_80001000 returned 20150 " "hook: both detours ran, the .so's (+100) behind the DLL's (+20000)"
    said "f_80001200 returned 1437 " "hook: the DLL's detour got its four arguments and the context, passed them on, and its result came back"
    has "[hookdll] both hooks went in" "hook: Hook returned a trampoline both times (the DLL called it)"
    has "b-dll/hsml/b.dll: loaded" "hook: HsmlInit returned 1"
    # two DLLs on the same function: the second chains in front of the first, both trampolines are Windows-callable
    rm -rf mods marker-* standin.out; mkdir -p mods/b-dll/hsml
    dll a-dll hookdll.dll a.dll; dll b-dll hookdll.dll b.dll
    hostout
    has "[hookdll] hook f_80001000: chained (in front of hookdll)" "hook: a DLL chains in front of an earlier DLL"
    said "f_80001000 returned 40050 " "hook: two DLL detours (+20000 each) ran, one behind the other"
    said "f_80001200 returned 1442 " "hook: two DLL detours (+5 each) ran, each got its four arguments"
    # one DLL, the same function twice: the core chains the second in front of the first (+300 in front of +20000)
    rm -rf mods marker-* standin.out
    dll a-twice hooktwice.dll a.dll
    hostout
    has "[hookdll] hook f_80001000: chained (in front of hookdll)" "hook: one DLL hooking the same function twice chains the second in front of the first"
    said "f_80001000 returned 20350 " "hook: both detours of the one DLL ran (50 + 20000 + 300)"
    # the other order: the DLL first, the .so chains in front of it
    rm -rf mods marker-* standin.out; mkdir -p mods/b-chain/hsml
    cp bin/startmod.so mods/b-chain/hsml/b-chain.so; dll a-dll hookdll.dll a.dll
    hostout
    has "[b-chain] hook f_80001000: chained (in front of hookdll)" "hook: a .so loading after the DLL chains in front of the DLL"
    said "f_80001000 returned 21050 " "hook: both detours ran in the other order too (+1000 and +20000 over 50)"
    # a DLL whose HsmlInit returns 0 has its hooks taken out, as a .so's are
    rm -rf mods marker-* standin.out; mkdir -p mods/a-chain/hsml
    cp bin/startmod.so mods/a-chain/hsml/a-chain.so; dll b-dll hookfail.dll b.dll
    hostout
    has "[hookdll] hook f_80001000: chained (in front of a-chain)" "hookfail: it chained first"
    has "[hookdll] hook f_80001000 taken out: calls go to a-chain again" "hookfail: HsmlInit returned 0, the hook is taken out"
    said "f_80001000 returned 150 " "hookfail: the call goes to a-chain's detour only (50 + 100)"
    said "f_80001200 returned 1432 " "hookfail: the second hook is out too (1432, as unhooked)"
    # the rest of the API, one DLL
    rm -rf mods marker-* standin.out; dll c-api apidll.dll c.dll
    hostout
    has "[apidll] api version 4, ok; size " "api: version 4"
    has ", the core's own" "api: size is the core's own sizeof(HsmlApi)"
    has "[apidll] HostOf(f_80001100)(ctx) = 12; HostOf(f_80001000) is a thunk, not the raw address; HostOf(no such function) 0" "HostOf: a guest function's host address is callable from the DLL (ctx[0] 5 + 7 = 12), not the raw address; 0 for an unknown one"
    has "[apidll] HostSym(a64_lookup)(f_80001100)(ctx) = 12; (no such guest) 0" "HostSym(a64_lookup): the function it returns is callable from the DLL (ctx[0] 5 + 7 = 12), 0 stays 0"
    has "[apidll] null detour: Hook 0, HookHost 0" "Hook, HookHost: a null detour is refused"
    said "f_80001000 returned 50 " "Hook: the refused null detour hooked nothing (50, as unhooked)"
    has "[apidll] HookHost(HostOf(f_80001100)): in" "HookHost: accepts the wrapped HostOf address (the thunk is turned back into the function)"
    said "f_80001100 returned 112 " "HookHost: the host's own call of f_80001100 went through the detour behind HostOf's address (12 + 100)"
    has "[apidll] HostSym(hos_sum8)(1..8) = 204" "HostSym: a host function with 8 arguments, called from the DLL, gets all eight right (1+4+9+...+64 = 204)"
    has "[apidll] HostSym(hos_data) reads 5a5a; HostSym(no_such_symbol) = 0" "HostSym: a data symbol is the plain address, an unknown name is 0"
    has "[apidll] HookHost(hos_scale): in" "HookHost: accepted"
    said "hos_scale returned 1235 " "HookHost: the host's own call to hos_scale went through the DLL's detour (1234 + 1)"
    has "[apidll] HookHost(hos_sum8): in" "HookHost: a host function with 8 arguments is accepted"
    has "[apidll] hos_sum8 detour got 1 2 3 4 5 6 7 8" "HookHost: the host's call (System V: 6 in registers, 2 on the stack) reaches the Windows detour with all eight arguments"
    said "hos_sum8 returned 1204 " "HookHost: the host's own call of hos_sum8 went through the detour (204 + 1000)"
    has "warning [apidll] a warning through LogLevel" "LogLevel: the warning level"
    has "error   [apidll] an error through LogLevel" "LogLevel: the error level"
    has "[apidll] MenuRegister(null) = 0, MenuIsOpen = 0, MenuTakesPad = 0" "menu: MenuRegister(NULL page) is refused with 0 and nothing crashes; IsOpen and TakesPad are the menu's own answers (stub-ui: 0)"
    # ... and with a menu that answers 1, the DLL sees 1; a refused NULL page never reaches the menu's Register, OpenPage does
    cp bin/menuui.so hsml/libhsml-ui.so
    rm -rf marker-* standin.out
    hostout
    has "[apidll] MenuRegister(null) = 0, MenuIsOpen = 1, MenuTakesPad = 1" "menu: IsOpen and TakesPad are bridged to the menu (menuui answers 1)"
    hasnt "HsmlUiRegister called" "menu: a NULL page is refused by the bridge and never forwarded"
    has "HsmlUiOpenPage called for apidll" "menu: MenuOpenPage is forwarded to the menu (slice 02)"
    cp bin/stubui.so hsml/libhsml-ui.so
    rm -f standin.out
    # ---- static TLS (loader/linux/pe/tls.cpp): tlsdll.dll has a native TLS directory (a counter that starts at 7 in the template,
    # 64 bytes of zero fill, a callback) and hooks f_80001000; with STANDIN_THREAD=1 the stand-in calls f_80001000 from a second
    # thread too (twice). tls-events is what the callback and DllMain wrote: who, the reason (1 process attach, 2 thread attach)
    # and the counter of the thread they ran on ----
    rm -rf mods marker-* standin.out tls-events; dll t-dll tlsdll.dll t.dll
    STANDIN_THREAD=1; export STANDIN_THREAD; hostout; unset STANDIN_THREAD
    has "t-dll/hsml/t.dll: loaded through the PE loader" "tls: the DLL with a TLS directory loads"
    has "t-dll/hsml/t.dll: loaded" "tls: HsmlInit returned 1 (the DLL could hook)"
    count "[tlsdll] f_80001000: counter now 8, fill 0" 2 "tls: main thread and the second thread each start from the template's 7 and see the zero fill as 0 (8 twice)"
    count "[tlsdll] f_80001000: counter now 9, fill 0" 1 "tls: the second thread's re-entry sees its own 8 go to 9, the main thread's counter is not shared"
    count "[tlsdll] f_80001000: counter now" 3 "tls: three entries into the detour in all"
    said "[exe] thread: f_80001000 returned 50, then 50" "tls: the second thread's two calls went through the chain and back"
    if [ "$(cat tls-events 2> /dev/null)" = "tls-callback reason 1 cnt 7
DllMain reason 1 cnt 7
tls-callback reason 2 cnt 7" ]; then ok "tls: process attach callback before DllMain (both see the template's 7), thread attach once for the second thread (not for the main thread, not again at its second entry)"; else no "tls: tls-events is not [callback 1, DllMain 1, callback 2]: $(tr '\n' '|' < tls-events 2> /dev/null)"; fi
    # without the second thread: no thread-attach at all
    rm -rf marker-* standin.out tls-events
    hostout
    if [ "$(cat tls-events 2> /dev/null)" = "tls-callback reason 1 cnt 7
DllMain reason 1 cnt 7" ]; then ok "tls: one thread, no thread-attach callback"; else no "tls: tls-events without a second thread: $(tr '\n' '|' < tls-events 2> /dev/null)"; fi
    # a refused load gives its slot back: 66 DLLs whose DllMain returns FALSE (more than the 64 slots), then one that loads
    rm -rf mods marker-* standin.out tls-events; i=10
    while [ $i -le 75 ]; do dll "f$i" tlsfalse.dll f.dll; i=$((i + 1)); done
    dll zz tlsdll.dll zz.dll
    hostout
    count "load failed (DllMain returned FALSE)" 66 "tls: 66 DLLs refused by DllMain, each after its TLS slot was taken"
    hasnt "no free TLS slot" "tls: every refused load gave its slot back"
    has "zz/hsml/zz.dll: loaded through the PE loader" "tls: a DLL after them still gets a slot"
    # a DLL the core turns down after DllMain (no HsmlInit export; HsmlInit returning 0) gives its TLS slot back: no thread-attach
    # callback of it on the second thread, and the next TLS DLL gets the same slot
    for v in tlsnoinit tlsinit0; do
        rm -rf mods marker-* standin.out tls-events; dll v $v.dll v.dll; dll w hookdll.dll w.dll   # (hookdll's hooks make the second thread enter DLL code: where a live slot would run its callback)
        STANDIN_THREAD=1; export STANDIN_THREAD; hostout; unset STANDIN_THREAD
        if [ "$v" = tlsnoinit ]; then has "v/hsml/v.dll: no HsmlInit export: not a HSML mod (unloaded)" "$v: the core unloads it"; else has "v/hsml/v.dll: not installed (its HsmlInit returned 0" "$v: the core turns it down"; fi
        said "[exe] thread: f_80001000 returned 20050, then 20050" "$v: the second thread ran through the other DLL's detour"
        if [ "$(cat tls-events 2> /dev/null)" = "tls-callback reason 1 cnt 7
DllMain reason 1 cnt 7" ]; then ok "$v: no thread-attach callback ran on the second thread after the core turned it down"; else no "$v: tls-events is not [callback 1, DllMain 1]: $(tr '\n' '|' < tls-events 2> /dev/null)"; fi
        rm -rf mods marker-* standin.out tls-events
        dll f10 $v.dll f.dll; dll zz tlsdll.dll zz.dll
        hostout
        has "zz/hsml/zz.dll: loaded" "$v: a good TLS DLL after it loads"
        has "[tlsdll] tls index 0" "$v: ... and gets slot 0, the one the turned-down DLL had (the slot was given back)"
    done
    # a crash inside a process-attach TLS callback is the DLL's refusal, like one in DllMain; the next mod loads and runs
    rm -rf mods marker-* standin.out tls-events; dll tc tlscrash.dll tc.dll; dll zz tlsdll.dll zz.dll
    hostout
    has "tc/hsml/tc.dll: load failed (DllMain crashed: signal 11 (segmentation fault, address 0) at tc.dll+0x" "tls: a crash in a TLS callback refuses the DLL and names it"
    hasnt "CRASH in" "tls: ... the process goes on"
    has "zz/hsml/zz.dll: loaded through the PE loader" "tls: the next mod loads after the crash"
    gone marker-tlscrash "tls: the callback runs before DllMain (the marker DllMain writes is absent)"
    said "f_80001000 returned 50 " "tls: the stand-in ran on"
    # ---- the shims: shim.dll imports a representative of each group (memory, sync, time, WriteProcessMemory, strings, onexit, bcrypt)
    # and logs what each returned; fakecrt.dll and fakebc.dll import names the table does not have ----
    rm -rf mods marker-* standin.out; dll sh shim.dll sh.dll; dll fc fakecrt.dll fc.dll; dll fb fakebc.dll fb.dll
    hostout
    has "sh/hsml/sh.dll: loaded through the PE loader" "shims: the DLL with every group's imports loads"
    has "[shimdll] sha256(abc) = ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad, status 00000000" "shims: BCryptHash SHA-256 of abc is the FIPS vector"
    has "[shimdll] sha256(empty) = e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855, status 00000000" "shims: BCryptHash SHA-256 of nothing"
    has "[shimdll] BCryptHash statuses: unknown handle c0000008, SHA-1 c00000bb, 16-byte output c000000d, HMAC secret c00000bb, null input with a length c000000d" "shims: BCryptHash refuses what it is not (Windows NTSTATUS values)"
    has "[shimdll] strncmp(3) = 0, strncmp(4) < 0: yes, strcspn = 5" "shims: strncmp and strcspn"
    has "[shimdll] onexit: init 0 (empty), register 0, ran 321, execute 0, again 0, after 3 calls" "shims: the onexit table runs last registered first, once"
    has "[shimdll] memory: VirtualAlloc ok, writable yes, VirtualProtect 1 old 4, VirtualFree 1, absurd size null error 87" "shims: memory (an absurd size is NULL with ERROR_INVALID_PARAMETER)"
    has "[shimdll] sync: SRW try while held 0, after release 1; CS re-enter 1; TLS distinct set 1 read 1234,5678 free 1" "shims: SRW lock, critical section, TLS slots"
    has "[shimdll] TLS indexes: free 1st 1, free again 0 error 87, free never allocated 0 error 87, get freed 0 error 87, set freed 0 error 87, never reused yes, fresh one frees 1" "shims: TlsFree of an index that was never allocated or is freed already is ERROR_INVALID_PARAMETER, and so are Get and Set of it; no index is handed out twice"
    has "[shimdll] mappings: 2000 create/map/close/unmap rounds, failures 0, descriptors leaked 0; view outlives its closed handle: yes, unmap 1, unmap again 0 error 487; named, while open: error 183 shared: yes, with only a view open: error 183 same; named after all closed: error 0, fresh zeroed memory: yes; 2000 distinct names: failures 0, descriptors leaked 0" "shims: unnamed file mappings are freed with their last handle or view (2000 rounds leak no descriptor); a view outlives its closed handle; a named mapping is shared while a handle or view is open and is gone, name included, with the last of them (2000 distinct names leak no descriptor)"
    has "[shimdll] mapping cap: created 512 then error 8, closed 512, then one more ok; views of it: mapped 1022 then error 8, unmapped 1022, then one more ok" "shims: file mappings count against the same cap of 1024 as handles and streams (a mapping holds two slots, a view one): the next one fails with ERROR_NOT_ENOUGH_MEMORY 8, closing or unmapping gives the slots back"
    # the named mappings are POSIX shared memory: no name is left behind in /dev/shm by the 2000 rounds and the 2000 distinct names
    left=$(ls /dev/shm 2>/dev/null | grep -E '^hsml-(test|uniq)-' | head -3 | tr '\n' ' ')
    if [ -z "$left" ]; then ok "shims: named mappings leave nothing in /dev/shm"; else no "shims: named mappings left $left in /dev/shm"; fi
    has "[shimdll] printf: legacy exact fit returns 5, no NUL written; legacy truncation -1, count characters and no NUL, standard 5 [abcd], neither bit -2 [abc]; no buffer, count 0: 5 5 5; buffer, count 0: -1 0 5 -1, untouched; caps 4096 4096 4096 4096 4096; out of memory returns -1; vfprintf out of memory returns -1" "shims: _vsnprintf (bit 0) of exactly count characters returns count and writes no NUL, cut output is count characters and -1, no buffer and count 0 gives the length needed, the neither-bit mode ends in a NUL and -2; width and precision (also from * and past int) are capped at 4096; running out of memory is -1, not an exception through the thunk (also through a stream: __stdio_common_vfprintf)"
    has "[shimdll] time: Sleep(50) moved GetTickCount64 by 50..1999 ms: yes" "shims: Sleep and GetTickCount64"
    has "[shimdll] WriteProcessMemory: own data 1 wrote 3 now ZZZAAAAA; read-only page 1 wrote 2 now QQ; other process 0 error 6 wrote 0; unmapped 0 error 998 wrote 0; zero bytes 1" "shims: WriteProcessMemory goes into our own memory only (another process handle: ERROR_INVALID_HANDLE; unmapped: ERROR_NOACCESS)"
    FSZ=$(nm -S bin/standin | awk '$4 == "f_80001000" { print $2 }'); [ -n "$FSZ" ] && FSZ=$((0x$FSZ))
    if [ -n "$FSZ" ] && [ "$FSZ" -gt 0 ]; then
        has "[shimdll] RtlLookupFunctionEntry(f_80001000): found yes, ImageBase + Begin == the host address: yes, size $FSZ, UnwindData 0, middle finds it: yes, last byte finds it: yes, first byte after: another or none, data NULL: yes, DLL NULL: yes, 0 NULL: yes" "shims: RtlLookupFunctionEntry spans the function (begin = host address, end = begin + the .symtab size $FSZ), NULL for data, a DLL and 0"
    else
        no "shims: could not read f_80001000's size from nm -S bin/standin"
    fi
    has "[shimdll] RtlLookupFunctionEntry(thunk of f_80001000): NULL yes; mid-thunk NULL: yes; SysV detour thunk NULL: yes; thunk of a trampoline NULL: yes" "shims: RtlLookupFunctionEntry answers from the game's own symbols only: the thunk HostOf gives, a point in it, a detour's SysV thunk and a trampoline's thunk are NULL"
    has "fc/hsml/fc.dll: load failed (import api-ms-win-crt-stdio-l1-1-0.dll!remove is not supported)" "shims: a CRT call that is not ported is refused by name"
    has "fb/hsml/fb.dll: load failed (import bcrypt.dll!BCryptGenRandom is not supported)" "shims: an unknown bcrypt import is refused by name"
    gone marker-fakecrt "shims: the remove DLL's DllMain never ran"
    gone marker-fakebc "shims: the BCryptGenRandom DLL's DllMain never ran"
    # ---- named mappings shared between a .so and a DLL (loader/linux/pe/shims.cpp): shm1 DLL, shm2 .so, shm3 DLL, shm4 .so, shm5 .so, shm6 DLL, shm7 .so, in folder order ----
    rm -rf mods marker-* standin.out
    dll shm1 shim.dll shm1.dll; mod shm2 hsml/shm2.so; dll shm3 shim.dll shm3.dll; mod shm4 hsml/shm4.so; mod shm5 hsml/shm5.so; dll shm6 shim.dll shm6.dll; mod shm7 hsml/shm7.so
    hostout
    has "[shmdll] shm1: created Local name, error 0, marker written: yes" "shm: a DLL creates Local\\<name> (error 0) and writes a marker"
    has "[shmso] shm2: DLL's block found with its marker: yes, own block made: yes" "shm: a native .so finds the DLL's Local\\<name> with shm_open(\"/<name>\"), sees its marker, makes a block of its own"
    has "[shmdll] shm3: DLL-first block: error 183, native write-back seen: yes" "shm: the DLL sees what the .so wrote into the DLL's block (183)"
    has "[shmdll] shm3: .so-first block: error 183, marker seen: yes; asking for 8192: handle null error 5; unprefixed name: error 183" "shm: a DLL meets the .so's block through Global\\<name> (183, marker), a bigger size is ERROR_ACCESS_DENIED, Local\\, Global\\ and no prefix are one name"
    has "[shmdll] shm3: bad names: 0/123 0/123 0/123 0/123 0/123 0/123 long 0/123" "shm: names with / or \\ in them, an empty rest, . or .. and a 300-character name are ERROR_INVALID_NAME (123)"
    has "[shmso] shm4: DLL-made block gone after its last close: yes; .so-made block kept: yes; block the DLL still holds: yes; DLL's write seen: yes; refused names left nothing: yes" "shm: the DLL-made name goes with its last handle and view, the .so-made one stays, refused names create nothing"
    has "[shmso] shm5: block made with size 0: yes" "shm: a native creator makes its block (size 0)"
    has "[shmdll] shm6: block still being sized: handle 1 error 183, view yes" "shm: a block still at size 0 (its creator is between create and ftruncate) is waited for: the DLL gets 183 and the memory, not ERROR_ACCESS_DENIED"
    has "[shmso] shm7: late-sized block has its size: yes, creator's marker: yes, DLL's write seen: yes" "shm: the late-sized block is one memory for the .so thread and the DLL"
    left=$(ls /dev/shm 2>/dev/null | grep -E '^hsml-test-shm' | head -3 | tr '\n' ' ')
    if [ -z "$left" ]; then ok "shm: nothing of the run is left in /dev/shm"; else no "shm: left in /dev/shm: $left"; rm -f $(for f in $left; do echo /dev/shm/$f; done); fi
    # ---- the files (tests/linux/pe/winfs, files.cpp): filedll.dll reads, writes and lists in its own mod folder under other
    # spellings than the disk's, and every path that leaves the game and mod folders (..\\, absolute, drive, UNC, symlinks) fails
    # with a Windows error while nothing outside is read, changed or made ----
    rm -rf mods marker-* standin.out outside-dir outside-secret x bin/game.cfg /tmp/hsml-pe-test-never
    dll fl filedll.dll fl.dll
    printf 'old' > mods/fl/config.ini; printf 'game' > bin/game.cfg
    printf 'SECRET' > outside-secret; mkdir outside-dir
    ln -s ../../outside-secret mods/fl/evil.txt; ln -s ../../outside-dir mods/fl/outdir
    # (fix round 1: a FIFO, a longer file for fopen "w", files the test core swaps for symlinks, and three other mods whose folders load
    # before fl: one stays loaded, one is refused by its DllMain, one is turned down by its HsmlInit, one has no HsmlInit and is unloaded)
    mkfifo mods/fl/pipe; printf '0123456789' > mods/fl/trunc.txt
    mkdir mods/fl/sw; for k in a b c d; do printf 'SWAPME' > mods/fl/sw/swap-$k.txt; done; printf SWAPME > mods/fl/sw/swap-e.txt; mkdir mods/fl/sw/swapdir-a mods/fl/sw/swapdir-b mods/fl/sw/swapdir-c   # (swapnew-a/b are not there: the swapped open would create them)
    dll 00ld good.dll good.dll; dll 01dm dmfalse.dll dm.dll; dll 02ti tlsinit0.dll ti.dll; dll 03ni noinit.dll ni.dll
    # (fix round 2: a mod whose DLL is a symlink to a file outside its folder is not loaded; its root would have been the folder
    # above the real file, which could be anywhere; the DLL is another copy of the file calls one: it must not run at all)
    mkdir -p outdll mods/04sl/hsml; cp dll/filedll.dll outdll/sl.dll; ln -s "$PWD/outdll/sl.dll" mods/04sl/hsml/sl.dll
    for k in 00ld 01dm 02ti 03ni; do printf "secret of $k" > mods/$k/secret.cfg; done
    # (the host runs with a raised descriptor limit, so that the 1025th handle fails for our cap and not for EMFILE; stdin holds data
    # the DLL must not be able to read; timeout: a FIFO that is waited for must fail the run, not hang it; the hooks are the test core's)
    # (the limit is raised in a subshell, for this one run only)
    ( [ "$(ulimit -n)" = unlimited ] || [ "$(ulimit -n)" -ge 4096 ] || ulimit -n 4096 2> /dev/null || exit 97
      printf 'stdin-data\n' | HSML_PE_TEST_SWAP_TARGET="$PWD/outside-secret" HSML_PE_TEST_FIND_BUDGET=5 HSML_PE_TEST_CLOSE_IN_READ=1 \
          LD_PRELOAD=./hsml/libhsml_preload.so timeout 60 ./bin/standin > standin.out )
    rc=$?
    [ $rc -ne 97 ] || no "files: could not raise the descriptor limit"
    [ $rc -ne 124 ] && ok "files: the run ended by itself (no FIFO was waited for)" || no "files: the run hit the 60 s timeout"
    has "04sl/hsml/sl.dll: load failed (the DLL's real file lies outside its mod folder (a symlink): not loaded)" "files: a symlinked DLL whose file lies outside its mod folder is refused at load"
    [ "$(grep -c '\[filedll\] handles:' hsml.log)" = 1 ] && ok "files: the symlinked DLL did not run (one DLL logged the file calls, so no folder above the real file was a root)" || no "files: the file-call log lines are not from one DLL only"
    has "fl/hsml/fl.dll: loaded through the PE loader" "files: the DLL with the file calls loads"
    here marker-file "files: its DllMain ran"
    has "[filedll] read Config.INI (config.ini on disk): 3 bytes [old]; CREATE_ALWAYS through CONFIG.ini ok, read back 5 bytes [new=1]; relative Game.CFG: 4 bytes [game]" "files: Config.INI, CONFIG.ini and /config.INI are the one config.ini on disk (read, rewrite, read back), a relative path is the game folder's, game.cfg as Game.CFG"
    has "[filedll] CREATE_NEW Fresh.Cfg ok, again as fresh.cfg: refused error 80; TRUNCATE_EXISTING of it: ok error 0, then it holds 0 bytes; TRUNCATE_EXISTING of a missing file: refused error 2" "files: CREATE_NEW makes it once (a second spelling is ERROR_FILE_EXISTS 80), TRUNCATE_EXISTING empties it, a missing file is 2"
    has "[filedll] attributes: file A 0x20, file W 0x20, mod folder 0x10, hsml folder W 0x10, missing error 2, missing folder error 3" "files: GetFileAttributes: file 0x20, folders 0x10, a missing file is error 2 and a missing folder error 3"
    has "[filedll] list *.INI A: [config.ini size 5 attr 0x20] then error 18; list fresh.* W: [Fresh.Cfg size 0 attr 0x20] then error 18; list nothing* A: error 2; list in a missing folder W: error 3" "files: listing finds config.ini through *.INI (with the disk's name and size) and Fresh.Cfg through fresh.*, ends with ERROR_NO_MORE_FILES 18, no match 2, a missing folder 3"
    has "[filedll] fopen Config.INI: ok fgets [new=1] after 5 bytes, seek end tells 5; fopen /etc/passwd NULL, ..\\..\\x for writing NULL, the symlink out for reading NULL, a mode of \"zz\" NULL" "files: the CRT's fopen, fgets, _fseeki64, _ftelli64 and fclose work inside the mod folder and fopen outside it (or with a bad mode) is NULL"
    for h in dotdot "game folder's parent" absolute drive device unc "symlink file" "symlink folder" "through symlink" tmp "dotdot beyond root"; do
        has "[filedll] $h: read error 5/error 5, create error 5/error 5, truncate error 5/error 5, attributes error 5/error 5" "files: $h: read, create, truncate and attributes all fail with ERROR_ACCESS_DENIED 5, in the A and the W form"
    done
    has "[filedll] name: read error 123/error 123, create error 123/error 123, truncate error 123/error 123, attributes error 123/error 123" "files: a name with a colon in it is ERROR_INVALID_NAME 123 (an alternate data stream is not served)"
    has "[filedll] list outside: symlink folder error 5, /etc W error 5, drive A error 5, dotdot W error 5" "files: listing a symlinked folder, /etc, a drive and ..\\.. fails with 5"
    has "[filedll] GetModuleHandleW(NULL): MZ yes, e_lfanew 0x80, PE signature yes, TimeDateStamp 0, sections 0, not this DLL: yes, PEB ImageBaseAddress is it: yes" "files: GetModuleHandleW(NULL) is the read-only stand-in header (MZ, e_lfanew, PE signature, no real build's stamp), not the DLL's own image, and the PEB's ImageBaseAddress is the same"
    has "pe: CreateFileA refused \"" "files: a refusal is said in hsml.log"
    has "[filedll] FIFO: read error 5/error 5, write error 5/error 5, fopen r NULL, fopen w NULL" "files: a FIFO is refused at once (opened without waiting, then found not to be a regular file), by CreateFileA, CreateFileW and fopen"
    has "[filedll] find handle: CloseHandle 0 error 6, FindClose after it 1, FindClose again 0 error 6" "files: CloseHandle on a Find handle fails with ERROR_INVALID_HANDLE and leaves it, FindClose closes it"
    has "[filedll] handles: opened 1024 then error 4, closed 1024, then one more ok" "files: 1024 handles open at once, the 1025th fails with ERROR_TOO_MANY_OPEN_FILES, all close, and one opens again"
    has "[filedll] list symlinks: [evil.txt size 0 attr 0x400] then error 18; [outdir size 0 attr 0x400] then error 18" "files: a symlink in a listing is the link (attribute 0x400, size 0), not its target"
    has "[filedll] unloaded mod folder: read error 5/error 5, create error 5/error 5, truncate error 5/error 5, attributes error 5/error 5" "files: the folder of a mod whose HsmlInit returned 0 is no root after it is unloaded"
    has "[filedll] unloaded no-HsmlInit mod folder: read error 5/error 5, create error 5/error 5, truncate error 5/error 5, attributes error 5/error 5" "files: the folder of a DLL with no HsmlInit (the core unloads it) is no root"
    has "[filedll] refused mod folder: read error 5/error 5, create error 5/error 5, truncate error 5/error 5, attributes error 5/error 5" "files: the folder of a mod whose DllMain returned FALSE is no root"
    has "[filedll] loaded mod folder: read 14 bytes [secret of 00ld]" "files: the folder of a mod that stays loaded is a root (the control of the two lines above)"
    has "[filedll] std streams: fgets(stdin) NULL, fread(stdin) 0, fgets(stdout) NULL, fclose(stdout) -1, fclose(stdin) -1" "files: fgets and fread refuse the host's stdin, stdout and stderr as fclose does (fclose(stdout) is -1)"
    grep -q 'main:' standin.out && ok "files: the host's stdout still works after the DLL's fclose(stdout)" || no "files: the stand-in printed nothing after fclose(stdout)"
    has "[filedll] foreign stream: fclose 0, again -1, fread 0, fgets NULL, seek -1, tell -1, printf -1, fclose of a stack buffer -1" "files: a FILE* the shims did not hand out (already closed, or never opened) is refused by fclose, fread, fgets, _fseeki64, _ftelli64 and the printf family: no double free, no use after free"
    has "[filedll] lone surrogate: read refused error 123, attributes refused error 123" "files: a name with a lone surrogate is ERROR_INVALID_NAME 123"
    has "[filedll] fopen w over 10 bytes: ok, fclose 0, then it holds 0 bytes" "files: fopen \"w\" over a longer file leaves it empty"
    has "[filedll] write own folder: CREATE_NEW ok, create ok/ok, OPEN_ALWAYS read ok, truncate ok, write open ok, fopen w ok, a ok, r+ ok, w over the old one ok" "files: a DLL writes in its own mod folder (CREATE_ALWAYS, CREATE_NEW, OPEN_ALWAYS, TRUNCATE_EXISTING, a write open, fopen w, a and r+)"
    has "[filedll] write game folder: CREATE_NEW error 5, create error 5/error 5, OPEN_ALWAYS read error 5, truncate error 5, write open error 5, fopen w NULL, a NULL, r+ NULL, w over the old one NULL" "files: a DLL cannot write in the game folder (every creating, truncating or writing open is ERROR_ACCESS_DENIED 5, fopen w, a and r+ are NULL)"
    has "[filedll] write other mod: CREATE_NEW error 5, create error 5/error 5, OPEN_ALWAYS read error 5, truncate error 5, write open error 5, fopen w NULL, a NULL, r+ NULL, w over the old one NULL" "files: a DLL cannot write in another mod's folder either"
    has "[filedll] after the writes: Game.CFG 4 bytes [game], other mod's secret.cfg 14 bytes [secret of 00ld], attributes of both: 0x20/0x20, listing *.CFG here: [game.cfg size 4 attr 0x20] then error 18" "files: reads, attributes and listings of the game folder and of another mod's folder still work, and what the refused writes aimed at is unchanged"
    [ ! -e bin/gamew.txt ] && [ ! -e mods/00ld/w.txt ] && ok "files: the refused writes made nothing in the game folder or in the other mod's folder" || no "files: a refused write made a file ($(ls bin/gamew.txt mods/00ld/w.txt 2>&1 | tr '\n' ' '))"
    [ "$(cat bin/game.cfg)" = "game" ] && [ "$(cat mods/00ld/secret.cfg)" = "secret of 00ld" ] && ok "files: game.cfg and the other mod's secret.cfg were not truncated" || no "files: game.cfg \"$(cat bin/game.cfg)\", secret.cfg \"$(cat mods/00ld/secret.cfg)\""
    [ -f mods/fl/trunc.txt ] && [ ! -s mods/fl/trunc.txt ] && ok "files: trunc.txt is empty on disk" || no "files: trunc.txt holds $(wc -c < mods/fl/trunc.txt) bytes"
    has "[filedll] swapped after the check: read A error 5, create W error 5, fopen r NULL, fopen w NULL, create OPEN_ALWAYS error 5, fopen w new NULL" "files: a file swapped for a symlink out after the path check and before open() is refused, for reading, truncating and creating"
    has "[filedll] swapped folder and file: list A error 5, list W error 5, attributes A error 5, attributes W error 5" "files: a folder swapped for a symlink out after the path check is not listed (the listing is made from the confined descriptor), and a swapped file or folder gives no attributes"
    has "[filedll] file as folder: list A error 3, list W error 3" "files: a plain file where a folder is wanted is still ERROR_PATH_NOT_FOUND 3 (only a symlink there is 5), with and without openat2"
    [ ! -e outside-secret.created ] && ok "files: the swapped opens that create (OPEN_ALWAYS, fopen w) made nothing outside the folders" || no "files: outside-secret.created exists: a file was created outside"
    for k in a b c d new-a new-b; do [ -L mods/fl/sw/swap$( [ ${#k} = 1 ] && echo -$k || echo $k).txt ] && ok "files: swap-$k.txt was swapped for a symlink (the hook ran)" || no "files: swap-$k.txt was not swapped (the test hook did not run)"; done
    has "[filedll] streams: opened 1024 then NULL, closed 1024, then one more ok" "files: the CRT's streams count against the same cap of 1024: the next fopen is NULL, fclose gives the slots back"
    has "[filedll] find budget: 1st ok, 2nd ok, 3rd refused error 8, after FindClose of the 1st (1): ok error 0" "files: the open Find handles together may hold only so many entries (ERROR_NOT_ENOUGH_MEMORY 8); closing one frees its share"
    has "[filedll] close during ReadFile: read 1 error 0 got 5 [new=1]; read after: 0 error 6 got 0; CloseHandle after: 0 error 6" "files: CloseHandle during a ReadFile does not pull the file from under it (the read finishes), and the handle is gone after"
    [ "$(cat mods/fl/config.ini)" = "new=1" ] && ok "files: config.ini on disk holds what the DLL wrote" || no "files: config.ini on disk is \"$(cat mods/fl/config.ini)\""
    [ "$(ls mods/fl | tr '\n' ' ')" = "config.ini dbl.dat evil.txt Fresh.Cfg hsml outdir ownw.txt pipe sw trunc.txt " ] && ok "files: the mod folder holds exactly config.ini, Fresh.Cfg, ownw.txt and what was there (no Config.INI, CONFIG.ini or other spelling)" || no "files: the mod folder holds: $(ls mods/fl | tr '\n' ' ')"
    [ "$(cat outside-secret)" = "SECRET" ] && ok "files: the file a symlink points at outside was neither read into the mod nor changed (also not by the swapped opens)" || no "files: outside-secret is now \"$(cat outside-secret)\""
    [ -z "$(ls -A outside-dir)" ] && ok "files: nothing was made in the folder a symlink points at" || no "files: outside-dir holds: $(ls -A outside-dir)"
    gone x "files: ..\\..\\x and ..\\x made nothing outside the mod and game folders"
    gone /tmp/hsml-pe-test-never "files: /tmp/hsml-pe-test-never was not made"
    # ---- who may use an open stream or handle (files.cpp): the DLL in 10ow opens a CRT stream, a CreateFile handle and a Find handle and
    # tells their values; the DLL in 20us (a second mod) tries all three on its own: refused (the stream with the usual failure return, the
    # handles with ERROR_INVALID_HANDLE 6), nothing read, written, moved or closed; the owner then uses them (the host's hooked function
    # runs after both HsmlInits). The user's own objects, used from a call whose return address is in no DLL, and objects made by such a
    # call, are let through ----
    rm -rf mods marker-* standin.out
    dll 04df owndmf.dll df.dll; printf 'x' > mods/04df/own.txt; dll 05dm owndm.dll dm.dll; printf 'x' > mods/05dm/own.txt; printf 'y' > mods/05dm/f.dat; dll 10ow ownown.dll ow.dll; dll 20us ownusr.dll us.dll
    printf '0123456789' > mods/10ow/data.txt; printf 'abcdefgh' > mods/10ow/data2.txt; printf 'A' > mods/10ow/a.dat; printf 'B' > mods/10ow/b.dat
    printf 'hello' > mods/20us/own.txt; printf 'world' > mods/20us/own2.txt
    # (timeout: the DLL in 04df faults in fread inside DllMain, with files.cpp's lock held; if the lock were not released, the next
    # file call would wait for it forever)
    LD_PRELOAD=./hsml/libhsml_preload.so timeout 60 ./bin/standin > /dev/null; rc=$?
    [ $rc -ne 124 ] && ok "owners: the run ended by itself after a DllMain faulted inside a file shim" || no "owners: the run hit the 60 s timeout (files.cpp's lock left held by the fault?)"
    has "04df/hsml/df.dll: load failed (DllMain crashed: signal 11 (segmentation fault, address 8) at " "owners: a DllMain that faults inside fread (bad buffer) is refused like any DllMain crash"
    has "it had left 1 stream(s) and 0 file or Find handle(s) open: closed; a file call of it faulted with the file table locked: released" "owners: the lock the faulted fread held is released, and the stream it read is closed"
    has "[ownown] opened: stream ok, handle ok, find ok, share.txt ok, hook ok" "owners: the first mod opened a stream, a file handle and a Find handle"
    has "[ownusr] other mod's stream: fread 0, fgets NULL, seek -1, tell -1, printf -1, fclose -1" "owners: a stream another mod opened is refused by fread, fgets, _fseeki64, _ftelli64, the printf family and fclose"
    has "[ownusr] other mod's handle: ReadFile 0 error 6, WriteFile 0 error 6, CloseHandle 0 error 6" "owners: a file handle another mod opened is ERROR_INVALID_HANDLE 6 for ReadFile, WriteFile and CloseHandle"
    has "[ownusr] other mod's find handle: FindNextFile 0 error 6, FindClose 0 error 6" "owners: a Find handle another mod opened is ERROR_INVALID_HANDLE 6 for FindNextFile and FindClose"
    has "[ownown] owner later: stream tell 0 fread 4 [0123] printf 1 fclose 0; handle ReadFile 1 [abcd] WriteFile 1 CloseHandle 1; find next 1 then 0 error 18 close 1" "owners: the refused calls changed nothing (position, entries) and closed nothing: the owner's stream, handle and Find handle still work, and it can close them"
    has "[ownusr] objects of a refused DLL: CloseHandle 0 error 6, FindClose 0 error 6" "owners: what a DLL whose load was refused (DllMain FALSE) had open is closed and dropped before its image is unmapped, so the next DLL cannot inherit it"
    has "it had left 1 stream(s) and 2 file or Find handle(s) open: closed" "owners: the drop of a refused DLL's open files is said in the load-failure line of hsml.log"
    has "fclose refused" "owners: a refused fclose is said in hsml.log"
    has "FindNextFileA refused" "owners: a refused FindNextFile is said in hsml.log"
    [ "$(cat mods/10ow/data.txt)" = "Z123456789" ] && [ "$(cat mods/10ow/data2.txt)" = "abcdQfgh" ] && ok "owners: the other mod's refused writes reached neither file (only the owner's own writes did)" || no "owners: data.txt is \"$(cat mods/10ow/data.txt)\", data2.txt \"$(cat mods/10ow/data2.txt)\""
    has "[ownusr] own objects: stream fread 5 [hello] fclose 0, handle ReadFile 1 [hello] CloseHandle 1, find next 1 close 1" "owners: a mod's own stream, handle and Find handle work as before"
    has "[ownusr] unattributable caller on own objects: stream fread 5 [hello] fclose 0, handle ReadFile 1 [hello] CloseHandle 1, find next 1 close 1" "owners: a call whose return address is in no DLL is let through (the caller cannot be told)"
    has "[ownusr] objects of an unattributable caller: stream fread 5 [hello] fclose 0, handle ReadFile 1 [hello] CloseHandle 1, find next 1 close 1" "owners: what a call from no DLL opened (no owner known) is let through for a DLL"
    has "fread refused" "owners: a refused stream call is said in hsml.log"
    has "ReadFile refused" "owners: a refused handle call is said in hsml.log"
    # the test hooks are in the test core only: the plain core (bin/libhsml-ship.so, built the way the shipped one is) has none of their names
    if grep -q HSML_PE_TEST bin/libhsml.so && ! grep -q HSML_PE_TEST bin/libhsml-ship.so; then ok "files: the test hooks are in the test core and not in the plain core"; else no "files: HSML_PE_TEST names: test core $(grep -c HSML_PE_TEST bin/libhsml.so), plain core $(grep -c HSML_PE_TEST bin/libhsml-ship.so)"; fi
    ./bin/winfstest > winfstest.out; [ $? -eq 0 ] && ok "winfstest: $(tail -1 winfstest.out)" || no "winfstest: $(grep FAIL winfstest.out | head -3 | tr '\n' ' ')"
    ./bin/funcsymtest > funcsymtest.out; [ $? -eq 0 ] && ok "funcsymtest: $(tail -1 funcsymtest.out)" || no "funcsymtest: $(grep FAIL funcsymtest.out | head -3 | tr '\n' ' ')"
    # ---- a game ELF whose symbol table the shims cannot read (the core's own reader takes it, FuncSyms does not: the
    # .symtab's entry size is zeroed in a copy of the stand-in): RtlLookupFunctionEntry says so once, in hsml.log ----
    if [ -n "$PY3" ]; then
        python3 -I - bin/standin bin/standin-badsym <<'PY'
import struct, sys
d = bytearray(open(sys.argv[1], 'rb').read())
shoff, shentsize, shnum = struct.unpack_from('<Q', d, 40)[0], struct.unpack_from('<H', d, 58)[0], struct.unpack_from('<H', d, 60)[0]
hit = 0
for i in range(shnum):
    o = shoff + i * shentsize
    if struct.unpack_from('<I', d, o + 4)[0] == 2:   # SHT_SYMTAB
        struct.pack_into('<Q', d, o + 56, 0); hit += 1
assert hit == 1
open(sys.argv[2], 'wb').write(d)
PY
        chmod +x bin/standin-badsym
        rm -rf mods marker-* standin.out; dll sh shim.dll sh.dll
        LD_PRELOAD=./hsml/libhsml_preload.so ./bin/standin-badsym > standin.out
        count "pe: RtlLookupFunctionEntry: the game's symbol table cannot be read (.symtab entry size is not 24), so every lookup answers no function" 1 "shims: a game ELF whose symbol table cannot be read is said once in hsml.log (with the reason), not once per lookup"
        has "[shimdll] RtlLookupFunctionEntry(f_80001000): found NO," "shims: ... and every lookup answers no function (the DLL still loads and runs)"
        rm -f bin/standin-badsym
    else
        echo "not run (no python3): the unreadable game symbol table case"
    fi
    # ---- the thunk pool full (BridgeHook): hookmany.dll hooks f_80001000 until Hook says no, then f_80001200 once more.
    # Two thunks a hook, so the DLL gets about 4090 hooks; the pool has to be refused cleanly: no hook line for the one
    # that did not fit, the function stays unhooked, no crash. hookodd.dll takes one thunk first (HostSym), which leaves
    # one thunk, not two, at the end: the room check, not the thunk makers, has to see it ----
    for v in hookmany hookodd; do
        rm -rf mods marker-* standin.out; dll hm $v.dll hm.dll
        hostout
        if grep -qE "\[hookmany\] hooks until refusal: 4[01][0-9][0-9], then Hook\(f_80001200\) = 0$" hsml.log; then ok "$v: Hook refuses once the pool is full (about 4100 hooks went in, then 0)"; else no "$v: no 'hooks until refusal: 40xx, then Hook(f_80001200) = 0' in hsml.log: $(grep 'hooks until' hsml.log)"; fi
        has "pe: out of call bridges (the thunk pool is full)" "$v: the refusal says the pool is full"
        hasnt "[hookmany] hook f_80001200 at " "$v: no hook line for the function that did not fit"
        said "f_80001200 returned 1432 " "$v: that function stays unhooked (1432, as unhooked)"
        said "f_80001000 returned 777 " "$v: the hooks that went in work (the last detour's 777)"
        hasnt "CRASH" "$v: no crash"
        has "hm/hsml/hm.dll: loaded" "$v: the DLL still finishes loading"
    done
    # the call bridges on their own (Windows x64 code in assembly: arguments in rcx/rdx/r8/r9, registers kept, stack aligned)
    ./bin/abitest > abitest.out; [ $? -eq 0 ] && ok "abitest: $(grep -c '^ok' abitest.out) checks (sysv thunk arguments, alignment, callee-saved registers, rsi/rdi/xmm6-15 over a hook round trip, TLS registration and attach, thunk_room and a full pool, negatives)" || no "abitest: $(grep FAIL abitest.out | head -3 | tr '\n' ' ')"
    # byte-patched: an HsmlInit export that is not in an executable section is refused before any code of the DLL runs, and
    # the next mod still loads (null.dll would crash the host if its HsmlInit were called; it writes marker-null in DllMain)
    if [ -z "$PY3" ]; then
        echo "not run (no python3): the byte-patched HsmlInit cases"
    else
        for k in data gap; do
            rm -rf mods marker-*; cp dll/null.dll "x$k.dll"
            python3 -I - "x$k.dll" $k <<'PY'
import struct, sys
f, mode = sys.argv[1], sys.argv[2]
d = bytearray(open(f, 'rb').read())
L = struct.unpack_from('<I', d, 60)[0]; ns, so = struct.unpack_from('<H', d, L + 6)[0], struct.unpack_from('<H', d, L + 20)[0]
O = L + 24
secs = [struct.unpack_from('<8sIIII', d, O + so + 40 * i) + (struct.unpack_from('<I', d, O + so + 40 * i + 36)[0],) for i in range(ns)]
def off(rva):
    for n, vs, va, rs, rp, ch in secs:
        if va <= rva < va + max(vs, rs): return rp + rva - va
    raise SystemExit('rva not in a section')
e = struct.unpack_from('<I', d, O + 112)[0]
nnam, fun, nam, ordt = struct.unpack_from('<IIII', d, off(e) + 24)
for i in range(nnam):
    s = off(struct.unpack_from('<I', d, off(nam) + 4 * i)[0])
    if bytes(d[s:s + 9]) == b'HsmlInit\0':
        o = struct.unpack_from('<H', d, off(ordt) + 2 * i)[0]
        text = [x for x in secs if x[5] & 0x20000000][0]
        if mode == 'data': target = [x for x in secs if not x[5] & 0x20000000 and x[5] & 0x80000000][0][2]   # a writable data section
        else:
            target = text[2] + text[1]                                   # just behind .text's size, inside its last page
            assert all(not (x[2] <= target < x[2] + x[1]) for x in secs), 'no gap'
        struct.pack_into('<I', d, off(fun) + 4 * o, target)
        open(f, 'wb').write(d); sys.exit(0)
raise SystemExit('no HsmlInit')
PY
            [ $? -eq 0 ] || no "x$k: could not patch the test DLL"
            mkdir -p "mods/x$k/hsml"; cp "x$k.dll" "mods/x$k/hsml/x$k.dll"; rm -f "x$k.dll"; dll zz good.dll zz.dll
            ( host ) 2> /dev/null || true
            has "x$k/hsml/x$k.dll: load failed (HsmlInit export not in an executable section)" "x$k: HsmlInit pointing at a $k area is refused, by name"
            has "[stub-ui] x$k: state 2 (HsmlUiModStatus): x$k.dll did not load (HsmlInit export not in an executable section)" "x$k: the menu row says so"
            gone marker-null "x$k: no code of it ran"
            has "zz/hsml/zz.dll: loaded through the PE loader" "x$k: the next mod still loads"
            has "zz/hsml/zz.dll: init" "x$k: ... and is initialised"
        done
    fi
    # the PE headers are mapped read-only: a write to them faults (HsmlInit of hdr.dll writes there)
    rm -rf mods marker-*; dll hw hdr.dll hw.dll
    ( host ) 2> /dev/null || true
    has "hw/hsml/hw.dll: CRASH in HsmlInit: signal 11 (segmentation fault, address " "hw: a write to the image's header page faults"
    hasnt "header page is writable" "hw: the write did not go through"
    # byte-patched: an entry point that is not inside an executable section is refused, with its own message
    rm -rf mods marker-*; cp dll/bad.dll ep.dll; cp dll/good.dll wx.dll
    L=$(lfanew dll/good.dll); O=$((L + 24)); S=$((O + $(od -An -tu2 -j$((L + 20)) -N2 dll/good.dll | tr -d ' ')))   # (bad.dll has the same layout)
    poke ep.dll $((O + 16)) '\020\000\000\000'                              # AddressOfEntryPoint 0x10: inside the headers
    poke wx.dll $((S + 36 + 3)) '\340'                                        # the first section (.text) is now writable too (0xe0000020)
    dll ep bad.dll ep.dll; dll wx good.dll wx.dll; cp ep.dll mods/ep/hsml/ep.dll; cp wx.dll mods/wx/hsml/wx.dll; rm -f ep.dll wx.dll
    mv mods/wx mods-wx
    ( host ) 2> /dev/null || true   # (a refusal is not a crash, but on a build without the check the DLL would run the headers)
    has "ep/hsml/ep.dll: load failed (entry point not in an executable section)" "ep: an entry point outside every executable section is refused"
    has "[stub-ui] ep: state 2 (HsmlUiModStatus): ep.dll did not load (entry point not in an executable section)" "ep: the menu row says so"
    gone marker-bad "ep: no code of it ran"
    # a section both writable and executable is still mapped as asked, with one log line naming it
    rm -rf mods; mkdir mods; mv mods-wx mods/wx; rm -f marker-*
    host
    has "wx/hsml/wx.dll: loaded through the PE loader (section .text is both writable and executable)" "wx: a W+X section is logged, by name"
    has "wx/hsml/wx.dll: loaded" "wx: and the DLL still loads"
    count "is both writable and executable" 1 "wx: that line, once"
    if [ -z "$PY3" ]; then
        echo "not run (no python3): the hostile-file cases"
    else
        # ---- hostile files: tests/linux/pe/hostile.py byte-patches bad.dll into one case each (one fixed refusal text per case),
        # all in one run; a refusal is a log line and the next mod still loads, never a crash, and nothing of them ran (the marker)
        rm -rf mods marker-* hostile; mod a hsml/a.so
        python3 -I "$2/tests/linux/pe/hostile.py" dll/bad.dll hostile || no "hostile: could not make the DLLs"
        tab=$(printf '\t'); nh=0; nn=0
        while IFS=$tab read -r n t; do
            [ "$t" = notmod ] && continue
            mkdir -p "mods/$n/hsml"; cp "hostile/$n.dll" "mods/$n/hsml/$n.dll"; nh=$((nh + 1))
        done < hostile/cases.tsv
        dll zz good.dll zz.dll
        ( host ) 2> /dev/null || no "hostile: the stand-in died"
        while IFS=$tab read -r n t; do
            [ "$t" = notmod ] && continue
            has "$n/hsml/$n.dll: load failed ($t)" "hostile $n: refused ($t)"
        done < hostile/cases.tsv
        count "load failed" $nh "hostile: $nh refusals, one line each"
        hasnt "CRASH" "hostile: no crash line"
        has "zz/hsml/zz.dll: loaded through the PE loader" "hostile: the good mod after them all still loads"
        has "2 mod(s) loaded, some failed" "hostile: the count: a and zz"
        gone marker-bad "hostile: no DllMain of any of them ran"
        # a well-formed export table without a usable HsmlInit (a forwarder, an unterminated name, no names): the DLL maps and is
        # then "not a mod", as a .so without HsmlInit is (the cases marked notmod; a corrupt table is a refusal above, before DllMain)
        rm -rf mods marker-*; mod a hsml/a.so
        while IFS=$tab read -r n t; do
            [ "$t" = notmod ] || continue
            mkdir -p "mods/$n/hsml"; cp "hostile/$n.dll" "mods/$n/hsml/$n.dll"; nn=$((nn + 1))
        done < hostile/cases.tsv
        dll zz good.dll zz.dll
        ( host ) 2> /dev/null || no "hostile export tables: the stand-in died"
        while IFS=$tab read -r n t; do
            [ "$t" = notmod ] || continue
            has "$n/hsml/$n.dll: no HsmlInit export: not a HSML mod (unloaded)" "hostile $n: well formed, no HsmlInit: 'not a mod'"
        done < hostile/cases.tsv
        hasnt "CRASH" "hostile export tables: no crash line"
        has "zz/hsml/zz.dll: loaded through the PE loader" "hostile export tables: the good mod after them still loads"
        # TLS directories that are valid, with VAs no relocation names (ImageBase + RVA): 1 and 16 callbacks (the cap) load
        rm -rf mods marker-*; mod a hsml/a.so
        for n in tlsok tlsok16 tlsend; do mkdir -p "mods/$n/hsml"; cp "hostile/$n.dll" "mods/$n/hsml/$n.dll"; done
        ( host ) 2> /dev/null || no "tlsok: the stand-in died"
        has "tlsok/hsml/tlsok.dll: loaded through the PE loader" "tlsok: a valid TLS directory with unrelocated VAs loads"
        has "tlsok16/hsml/tlsok16.dll: loaded through the PE loader" "tlsok16: 16 TLS callbacks (the cap) load"
        has "tlsend/hsml/tlsend.dll: loaded through the PE loader" "tlsend: TLS data ending exactly at the end of the image loads (the end pointer is inclusive)"
        hasnt "load failed" "tlsok: none of the three was refused"
        # files that are not files: a FIFO and a directory (never opened for reading, so no hang), an empty file, one over the cap
        rm -rf mods marker-*; mod a hsml/a.so
        mkdir -p mods/ff/hsml mods/dd/hsml/dd.dll mods/em/hsml mods/ov/hsml
        mkfifo mods/ff/hsml/ff.dll; : > mods/em/hsml/em.dll; truncate -s 67108865 mods/ov/hsml/ov.dll
        dll zz good.dll zz.dll
        timeout 30 env LD_PRELOAD=./hsml/libhsml_preload.so ./bin/standin > /dev/null; [ $? -eq 0 ] && ok "special files: the stand-in ended (no hang)" || no "special files: the stand-in hung or died"
        has "ff/hsml/ff.dll: load failed (not a regular file)" "ff: a FIFO is refused, not opened for reading"
        hasnt "dd/hsml/dd.dll" "dd: a directory called .dll is never offered to the loader (the core's listing skips directories)"
        has "em/hsml/em.dll: load failed (file empty or too large)" "em: an empty file"
        has "ov/hsml/ov.dll: load failed (file empty or too large)" "ov: a file one byte over the 64 MB cap"
        has "zz/hsml/zz.dll: loaded through the PE loader" "special files: the good mod after them still loads"
        rm -f mods/ov/hsml/ov.dll   # (the sparse 64 MB file)
        # the mapper alone, every file in a buffer that ends at a PROT_NONE page (no ASan here): a read past the file faults
        ./bin/pemap --guard > pemap.out; [ $? -eq 0 ] && ok "pemap: both guards bite (a read past the file, and past the mapped image, faults)" || no "pemap: the guard page does not fault: $(cat pemap.out)"
        ./bin/pemap hostile/*.dll > pemap.out; [ $? -eq 0 ] && ok "pemap: every hostile file read inside its guard buffer (no fault)" || no "pemap: a hostile file faulted"
        while IFS=$tab read -r n t; do
            if [ "$t" = notmod ]; then w="$n.dll: mapped"; else w="$n.dll: refused ($t)"; fi
            grep -qxF -- "$w" pemap.out || no "pemap $n: not \"$w\""
        done < hostile/cases.tsv
        ok "pemap: the mapper's text for each of the $(wc -l < hostile/cases.tsv) hostile files checked"
        # a fixed-seed loop of mutated headers, fast: each is refused with a text or maps; the process never dies
        ./bin/pemap --fuzz 50000 1 dll/bad.dll > pemap.out; [ $? -eq 0 ] && ok "pemap: $(cat pemap.out)" || no "pemap fuzz: $(cat pemap.out)"
        ./bin/pemap --fuzz 50000 2 dll/good.dll > pemap.out; [ $? -eq 0 ] && ok "pemap: $(cat pemap.out)" || no "pemap fuzz: $(cat pemap.out)"
    fi

    # ---- the C runtime and KERNEL32 pieces a C++ runtime needs at load (loader/linux/pe/rt.cpp, shims.cpp, files.cpp): cxxrt.dll
    # calls each and logs a "[cxxrt] ..." line; the texts below are the contract ----
    if [ -f dll/cxxrt.dll ]; then
        rm -rf mods marker-* standin.out; dll cx cxxrt.dll cx.dll
        hostout
        has "cx/hsml/cx.dll: loaded through the PE loader" "cxxrt: the DLL with the runtime imports loads"
        has "[cxxrt] fls: index ok 1, fresh value 0 error 0, set 1 read 5, bad index value 0 error 87 set 0, free 1 again 0, destructor saw 5" "cxxrt: Fls values, bad index, destructor at FlsFree"
        has "[cxxrt] once: first 1 ctx 1230, second 1 ctx 1230, callback ran 1 times for them; failing callback 0 then retry 1 ctx 40" "cxxrt: InitOnce runs the callback once, a failing callback resets it"
        has "[cxxrt] condvar: timed wait 0 error 1460, waited at least 25 ms yes, less than 2 s yes, wakes fine, switch 1" "cxxrt: a timed condition-variable wait times out with ERROR_TIMEOUT"
        has "[cxxrt] time: qpc frequency 10000000, monotonic yes, filetime after 2020 yes, local year sane yes, ticks nonzero" "cxxrt: the time calls"
        has "[cxxrt] module: own handle 1, export called 4242, unknown export 0 error 127, kernel32 handle 1 GetTickCount found 1, kernel32 unknown 0 error 127, missing module 0 error 126, main image 1, debugger 0" "cxxrt: GetModuleHandleA and GetProcAddress find exports and refuse unknown names"
        has "[cxxrt] once hostile: word 3 0/87, word 4 0/87, callback ran 0, recursion inner 0/87 calls 1 outer 1 ctx 80" "cxxrt: InitOnce fails at once on a word that is not 0, 1 or 2|ctx, and on a call from inside its own callback"
        has "[cxxrt] module raw: RaiseException 1 RtlUnwindEx 1 RtlCaptureContext 1 RtlRestoreContext 1 RtlNoSuchThing 0" "cxxrt: GetProcAddress on the kernel32 handle finds the four unwind entry points"
        has "[cxxrt] global: lock 1 zeroed 1, unlock 1, free 1, absurd size 0, aligned_malloc 64 1" "cxxrt: GlobalAlloc family and _aligned_malloc"
        has "[cxxrt] multibyte: utf8 to utf16 6 (sizing 6, surrogates 1), back 11 same 1, too small 0 error 122, code page 932 0 error 87, code page 1252 back 0 error 87, lone surrogate gives U+FFFD 1 in 5, CP_ACP 3" "cxxrt: MultiByteToWideChar and WideCharToMultiByte (UTF-8, code pages refused, lone surrogate)"
        has "[cxxrt] multibyte flags: utf8 mb 4 0/1004, mb 7777 0/1004, mb 8 3/0, wc 4 0/1004, wc 7777 0/1004, wc 80 4/0; acp wc 80 0/1004, mb 7777 0/1004, mb 8 3/0, wc 400 4/0" "cxxrt: MultiByteToWideChar and WideCharToMultiByte refuse flags the code page does not take (ERROR_INVALID_FLAGS)"
        has "[cxxrt] strings: strchr 2 strstr 2 missing 1 strnlen 3 [abcXY] dup [dup me] nicmp 0 atoi -123 atof*100 275 strtoll -9000000000 end 11 strtoul 255 end 2 strtoull ffffffffffffffff strtol 31 end 4 strtof 25 end 5" "cxxrt: the string and number conversions"
        has "[cxxrt] utility: errno ptr 1, strerror(2) [No such file or directory] strerror(22) [Invalid argument], qsort -1,3,3,5,7,9, decimal point [.], codepage 65001, mb_cur_max 4" "cxxrt: errno, strerror, qsort with a DLL comparator, locale"
        has "[cxxrt] mbcs: mbrtowc 3 unit 20ac, mbsrtowcs 4 pair d83d,de00 src consumed 1, wcrtomb 3 e2 82 ac" "cxxrt: mbrtowc, mbsrtowcs, wcrtomb in UTF-16"
        has "[cxxrt] wide: wcslen 3 wcsnlen 2 wcstol -42 end 3 wcstoll -42 wcstoull 4000000000 end 10 wcstoul 4000000000 wcstod*10 250 end 5" "cxxrt: the wide string functions on UTF-16"
        has "[cxxrt] wide long: wcstoull 7 end 5000 wcstoll 7 end 5000 wcstol 7 end 5000 wcstoul 7 end 5000 wcstod*10 25 end 5005 of 5007" "cxxrt: the wide number parsers consume numeric text longer than 4096 units"
        has "[cxxrt] stdio: fputc 65 fputs 1 ftell 3 fputwc e9 d83d de00 vfwprintf 13 fflush 0 ftell 27 fseek 0 ftell 1 _wfopen read [Abc]" "cxxrt: the stream calls, fputwc, vfwprintf and _wfopen"
        printf 'Abc\303\251\360\237\230\200[42,\342\202\254x,w\360\237\230\200,\303\251]' > wide.expect
        cmp -s wide.expect mods/cx/wide.txt && ok "cxxrt: the file holds the UTF-8 of the wide writes (including a surrogate pair)" || no "cxxrt: wide.txt bytes differ from the UTF-8 contract"
        rm -f wide.expect
        has "[cxxrt] stdio refusals: fputc on a bad stream -1 fflush -1 fputwc ffff" "cxxrt: stream calls on a pointer the DLL never opened are refused"
        has "[cxxrt] sscanf: 3 [12] [ab] [35]; skipped/percent 1 x 7; 17 conversions -1 errno 22 written 0; 16 conversions 16 last 16" "cxxrt: vsscanf fills the slots, counts a skipped one for none, refuses 17 conversions"
        has "[cxxrt] sscanf more: n 1 2, p 1 1f, skip 1 6, set 1 [xyz], hs 1 [abc], I64 1 -9000000000, zu 1 123456789012, hhd 1 100, wide width 1 wrote 11, refused -1 -1 -1, mixed 16 second 3 last 24, len 1 12" "cxxrt: vsscanf passes %n %p %*d %[^]a] %hs %I64d %zu %hhd through, writes only the bytes there are, refuses %1\$d %lc %[], accepts 16 counted conversions among suppressed ones, never reads past len"
        count "vsscanf: refused (too many conversions" 1 "cxxrt: the 17-conversion refusal logs exactly one line"
        count "vsscanf: " 4 "cxxrt: each of the four refused formats logs exactly one line"
        want="$(./bin/libmbits)"
        has "[cxxrt] $want" "cxxrt: the float functions give the bit patterns of the same glibc calls"
        has "[cxxrt] float: xmm6 survives 1" "cxxrt: a callee-saved xmm register survives a float call"
        rm -rf mods marker-*
    else
        echo "not run   the C runtime and KERNEL32 load shims (mingw g++ missing, so no cxxrt.dll)"
    fi

    # ---- threads (loader/linux/pe/threads.cpp): threaddll.dll starts threads, waits, uses events and a semaphore ----
    if [ -f dll/threaddll.dll ]; then
        rm -rf mods marker-* thr-events; dll thr threaddll.dll thr.dll; dll thsus threadsus.dll sus.dll
        thost; rc=$?
        [ $rc -eq 0 ] && ok "threads: the process lives (exit $rc; 124 would be a deadlock)" || no "threads: exit status $rc"
        has "thr/hsml/thr.dll: loaded through the PE loader" "threads: the DLL loads (every thread import is in the loader)"
        tl() { grep -a -F '[thr] ' hsml.log | grep -a -v -F '[thr] hook ' | sed 's/^.*\[thr\] //' | tr '\n' '/'; }
        want="init thread wait 0/init thread exit code 45/suspend1 -1/suspend2 -1/begin ok 1/create ok 1/tids differ and are set 1/GetThreadId matches 1/wait-all threads 0/exit codes 4142/main thread's counter untouched 7/wait ExitThread 0/wait _endthreadex 0/ExitThread code 77/_endthreadex code 88/suspended create ok 1/nothing ran before the resume 1/wait on the suspended thread (timeout) 258/ResumeThread of the suspended thread 1/wait for it 0/it saw the value set after the create 1234/its exit code 61/ResumeThread of a thread not suspended 0/close the handle of a never-resumed thread 1/wait-all not yet (timeout) 258/wait-all events 0/wait-any on a set manual event 0/wait-any after reset of 0 gives index 1/wait-any none set 258/auto-reset first wait 0/auto-reset second wait 258/wait on a bad handle 4294967295/... its error 6/release 2 1/... previous count 0/sem wait 1 0/sem wait 2 0/sem wait 3 258/release 0 0/... its error 87/release past the max 0/... its error 298/wait-all over a ready semaphore and an unset auto-reset event (timeout) 258/the semaphore was not taken by it 0/wait for the thread whose Fls destructor calls ExitThread 0/... its exit code 33/wait for the thread whose detach callback calls ExitThread 0/... its exit code 34/duplicate of the pseudo handle 1/its thread id is this thread's 1/a timed wait on it (this thread is running) 258/its exit code is still active 259/close it 1/a new duplicate after the last close 1/... also times out 258/close the new one 1/duplicate 1/handles differ 1/GetHandleInformation 1/... flags 0/the thread is still running (wait 10 ms) 258/the duplicate waits after the other was closed (still running) 258/the duplicate waits for the end 0/... exit code 5/close the duplicate 1/close it again 0/... its error 6/SuspendThread -1/... its error 5/SuspendThread again -1/ResumeThread (running thread) 0/GetThreadContext 0/... its error 5/SetThreadPriority 1/GetThreadPriority 2/OpenProcess(own) 1/OpenProcess(other) 0/... its error 5/GetProcessAffinityMask 1/... a process mask is set and inside the system mask 1/SetProcessAffinityMask(same) 1/SetProcessAffinityMask(0) 0/FlsFree 1/done 1/"
        got=$(tl)
        if [ "$got" = "$want" ]; then ok "threads: every result of the DLL's calls is the Windows one (start, wait-all, wait-any, timeout, events, semaphore, DuplicateHandle, exit codes, refused calls, affinity)"; else no "threads: results differ: got [$got] want [$want]"; fi
        # the order of the thread's end: attach callback first (the counter reads 1007), then the body, then the FLS destructor, then the detach callback (reason 3), then the wait returns
        ln() { grep -n -x -F -- "$1" thr-events | head -1 | cut -d: -f1; }
        for t in 1 2 3 4 5 6; do
            a=$(ln "thread-start $t 1007"); b=$(ln "thread-body $t 10$t"); c=$(ln "fls-dtor $t 0"); d=$(ln "tls-callback 3 10$t")
            [ -n "$a" ] && [ -n "$d" ] && [ "$a" -lt "$b" ] && [ "$b" -lt "$c" ] && [ "$c" -lt "$d" ] && ok "threads: tag $t: attach callback (1007), body, Fls destructor, detach callback (reason 3), in that order" || no "threads: tag $t order: $a $b $c $d (events: $(tr '\n' '|' < thr-events))"
        done
        w=$(ln "wait-returned 0 0")
        [ -n "$w" ] && [ "$(ln "tls-callback 3 101")" -lt "$w" ] && [ "$(ln "tls-callback 3 102")" -lt "$w" ] && ok "threads: both detach callbacks ran before the creator's wait returned" || no "threads: a detach callback after the wait returned"
        e=$(ln "exit-calls-done 0 0")
        [ "$(ln "tls-callback 3 103")" -lt "$e" ] && [ "$(ln "tls-callback 3 104")" -lt "$e" ] && [ "$(ln "fls-dtor 3 0")" -lt "$(ln "tls-callback 3 103")" ] && [ "$(ln "fls-dtor 4 0")" -lt "$(ln "tls-callback 3 104")" ] && ok "threads: ExitThread and _endthreadex run the Fls destructors, then the detach callbacks, before the wait returns" || no "threads: the exit calls skip the end-of-thread work"
        n=$(grep -c -x 'tls-callback 2 7' thr-events); [ "$n" = 11 ] && ok "threads: the attach callback ran once for each of the 11 threads that ran (not for the main thread, not for the parked one), each from the template's 7" || no "threads: $n attach callbacks, not 11"
        n=$(grep -c -x 'tls-callback 3 .*' thr-events); [ "$n" = 11 ] && ok "threads: 11 detach callbacks for 11 threads" || no "threads: $n detach callbacks, not 11"
        # tag 5 ran inside HsmlInit (its attach callback came first: 1007 above); tag 6 started suspended: nothing of it before the resume; tag 7 never resumed: nothing at all
        r=$(ln "before-resume 0 0"); s6=$(ln "thread-start 6 1007")
        [ -n "$r" ] && [ -n "$s6" ] && [ "$r" -lt "$s6" ] && [ "$(head -n "$r" thr-events | grep -c -x 'tls-callback 2 7')" = 5 ] && ok "threads: the suspended thread's attach callback and routine came after ResumeThread" || no "threads: suspended thread ran early: $r $s6 ($(tr '\n' '|' < thr-events))"
        [ "$(grep -c -x 'thread-start 7 .*' thr-events)" = 0 ] && [ "$(grep -c -x 'thread-start 5 1007' thr-events)" = 1 ] && ok "threads: the never-resumed thread ran nothing; the HsmlInit thread attached" || no "threads: parked/init thread events: $(tr '\n' '|' < thr-events)"
        f=$(ln "flsfree-returned 0 0")
        [ "$(ln "fls2-dtor 9 0")" -lt "$f" ] && [ "$(ln "fls2-dtor 5 0")" -lt "$f" ] && [ "$(grep -c -x 'fls2-dtor .*' thr-events)" = 2 ] && ok "threads: FlsFree ran the destructor for this thread's value and the other thread's, once each, before it returned" || no "threads: FlsFree's destructors: $(tr '\n' '|' < thr-events)"
        # ExitThread from an Fls destructor (tag 8) and from a detach callback (tag 9): the rest of the end still ran (the other step's events are there) and the thread was marked done (the waits above returned 0 with codes 33 and 34)
        [ "$(grep -c -x 'fls3-exit 0 0' thr-events)" = 1 ] && [ "$(ln "fls3-exit 0 0")" -lt "$(ln "tls-callback 3 108")" ] && [ "$(grep -c -x 'detach-exit 0 0' thr-events)" = 1 ] && [ "$(ln "exit-in-end-done 0 0")" -gt "$(ln "detach-exit 0 0")" ] && ok "threads: ExitThread from an Fls destructor still runs the detach callback; from a detach callback it ends only that callback" || no "threads: ExitThread inside the end of a thread: $(tr '\n' '|' < thr-events)"
        count "thr.dll: SuspendThread is not supported (refused with ERROR_ACCESS_DENIED)" 1 "threads: the refusal is logged once for thr.dll over four refused calls"
        count "sus.dll: SuspendThread is not supported (refused with ERROR_ACCESS_DENIED)" 1 "threads: and once for sus.dll (one line per mod)"
        hasnt "ResumeThread is not supported" "threads: the line names the first call only"
        # 20 more runs: a race or a deadlock shows as a changed result or exit 124
        bad=0; i=0
        while [ $i -lt 20 ]; do
            i=$((i + 1)); rm -rf thr-events marker-*; thost; rc=$?
            [ $rc -eq 0 ] && [ "$(tl)" = "$want" ] && [ "$(wc -l < thr-events)" -eq 56 ] || { bad=$((bad + 1)); echo "  run $i: exit $rc, $(wc -l < thr-events) event lines, results: $(tl)"; }
        done
        [ $bad -eq 0 ] && ok "threads: 20 more runs, the same results every time" || no "threads: $bad of 20 runs differed"
        # DllMain thread notifications go to every DLL (no TLS directory needed) unless it called DisableThreadLibraryCalls
        if [ -f dll/dmthread.dll ]; then
            for v in "dmthread att=1 det=1 a DLL with no TLS directory gets one thread attach and one thread detach" "dmthreadoff att=0 det=0 a DLL that called DisableThreadLibraryCalls gets neither"; do
                set -- $v; f=$1; dmw="$2 $3"; shift 3
                rm -rf mods marker-*; dll dm $f.dll dm.dll; thost; rc=$?
                [ $rc -eq 0 ] && grep -qF "[dmthread] $dmw" hsml.log && ok "thread notifications: $*" || no "thread notifications: $f: exit $rc, wanted [$dmw]: $(grep dmthread hsml.log | tr '\n' '|')"
            done
        fi
        i=0; bad=0
        while [ $i -lt 20 ]; do
            i=$((i + 1)); rm -rf mods marker-*; dll sh sehtwo.dll sh.dll; thost; rc=$?
            [ $rc -eq 0 ] && [ "$(sehlines)" = "two: both threads caught every raise, one escaped by longjmp/returned/" ] || { bad=$((bad + 1)); echo "  sehtwo run $i: exit $rc"; }
        done
        [ $bad -eq 0 ] && ok "sehtwo: 20 more runs, the same every time" || no "sehtwo: $bad of 20 runs differed"
        # a DLL whose HsmlInit starts a thread and then returns 0: the thread goes on (about 250 ms) with its TLS value intact
        # while the loader has turned the DLL down; no block may be freed under it (use after free). 20 runs, each under timeout 30.
        if [ -f dll/refusedll.dll ]; then
            bad=0; i=0
            while [ $i -lt 20 ]; do
                i=$((i + 1)); rm -rf mods marker-* thr-events; dll ref refusedll.dll ref.dll; thost; rc=$?
                [ $rc -eq 0 ] && [ "$(grep -c -x 'refuse-loop-done 0 120' thr-events)" = 1 ] && [ "$(grep -a -c 'ref.dll: CRASH' hsml.log)" = 0 ] || { bad=$((bad + 1)); echo "  refuse run $i: exit $rc, events: $(tr '\n' '|' < thr-events)"; }
            done
            [ $bad -eq 0 ] && ok "threads: a thread started in a refused HsmlInit keeps its TLS value over 120 shim calls (20 runs, process lives)" || no "threads: $bad of 20 refused-init runs lost the value or died"
        else
            echo "not run   refused-init thread case (no refusedll.dll)"
        fi
        rm -rf mods marker-* thr-events
    else
        echo "not run   thread cases (mingw g++ missing, so no thread DLLs)"
    fi

    # ---- clipboard and shell (loader/linux/pe/clip.cpp): clipdll.dll runs the rules in HsmlInit, one "[clip] <label> ok" line each ----
    # clipcase <tag> <clip dll> <shell-only dll>: the two DLLs together in one process
    clipcase() {
        rm -rf mods marker-*; dll clip "$2" clip.dll; dll shl "$3" shl.dll
        thost; rc=$?
        [ $rc -eq 0 ] && ok "clipboard ($1): the process lives (exit $rc)" || no "clipboard ($1): exit status $rc"
        has "clip/hsml/clip.dll: loaded through the PE loader" "clipboard ($1): the DLL loads (USER32, SHELL32 and the KERNEL32 imports are all in the loader)"
        has "shl/hsml/shl.dll: loaded through the PE loader" "clipboard ($1): the shell-only DLL loads"
        for l in "shell null args" "shell url" \
                 "size live block" "size zero block" "size zero block sets no error" "size unknown handle" "size unknown handle error" "size null handle" "size null handle error" "size freed block" "size freed block error" \
                 "close unopened" "close unopened error" "empty unopened" "empty unopened error" "get unopened" "get unopened error" "set unopened" "set unopened error" "set unopened keeps the caller's block" \
                 "open" "set without empty" "set without empty error" "set without empty keeps the caller's block" \
                 "other thread open" "other thread open error" "other thread close" "other thread close error" "other thread empty" "other thread empty error" \
                 "other thread get" "other thread get error" "other thread set" "other thread set error" "open again by the owner" "empty" \
                 "set other format" "set other format error" "set null handle" "set null handle error" "set untracked handle" "set untracked handle error" "refusals keep the caller's block" \
                 "set over the cap" "set over the cap error" "over the cap keeps the caller's block" "set at the cap" "empty again" "handle of the cap-sized text ends with the next empty" \
                 "set text" "set text returns the same handle" "set text: the block is readable after the set" "set text: the block can be locked and read until close" "get text is the handle set returned" "get text holds hello" \
                 "get unicode is made from text" "get unicode is stable" "get absent format is NULL with no error" "get unsupported format 0 is NULL" \
                 "replace text" "the replaced block is freed" "the unicode made from the replaced text is freed" "replace text returns the same handle" "the unicode made from the old text is gone" "explicit unicode keeps its own text" "explicit text is not replaced by the unicode" \
                 "empty before the same-block test" "set a block" "set the same block again" "empty before the moved-block test" "set the block as text" "set the same block as unicode" "set other text" "the moved block is still live" "the moved block is still the unicode data" "empty before the reuse test" "set 100 bytes" "a 90-byte block got the freed address" "the freed block is not handed out as text" "nothing is made from the freed block" "set over the recycled address" "the new block at the old address is not freed" "empty to forget" "empty ends every handle" "empty leaves nothing to get" \
                 "set unicode" "text made from unicode is UTF-8" "empty again 2" "set text 2" "unicode made from UTF-8 text" "empty again 3" "text stops at the first NUL" "empty again 4" \
                 "text without a terminator gets one" "empty again 5" "bad UTF-8 becomes U+FFFD in the unicode text" \
                 "close" "close twice" "close twice error" "get after close" "reopen" "the data stays through a close" "set after reopen without empty" "close 2" \
                 "a thread opens and ends" "open after the owner thread ended" "close 3" "other thread open when free"; do
            has "[clip] $l ok" "clipboard ($1): $l"
        done
        n=$(grep -a -c -F ' FAIL' hsml.log); [ "$n" = 0 ] && ok "clipboard ($1): no rule logged FAIL" || no "clipboard ($1): $n FAIL lines"
        count "clip.dll: ShellExecuteW is not supported (refused with SE_ERR_ACCESSDENIED)" 1 "clipboard ($1): three ShellExecuteW calls from clip.dll, one log line"
        count "ShellExecuteW is not supported (refused with SE_ERR_ACCESSDENIED)" 2 "clipboard ($1): one ShellExecuteW line per mod, two in all"
        count "shl.dll: ShellExecuteW is not supported (refused with SE_ERR_ACCESSDENIED)" 1 "clipboard ($1): the line is named for shl.dll"
        rm -rf mods marker-*
    }
    if [ -f dll/clipdll.dll ] && [ -f dll/shelldll.dll ]; then
        clipcase mingw clipdll.dll shelldll.dll
    else
        echo "not run   clipboard and shell cases (mingw g++ missing, so no clipdll.dll)"
    fi
    if [ -f dll/clipdlll.dll ] && [ -f dll/shelldlll.dll ]; then
        clipcase llvm clipdlll.dll shelldlll.dll
    else
        echo "not run   clipboard and shell cases with llvm-mingw (HSML_LLVM_MINGW unset or without clang++)"
    fi

    # ---- exception dispatch (loader/linux/pe/unwind.cpp): hand-made frames, every unwind-code kind, hostile unwind data ----
    if [ -f dll/sehthree.dll ]; then
        # seh <built dll>: the DLL alone in mods/, run once in its own process; $rc is the process's exit status
        seh() { rm -rf mods marker-*; dll sh "$1" sh.dll; ( host ) 2> /dev/null; rc=$?; }
        sehis() { got=$(sehlines); if [ "$got" = "$1" ]; then ok "$2"; else no "$2 (log: $got)"; fi; }
        b3() {   # b3 <built dll> <reason> <what>: Behaviour 3: one line naming the DLL offset and the reason, then SIGSEGV's death
            seh "$1"
            [ $rc -eq 139 ] && ok "$3: the process dies with SIGSEGV's status" || no "$3: exit status $rc, not 139"
            count "unhandled C++/SEH exception 0xe0000001 raised at sh.dll+0x" 1 "$3: one Behaviour 3 line, flushed before the death"
            has "on Linux it cannot pass into HSML or the game ($2)" "$3: the reason is \"$2\""
        }
        seh sehthree.dll
        [ $rc -eq 0 ] && ok "sehthree: the process lives" || no "sehthree: exit status $rc"
        sehis "accept: search/term: mid1/term: mid2/landed/regs ok/returned/" "sehthree: accepted three frames up; termination handlers in order; rbx rbp rsi rdi r12-r15 xmm6-15 restored (every code kind: push, alloc small and large, frame register, saved register and xmm)"
        seh sehchain.dll
        sehis "accept: search/landed/regs ok/returned/" "sehchain: a frame whose unwind data is chained is walked"
        seh sehresume.dll
        sehis "accept: search/cleanup: to its landing pad/cleanup: passes/landing pad B/accept: search/cleanup: passes/landed/regs ok/returned/" "sehresume: a cleanup landing pad resumes with a fresh raise; the second dispatch after RtlRestoreContext walks only the live frames (frameB's cleanup once)"
        seh sehinner.dll
        [ $rc -eq 0 ] && ok "sehinner: the process lives" || no "sehinner: exit status $rc"
        sehis "inner: raises another from the handler/inner: the second exception passes/accept: search/landed/regs ok/returned/" "sehinner: a raise from inside a handler is served by the frames above it"
        seh sehvu.dll
        sehis "vu: the entry of the probe is found/vu: rip is the return address/vu: rsp moved up by the frame/vu: no entry for a bad address/returned/" "sehvu: RtlLookupFunctionEntry and RtlVirtualUnwind on DLL code"
        # RtlVirtualUnwind called by the DLL itself with an entry of its table and a control address outside that entry:
        # refused by its own check (the shim ends it with exception code 0, not the raised one)
        seh sehvupc.dll
        [ $rc -eq 139 ] && ok "sehvupc: the process dies with SIGSEGV's status" || no "sehvupc: exit status $rc, not 139"
        count "unhandled C++/SEH exception 0x00000000 raised at sh.dll+0x" 1 "sehvupc: one Behaviour 3 line"
        has "on Linux it cannot pass into HSML or the game (the control address is outside its function entry)" "sehvupc: the reason is \"the control address is outside its function entry\""
        # the DLL edits its own (writable) function table after the loader checked it: the unwind data of the raising function
        # becomes indirect; the unwinder must refuse it by its own check, not follow it
        b3 sehtamper.dll "indirect unwind data is not supported" "sehtamper (table edited after the load)"
        # RtlUnwindEx started inside the termination handler of an unwind that is running: 63 nested are served, the 64th is not
        seh sehnest63.dll
        [ $rc -eq 0 ] && ok "sehnest63: the process lives" || no "sehnest63: exit status $rc"
        sehis "accept: search/nest: the deepest unwind is running/landed/returned/" "sehnest63: 63 unwinds nested in each other's handlers (the most) are served"
        seh sehnest64.dll
        [ $rc -eq 139 ] && ok "sehnest64: dies with SIGSEGV's status" || no "sehnest64: exit status $rc"
        has "(exceptions raised inside handlers are nested more than 64 deep)" "sehnest64: the 64th nested unwind is Behaviour 3 with the nesting reason"
        # chained unwind info: 32 links are followed (the cap), 33 are refused
        seh sehchl32.dll
        [ $rc -eq 0 ] && ok "sehchl32: the process lives" || no "sehchl32: exit status $rc"
        sehis "accept: search/landed/regs ok/returned/" "sehchl32: a chain of 32 unwind infos is followed"
        b3 sehchl33.dll "chained unwind info is too long (a loop?)" "sehchl33 (33 links)"
        # frame cap: the handler is FR_N+2 (raise) or FR_N+3 (unwind) frames away; the last count that fits and the first that does not
        seh sehfrr9997.dll
        [ $rc -eq 0 ] && ok "sehfrr9997: the process lives" || no "sehfrr9997: exit status $rc"
        sehis "continue: search/landed/returned/" "sehfrr9997: a handler 9999 frames up is found by the search (the last that fits)"
        b3 sehfrr9998.dll "frame cap (10000 frames) reached" "sehfrr9998 (the search needs one frame more than the cap)"
        seh sehfru9996.dll
        [ $rc -eq 0 ] && ok "sehfru9996: the process lives" || no "sehfru9996: exit status $rc"
        sehis "accept: search/landed/returned/" "sehfru9996: an unwind over the most frames that fit reaches its target"
        seh sehfru9997.dll
        [ $rc -eq 139 ] && ok "sehfru9997: dies with SIGSEGV's status" || no "sehfru9997: exit status $rc"
        has "frame cap (10000 frames) reached" "sehfru9997: the unwind one frame past the cap is Behaviour 3"
        # the four unwind codes the assembler's directives do not make, hand-written: 32-bit ALLOC_LARGE, SAVE_NONVOL_FAR,
        # SAVE_XMM128_FAR and PUSH_MACHFRAME (without and with an error code); every frame clobbers what the next restores, and a
        # wrong decoding shows as "regs BAD" or a derailed walk (the machine frame carries the RIP and RSP of the walk itself)
        for m in 0 1; do
            seh sehcodes$m.dll
            [ $rc -eq 0 ] && ok "sehcodes$m: the process lives" || no "sehcodes$m: exit status $rc"
            sehis "accept: search/landed/regs ok/returned/" "sehcodes$m: ALLOC_LARGE(32-bit), SAVE_NONVOL_FAR, SAVE_XMM128_FAR and PUSH_MACHFRAME(info $m) give back rdi, r12, xmm6, rip and rsp"
        done
        b3 sehnoh.dll "no handler accepted it: the call chain leaves the DLL images" "sehnoh (no handler)"
        b3 sehcap.dll "frame cap (10000 frames) reached" "sehcap (frame cap)"
        seh sehdeep.dll
        [ $rc -eq 139 ] && ok "sehdeep: dies with SIGSEGV's status" || no "sehdeep: exit status $rc"
        count "[seh] deep: raise" 64 "sehdeep: exactly 64 nested dispatches are served"
        has "(exceptions raised inside handlers are nested more than 64 deep)" "sehdeep: the 65th nested raise is Behaviour 3 with its own reason"
        # handlers that leave by longjmp leave their dispatch records behind: they are not nesting
        seh sehlj.dll
        [ $rc -eq 139 ] && ok "sehlj: dies with SIGSEGV's status" || no "sehlj: exit status $rc"
        sehis "lj: 70 escapes/accept: search/landed/regs ok/" "sehlj: 70 escapes by longjmp, then a handled raise is accepted"
        count "unhandled C++/SEH exception 0xe0000001 raised at sh.dll+0x" 1 "sehlj: exactly one Behaviour 3 line"
        has "(no handler accepted it: the call chain leaves the DLL images)" "sehlj: the unhandled raise ends with the ordinary reason, not the nesting one"
        hasnt "nested more than 64 deep" "sehlj: no spurious nesting fatal"
        # a record of an escaped dispatch must never be read back: nothing of it lives on the stack
        seh sehxstale0.dll
        sehis "accept: search/landed/regs ok/returned/" "sehxstale0: one escape, then a handled raise three frames deeper"
        seh sehxstale.dll
        sehis "accept: search/landed/regs ok/returned/" "sehxstale: the same with the stack of the escaped dispatch overwritten by 0x41"
        hasnt "nested more than 64 deep" "sehxstale: no spurious nesting fatal"
        for ph in 0 1 2 3; do
            seh sehpoison$ph.dll
            sehis "accept: search/landed/regs ok/returned/" "sehpoison$ph: a stack shaped like records is not resumed into"
            hasnt "nested more than 64 deep" "sehpoison$ph: no spurious nesting fatal"
        done
        seh sehxgrow.dll
        [ $rc -eq 139 ] && ok "sehxgrow: dies with SIGSEGV's status" || no "sehxgrow: exit status $rc"
        sehis "lj: 70 escapes/accept: search/landed/regs ok/" "sehxgrow: 70 escapes, each deeper, then a handled raise is accepted"
        count "unhandled C++/SEH exception 0xe0000001 raised at sh.dll+0x" 1 "sehxgrow: exactly one Behaviour 3 line"
        has "(no handler accepted it: the call chain leaves the DLL images)" "sehxgrow: the unhandled raise ends with the ordinary reason"
        hasnt "nested more than 64 deep" "sehxgrow: no spurious nesting fatal"
        # an MxCsr with reserved bits in a CONTEXT is masked, not a fault of the loader
        seh sehmxcsr.dll
        sehis "mxcsr: restored/mxcsr: reserved bits clear/returned/" "sehmxcsr: RtlRestoreContext masks the reserved MxCsr bits"
        # the per-thread side of the records (t_rec is per thread, made on a thread's first dispatch): two threads dispatch at once
        rm -rf mods marker-*; dll sh sehtwo.dll sh.dll; thost; rc=$?
        [ $rc -eq 0 ] && ok "sehtwo: the process lives (no hang, no crash: exit $rc)" || no "sehtwo: exit status $rc"
        sehis "two: both threads caught every raise, one escaped by longjmp/returned/" "sehtwo: two threads each raise and catch while the other is inside its dispatch; one leaves its dispatch by longjmp meanwhile; 200 more rounds each"
        seh cxxthrow.dll
        has "sh/hsml/sh.dll: load failed (import VCRUNTIME140.dll!_CxxThrowException is not supported)" "cxxthrow: an imported _CxxThrowException is refused by name"
        # hostile unwind data: each ends as Behaviour 3 with its own reason, never a crash of the loader
        b3 hzGOOD.dll "no handler accepted it: the call chain leaves the DLL images" "hzGOOD (control: the same DLL with sound data)"
        while IFS='|' read -r v r; do b3 "hz$v.dll" "$r" "hz$v"; done <<'HZ'
VER|unsupported unwind info version
CNT|unwind code count runs past the end of its section
HDRD|handler RVA points outside the image
CHRD|chained function entry points outside the image
OP|invalid unwind code
RSP|unwind code pushes rsp
SAVRSP|unwind code saves rsp
CHIND|indirect unwind data is not supported
FPREG|unwind info has no usable frame register
RUN|unwind code runs past its count
HDATA|handler is not in the image's code
HOUT|handler is not in the image's code
LOOP|chained unwind info is too long (a loop?)
CHEMPTY|chained function entry is empty
CHMIS|unwind info is misaligned
CHOUT|unwind info points outside the image
CHINFOOUT|unwind info points outside the image
RVA|a function table entry's unwind data is outside the image
INDIRECT|a function table entry has indirect or misaligned unwind data
MISALIGN|a function table entry has indirect or misaligned unwind data
EMPTY|a function table entry is empty or outside the code
OUTCODE|a function table entry is empty or outside the code
UNSORT|function table entries overlap or are not sorted
OVERLAP|function table entries overlap or are not sorted
HZ
        # the exception directory itself (data directory 3), edited in a copy of the sound DLL
        if [ -z "$PY3" ]; then
            echo "not run (no python3): the hzDIR* exception-directory cases"
        else
            while IFS='|' read -r v r; do
                python3 -I - "dll/hzGOOD.dll" "dll/hzDIR$v.dll" "$v" <<'PY'
import struct, sys
src, dst, mode = sys.argv[1:4]
d = bytearray(open(src, 'rb').read())
O = struct.unpack_from('<I', d, 60)[0] + 24
rva, size = struct.unpack_from('<II', d, O + 112 + 24)
img = struct.unpack_from('<I', d, O + 56)[0]
if mode == 'SIZE': size += 1                    # not a multiple of 12
elif mode == 'ALIGN': rva += 1                  # not 4-aligned
elif mode == 'COUNT': size = (1 << 18) * 12 + 12   # one entry over the cap
elif mode == 'OUTSIDE': rva = img               # starts at the end of the image
else: raise SystemExit('mode')
struct.pack_into('<II', d, O + 112 + 24, rva, size)
open(dst, 'wb').write(d)
PY
                [ $? -eq 0 ] || no "hzDIR$v: could not patch the test DLL"
                b3 "hzDIR$v.dll" "$r" "hzDIR$v"
            done <<'DIR'
SIZE|the exception directory is malformed
ALIGN|the exception directory is malformed
COUNT|the exception directory is malformed
OUTSIDE|the exception directory is outside the image
DIR
        fi
        # a real unwinder runtime (mingw's libgcc_eh, C only, no C++ runtime): the exception code is libgcc's own
        rt() {   # rt <dll> <reason> <what>
            seh "$1"
            [ $rc -eq 139 ] && ok "$3: the process dies with SIGSEGV's status" || no "$3: exit status $rc, not 139"
            count "unhandled C++/SEH exception 0x20474343 raised at sh.dll+0x" 1 "$3: one Behaviour 3 line"
            has "on Linux it cannot pass into HSML or the game ($2)" "$3: the reason is \"$2\""
        }
        rt rtRAISE.dll "no handler accepted it: the call chain leaves the DLL images" "rtRAISE (_Unwind_RaiseException through three cleanup frames)"
        count "[rt] cleanup:" 0 "rtRAISE: no cleanup ran (the search phase found no catch, as on Windows)"
        rt rtFORCED.dll "RtlUnwindEx: an exit unwind (no target frame) is not supported" "rtFORCED (_Unwind_ForcedUnwind)"
        has "[rt] cleanup: frame 3" "rtFORCED: the cleanup of the raising frame ran before the exit unwind was refused"
        if [ -n "${HSML_LLVM_MINGW:-}" ] && [ -f dll/rtlRAISE.dll ]; then
            rt rtlRAISE.dll "no handler accepted it: the call chain leaves the DLL images" "rtlRAISE (llvm-mingw libunwind, real C runtime imports)"
            count "[rt] cleanup:" 0 "rtlRAISE: no cleanup ran (the search phase found no catch)"
            # llvm-mingw's libunwind steps frames itself (no RtlUnwindEx exit unwind), so the forced unwind runs to the end: every
            # cleanup in order, the stop function at the end of the stack, the jump back to HsmlInit, and the DLL stays loaded
            seh rtlFORCED.dll
            [ $rc -eq 0 ] && ok "rtlFORCED (llvm-mingw libunwind): the host ends normally" || no "rtlFORCED: exit status $rc, not 0"
            has "[rt] cleanup: frame 3" "rtlFORCED: the cleanup of frame 3 ran"
            has "[rt] cleanup: frame 1" "rtlFORCED: the cleanup of frame 1 ran"
            has "[rt] stop: end of stack" "rtlFORCED: the stop function saw the end of the stack"
            has "[rt] caught: back in HsmlInit" "rtlFORCED: the stop function's jump reached HsmlInit"
            hasnt "unhandled C++/SEH exception" "rtlFORCED: no Behaviour 3 line"
        elif [ -n "${HSML_LLVM_MINGW:-}" ]; then
            echo "not run   real-runtime DLLs with llvm-mingw libunwind (no x86_64-w64-mingw32-clang in HSML_LLVM_MINGW/bin)"
        else
            echo "not run   real-runtime DLLs with llvm-mingw libunwind (HSML_LLVM_MINGW unset)"
        fi
        # real C++ mods (cxxdll.cpp): the whole C++ runtime in the DLL, once per toolchain (g = mingw g++, l = llvm-mingw)
        cxxreal() {   # cxxreal <g|l> <toolchain name>
            t=$1; n=$2
            seh cxx$t.dll
            [ $rc -eq 0 ] && ok "$n: the real C++ DLL loads and the process lives" || no "$n: exit status $rc"
            has "[cxx] start: runtime up" "$n: the C++ runtime started (static constructors, DllMain, HsmlInit)"
            has "[cxx] longjmp: value 1 after 51 frames (0 becomes 1), volatile local 22, smash changed the registers 1, registers restored 1" "$n: plain setjmp/longjmp over 51 frames: 0 becomes 1, the volatile local is kept, rbx/rsi/rdi/r12-r15 and xmm6-xmm15 are the setjmp's"
            has "[cxx] escape: 80 escapes by longjmp out of a throw, then a handled throw: caught 7" "$n: 80 longjmps out of a throw's cleanup, then a handled throw still works (the dispatch records the escapes left are pruned)"
            has "[cxx] throw: caught 5, destructors 321" "$n: a throw three frames up is caught, the destructors in between ran innermost first"
            has "[cxx] rethrow: outer caught 6 after inner stage 1" "$n: a rethrow reaches the outer handler"
            has "[cxx] catch-all: caught an int" "$n: catch (...) takes an int"
            has "[cxx] catch-all: caught a string" "$n: catch (...) takes a std::string"
            has "[cxx] what: the runtime_error text" "$n: std::runtime_error keeps its what() text"
            has "[cxx] what: out_of_range from vector::at" "$n: std::out_of_range from vector::at"
            has "[cxx] what: logic" "$n: the handler for the base class takes a std::logic_error, the unrelated one does not"
            hasnt "[cxx] what: wrong handler" "$n: no handler of an unrelated class ran"
            has "[cxx] new: bad_alloc caught" "$n: operator new throws std::bad_alloc"
            has "[cxx] thread: thread saw 5/main, main keeps 100/main-changed, tls destructors 1" "$n: std::thread: a thread_local starts fresh in each thread, the thread's destructors ran at join"
            has "[cxx] thread: four threads summed" "$n: four joined threads"
            has "[cxx] thread: exception caught inside a thread: 1" "$n: an exception thrown and caught inside a std::thread"
            want="$(./bin/cxxmath)"
            has "[cxx] math: $want" "$n: <cmath> results are the bit patterns glibc's libm gives"
            has "[cxx] wstring: length 8, after append 9, find 6, compare 1" "$n: std::wstring length, find and compare (UTF-16 code units)"
            has "[cxx] wstring: wcstombs 3 abc" "$n: wcstombs"
            has "[cxx] wstring: swprintf 5 5" "$n: swprintf"
            has "[cxx] end: done" "$n: every case ran"
            hasnt "unhandled C++/SEH exception" "$n: no Behaviour 3 line"
            hasnt "is not supported" "$n: no import was refused"
            # the same DLLs for the cases that must end the process (Behaviour 3)
            seh cxx${t}UNCAUGHT.dll
            [ $rc -eq 139 ] && ok "$n: an uncaught throw ends the process with SIGSEGV's status" || no "$n: uncaught throw: exit status $rc, not 139"
            count "unhandled C++/SEH exception 0x20474343 raised at sh.dll+0x" 1 "$n: an uncaught throw: one Behaviour 3 line (the GCC-style C++ exception code both toolchains raise)"
            has "on Linux it cannot pass into HSML or the game (no handler accepted it: the call chain leaves the DLL images)" "$n: an uncaught throw: the reason"
            hasnt "[cxx] end: done" "$n: an uncaught throw: HsmlInit did not go on"
            seh cxx${t}QSORT.dll
            [ $rc -eq 139 ] && ok "$n: a throw out of a qsort comparator ends the process with SIGSEGV's status" || no "$n: qsort throw: exit status $rc, not 139"
            count "unhandled C++/SEH exception 0x20474343 raised at sh.dll+0x" 1 "$n: a qsort comparator throw: one Behaviour 3 line"
            hasnt "[cxx] qsort: returned" "$n: a qsort comparator throw: qsort did not return"
        }
        if [ -f dll/cxxg.dll ]; then
            cxxreal g "mingw g++ (libstdc++)"
            # the thread cases again and again: a race in the thread start, the TLS blocks or the join shows up as a failure or a hang
            bad=0; i=0
            while [ $i -lt 20 ]; do
                i=$((i + 1)); seh cxxg.dll
                [ $rc -eq 0 ] && grep -qF "[cxx] thread: exception caught inside a thread: 1" hsml.log && grep -qF "[cxx] end: done" hsml.log || bad=$((bad + 1))
            done
            [ $bad -eq 0 ] && ok "mingw g++: the std::thread cases, 20 runs: all ended well" || no "mingw g++: the std::thread cases, 20 runs: $bad failed"
        fi
        if [ -f dll/cxxl.dll ]; then
            cxxreal l "llvm-mingw (libc++)"
            bad=0; i=0
            while [ $i -lt 20 ]; do
                i=$((i + 1)); seh cxxl.dll
                [ $rc -eq 0 ] && grep -qF "[cxx] thread: exception caught inside a thread: 1" hsml.log && grep -qF "[cxx] end: done" hsml.log || bad=$((bad + 1))
            done
            [ $bad -eq 0 ] && ok "llvm-mingw: the std::thread cases, 20 runs: all ended well" || no "llvm-mingw: the std::thread cases, 20 runs: $bad failed"
        elif [ -n "${HSML_LLVM_MINGW:-}" ]; then
            echo "not run   real C++ DLLs with llvm-mingw libc++ (no x86_64-w64-mingw32-clang++ in HSML_LLVM_MINGW/bin)"
        else
            echo "not run   real C++ DLLs with llvm-mingw libc++ (HSML_LLVM_MINGW unset)"
        fi
        # DLL menu pages (PR B slice 02): pagedll.cpp draws in a real ImGui context that pageui.so owns (the menu in miniature)
        pagecase() {   # pagecase <g|l> <toolchain name>
            t=$1; n=$2
            cp bin/pageui.so hsml/libhsml-ui.so
            rm -rf mods marker-*; dll sh pagedll$t.dll sh.dll
            ( host ) 2> /dev/null; rc=$?
            [ $rc -eq 0 ] && ok "$n: the page DLL loads and the process lives" || no "$n: page DLL: exit status $rc"
            has "[pg] HsmlMenuRegister returned 1" "$n: the DLL's page was registered"
            has "[pageui] HsmlUiRegister called for sh/pgdll, page size" "$n: the menu's Register got a Linux-side copy of the page (mod folder and name)"
            has "[pageui] page: Dirty set, Save set, Overlay set, OverlayWanted set, Input set" "$n: every function field is set in the copy"
            has "[pg] Draw: user ok, platform pointers set: get 1 set 1 open 1 ime 1" "$n: Draw ran, got its user value, and saw all four platform pointers set"
            has "[pg] Draw: clipboard round trip: \"pg round trip\"" "$n: ImGui::SetClipboardText then GetClipboardText from the DLL round-trips through the menu's clipboard"
            has "[pageui] clipboard set \"pg round trip\" (4 of 4 swapped)" "$n: the menu's clipboard setter ran while the DLL's call had all four pointers swapped"
            has "[pageui] clipboard get (4 of 4 platform pointers are swapped while this runs)" "$n: the menu's clipboard getter ran under the swap"
            has "[pg] Draw: ImGui's allocator gave 100 bytes and took them back" "$n: the DLL's ImGui allocated and freed through the frame's thunks"
            has "[pageui] allocator: " "$n: the allocations reached the menu's allocator"
            hasnt "[pageui] allocator: 0 allocations" "$n: (some allocation reached the menu's allocator)"
            has "[pageui] open-in-shell \"https://example.invalid/pg\" (4 of 4 swapped; nothing is opened)" "$n: TextLinkOpenURL from the DLL reached the menu's open-in-shell under the swap"
            has "[pageui] after Draw the platform pointers are the menu's own again: yes" "$n: after Draw the menu's own platform pointers are back (seen from the menu)"
            hasnt "the platform pointers are NOT the menu's own" "$n: in no frame did a swap stay behind"
            has "[pageui] so page: the platform pointers are the menu's own: yes" "$n: a .so page drawn in the same frame sees the originals"
            has "[pageui] Dirty (outside a frame call) = 7" "$n: Dirty's result comes back (outside the frame, no swap)"
            has "[pageui] Dirty (after a Draw) = 1" "$n: Dirty's result comes back (second call)"
            has "[pg] Save: 1" "$n: Save ran in the DLL"
            has "[pg] Draw: allocator functions handed over: some" "$n: a full menu frame hands the DLL an allocator"
            # Dirty and Save are not frame calls: no swap, so the DLL sees the menu's own pointers, on this thread and on another
            # %p prints 0x7f.. on glibc and 00007F.. on the mingw runtimes: compare the digits only
            norm() { sed 's/0x//g; s/=0*/=/g' | tr 'A-F' 'a-f'; }
            own=$(grep -a '\[pageui\] own platform pointers ' hsml.log | tail -1 | sed 's/^.*own platform pointers //' | norm)
            for w in Dirty Save; do
                none=$(grep -acF "[pg] $w sees no context" hsml.log)
                all=$(( $(grep -acF "[pg] $w sees get=" hsml.log) + none )); mine=$none
                seen=$(grep -a "\[pg\] $w sees get=" hsml.log | sed 's/^.*sees //' | norm)
                [ -n "$own" ] && mine=$(( none + $(printf '%s\n' "$seen" | grep -cxF "$own") ))
                [ "$all" -ge 2 ] && [ "$all" = "$mine" ] && ok "$n: $w sees no swapped context, or only the menu's own platform pointers ($mine of $all calls: after a Draw, from another thread)" || no "$n: $w saw foreign platform pointers ($mine of $all calls with the menu's own; own = $own; saw: $(grep -a "\[pg\] $w sees" hsml.log | sed 's/^.*sees //' | tr '\n' '/'))"
            done
            has "[pageui] from another thread: Dirty = 1, Save returned" "$n: Dirty and Save called from another thread return"
            has "[pageui] bad user: Dirty(NULL) = 0, Dirty(unknown) = 0" "$n: Dirty with a NULL or unknown user value is 0"
            has "[pageui] bad user: Save, Draw, Overlay with NULL or unknown user returned; OverlayWanted + Input = 0" "$n: Save, Draw, Overlay, OverlayWanted and Input with a NULL or unknown user value do nothing"
            has "[pageui] Save returned; the platform pointers are the menu's own: yes" "$n: after Save the originals are back"
            has "[pg] Overlay: ran with a current context: 1" "$n: Overlay ran with the menu's context current"
            has "[pageui] OverlayWanted = 1" "$n: OverlayWanted's result comes back"
            has "[pg] Input: kind 1 a 65 b 0" "$n: Input got its arguments"
            has "[pageui] Input(KEY_DOWN, 65, 0) = 1, Input(KEY_UP, 65, 0) = 0" "$n: Input's results come back"
            has "[pageui] after Save and Overlay the platform pointers are the menu's own: yes" "$n: after Overlay the originals are back"
            has "[pageui] done" "$n: the menu's frames all ran"
            hasnt "is not supported" "$n: no import of the page DLL was refused"
            hasnt "imgui assert" "$n: no ImGui assertion"
            # the same, again and again (a race or a leaked swap shows as a failure)
            bad=0; i=0
            while [ $i -lt 20 ]; do
                i=$((i + 1)); ( host ) 2> /dev/null; r=$?
                [ $r -eq 0 ] && grep -qF "[pageui] done" hsml.log && grep -qF "[pageui] after Draw the platform pointers are the menu's own again: yes" hsml.log && ! grep -qF "NOT the menu's own" hsml.log || bad=$((bad + 1))
            done
            [ $bad -eq 0 ] && ok "$n: the page draw cases, 20 runs: all ended well" || no "$n: the page draw cases, 20 runs: $bad failed"
            # a throw out of the DLL's Draw: the crash guard's line, the process ends like an uncaught throw (a process of its own)
            rm -rf mods marker-*; dll pgthrow pagedll$t.dll sh.dll
            ( host ) 2> /dev/null; rc=$?
            [ $rc -eq 139 ] && ok "$n: a throw out of a DLL's Draw ends the process with SIGSEGV's status" || no "$n: Draw throw: exit status $rc, not 139"
            has "unhandled C++/SEH exception 0x20474343 raised at sh.dll+0x" "$n: a throw out of Draw: the crash guard's line"
            hasnt "[pageui] done" "$n: a throw out of Draw: the menu's frames did not go on"
            # the folder name picks the scenario (the stand-in and the DLL both read it)
            rm -rf mods marker-*; dll pgnest pagedll$t.dll sh.dll
            ( host ) 2> /dev/null; rc=$?
            [ $rc -eq 0 ] && ok "$n: nested Overlay: the process lives" || no "$n: nested Overlay: exit status $rc"
            has "[pageui] nested Overlay returned" "$n: an Overlay called from inside the Overlay's clipboard getter returns"
            has "[pageui] after Save and Overlay the platform pointers are the menu's own: yes" "$n: nested Overlay: the originals are back (the inner swap did not save the thunks)"
            hasnt "NOT the menu's own" "$n: nested Overlay: no swap stayed behind in a later frame"
            has "[pageui] done" "$n: nested Overlay: the frames all ran"
            rm -rf mods marker-*; dll pgsmall pagedll$t.dll sh.dll
            ( host ) 2> /dev/null; rc=$?
            [ $rc -eq 0 ] && ok "$n: a small menu frame: the process lives" || no "$n: small menu frame: exit status $rc"
            has "[pg] Draw: allocator functions handed over: none" "$n: a menu frame that ends before imguiAllocUser hands the DLL no allocator (not the raw System V pointers)"
            has "[pageui] done" "$n: small menu frame: the frames all ran"
            rm -rf mods marker-*; dll pgstale pagedll$t.dll sh.dll
            ( host ) 2> /dev/null; rc=$?
            [ $rc -eq 0 ] && ok "$n: Dirty and Save around a destroyed and recreated menu context: the process lives" || no "$n: stale context: exit status $rc (139: a write into the freed context)"
            has "[pageui] stale: Dirty = 1, Save returned (the destroyed context was not touched)" "$n: Dirty and Save after the menu's context was destroyed touch nothing of it"
            has "[pageui] stale: after the new context, Dirty = 1, Save returned" "$n: ... and again once a new context exists"
            has "[pageui] stale: the new context's platform pointers are the menu's own: yes" "$n: the new context's platform pointers were not changed"
            hasnt "NOT the menu's own" "$n: stale context: no swap stayed behind"
            has "[pageui] done" "$n: stale context: the frames all ran"
            # untrusted pages (pageneg.cpp): each guard has its own case
            rm -rf mods marker-*; dll sh pageneg$t.dll sh.dll
            ( host ) 2> /dev/null; rc=$?
            [ $rc -eq 0 ] && ok "$n: the hostile pages leave the process alive" || no "$n: hostile pages: exit status $rc"
            has "[pgneg] 300 menu-refused registrations: accepted = 0" "$n: pages the menu declines are not registered"
            has "[pgneg] a good page after them = 1" "$n: ... and they do not use up the page table (a good page after 300 of them still registers)"
            has "[pgneg] null page = 0" "$n: a NULL page is refused"
            has "[pgneg] null Draw = 0" "$n: a page without Draw is refused"
            has "[pgneg] size below the old layout = 0" "$n: a size below the old layout is refused"
            has "[pgneg] size 0 = 0" "$n: size 0 is refused"
            has "[pgneg] mod name of 299 characters = 0" "$n: a mod name over the bound is refused"
            has "[pgneg] ImGui version text of 299 characters = 1" "$n: an over-long ImGui version text does not stop the page"
            has "[pageui] HsmlUiRegister called for sh/pgneg-longver, page size" "$n: ... and the menu got it"
            grep -a "pgneg-longver" hsml.log | grep -qF 'version ?' && ok "$n: ... with its version text replaced by ? (never read past the bound)" || no "$n: over-long version text was not replaced"
            has "[pgneg] null ImGui version = 1" "$n: a NULL ImGui version text is passed on (the menu rejects it)"
            has "[pgneg] old page at the end of readable memory = 1" "$n: an old page whose memory ends at its size is registered without a read past it"
            has "[pgneg] 300 more registrations, accepted pages in all = 256" "$n: the page table is bounded at 256"
            for refused in null nodraw small zero; do
                hasnt "HsmlUiRegister called for sh/pgneg-$refused" "$n: the refused page ($refused) never reached the menu"
            done
            cp bin/stubui.so hsml/libhsml-ui.so
            rm -rf mods marker-*
        }
        if [ -f dll/pagedllg.dll ]; then
            pagecase g "mingw g++ pages"
        fi
        if [ -f dll/pagedlll.dll ]; then
            pagecase l "llvm-mingw pages"
        elif [ -n "${HSML_LLVM_MINGW:-}" ]; then
            echo "not run   DLL menu pages with llvm-mingw (no x86_64-w64-mingw32-clang++ in HSML_LLVM_MINGW/bin)"
        else
            echo "not run   DLL menu pages with llvm-mingw (HSML_LLVM_MINGW unset)"
        fi
        rm -rf mods marker-*
    else
        echo "not run   exception dispatch (mingw g++ missing, so no seh DLLs)"
    fi
fi

[ $fail -eq 0 ] && echo "test-pe: ok" || echo "test-pe: FAILED"
exit $fail
