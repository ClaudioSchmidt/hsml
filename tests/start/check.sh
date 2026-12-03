#!/bin/sh
# sh build.sh test-start: runs the stand-in port in <folder> (built by build.sh) and checks its hsml.log.
cd "$1" || exit 1
fail=0
check() {   # check <file> <text> <what>
    if grep -qF -- "$2" "$1"; then echo "ok   $3"; else echo "FAIL $3 (no \"$2\" in $1)"; fail=1; fi
}
out=$(./host.exe); echo "$out"   # run 1: the proxy as an import
check hsml.log "start: at the exe's entry point" "run 1: the core starts at the exe's entry point"
check hsml.log "[start-check] dllmain: loader lock held: yes" "run 1: the mod's DllMain sees the loader lock held (the check works)"
check hsml.log "[start-check] init: loader lock held: no" "run 1: HsmlInit runs outside the loader lock"
check hsml.log "start-check\hsml\start-check.dll: loading " "run 1: 'loading' line before LoadLibrary"
check hsml.log "start-check\hsml\start-check.dll: init" "run 1: 'init' line before HsmlInit"
check hsml.log "warning [start-check] a warning through LogLevel" "run 1: LogLevel (API 4) writes its level"
check hsml.log "start-up done" "run 1: start-up finishes"
check hsml.log "main 80020000 (assumed: the port's hos_main_base is 0 at the start" "run 1: hos_main_base, set in main, reads 0 at the entry point: main assumed"
grep -qF "NOT what mods are built for" hsml.log && { echo "FAIL run 1: the layout check turns mods away"; fail=1; }
case "$out" in *"MFGetSystemTime works, mods started before main: yes"*) echo "ok   run 1: the forwarder works, mods started before main";;
    *) echo "FAIL run 1: host output"; fail=1;; esac
out=$(./dynhost.exe); echo "$out"   # run 2: the proxy by LoadLibrary
check hsml.log "start: inside DllMain (loaded by LoadLibrary" "run 2: loaded late, the core starts inside DllMain (the 2.0 path)"
check hsml.log "[start-check] init: loader lock held: yes" "run 2: inside DllMain HsmlInit sees the loader lock held"
check hsml.log "main 80020000 (the port's hos_main_base)" "run 2: loaded after main set it, hos_main_base is read"
./host.exe > /dev/null; ./host.exe > /dev/null   # runs 3 and 4
check hsml/hsml-2.log "start: inside DllMain" "logs: run 2 kept as hsml\hsml-2.log"
check hsml/hsml-1.log "start: at the exe's entry point" "logs: run 3 kept as hsml\hsml-1.log"
check hsml.log "start: at the exe's entry point" "logs: run 4 in hsml.log"
[ -f hsml-3.log ] || [ -f hsml/hsml-3.log ] && { echo "FAIL logs: a fourth log"; fail=1; }
mv off/crash-init mods/crash-init   # run 5: a mod that crashes in HsmlInit (sorts before start-check)
./dynhost.exe --run host.exe && { echo "FAIL run 5: the process did not end"; fail=1; }
check hsml.log "crash-init\hsml\crash-init.dll: init" "run 5: 'init' line before the crash"
check hsml.log "crash-init\hsml\crash-init.dll: CRASH in HsmlInit: exception c0000005 (access violation, writing" "run 5: the crash names the mod, the code"
check hsml.log "= crash-init.dll+0x" "run 5: ... and the module + offset"
grep -F "CRASH" hsml.log
[ $fail -eq 0 ] && echo "test-start: ok" || echo "test-start: FAILED"
exit $fail
