#!/bin/sh
# sh build.sh linux test-start (L3): runs the stand-in port in <folder> (built by loader/linux/build.sh) with stage 0
# in LD_PRELOAD and checks its hsml.log and output. The Linux counterpart of tests/start/check.sh.
cd "$1" && cd "$(pwd -P)" || exit 1   # (the path the core sees in /proc/self/exe)
# LD_PRELOAD splits at spaces: in a folder whose path has one (a checkout under "oot remake mods"), relative, as
# hsml/hsml-start.sh does it
case "$PWD" in *" "*|*:*) PRE=./hsml/libhsml_preload.so ;; *) PRE="$PWD/hsml/libhsml_preload.so" ;; esac
fail=0
check() {   # check <file> <text> <what>
    if grep -qF -- "$2" "$1"; then echo "ok   $3"; else echo "FAIL $3 (no \"$2\" in $1)"; fail=1; fi
}
has() { case "$1" in *"$2"*) echo "ok   $3";; *) echo "FAIL $3 (no \"$2\" in the output)"; fail=1;; esac; }
run() { HSML_TEST_RUN=$1; export HSML_TEST_RUN; shift; LD_PRELOAD="$PRE${LD_PRELOAD:+:$LD_PRELOAD}" ./bin/standin "$@"; }

out=$(run 1 2>&1); echo "$out"   # run 1
check hsml.log "start: in the preload constructor, before main" "run 1: the core starts in stage 0's constructor"
check hsml.log "/hsml/libhsml.so, through libhsml_preload.so) in $PWD/bin/standin (port standin), game folder $PWD" "run 1: the core from hsml/, the exe in bin/, the game folder above it"
check hsml.log "guest functions, from the ELF symbol table (.symtab)" "run 1: the f_ symbols from .symtab"
check hsml.log "[start-check] init: the exe's static constructors ran before HsmlInit: no" "run 1: HsmlInit runs before the exe's own constructors"
check hsml.log "start-check/hsml/start-check.so: loading " "run 1: 'loading' line before dlopen"
check hsml.log "start-check/hsml/start-check.so: init" "run 1: 'init' line before HsmlInit"
check hsml.log "warning [start-check] a warning through LogLevel" "run 1: LogLevel (API 4) writes its level"
check hsml.log "[a-chain] hook f_80001000 at " "run 1: the first hook goes in"
check hsml.log "[b-fails] hook f_80001000: chained (in front of a-chain)" "run 1: a second mod chains in front"
check hsml.log "[b-fails] hook f_80001000 taken out: calls go to a-chain again" "run 1: a failed mod's hook is taken out"
check hsml.log "b-fails/hsml/b-fails.so: not installed (its HsmlInit returned 0" "run 1: ... and the mod is named"
check hsml.log "[start-check] hook f_80001000: chained (in front of a-chain)" "run 1: a third mod chains in front of the first"
check hsml.log "start-up done" "run 1: start-up finishes"
check hsml.log "no hsml/libhsml-ui.so: mods run without the shared menu" "run 1: no menu host: logged as on Windows"
has "$out" "[exe] main: f_80001000 returned 1150" "run 1: the hooked function runs both detours and the game's code (50 + 100 + 1000)"
has "$out" "[child] LD_PRELOAD=unset" "run 1: a child process of the port gets no LD_PRELOAD"
check hsml.log "[start-check] late hook: refused" "run 1: Hook from a thread after start-up is refused"
check hsml.log "hook f_80001000 refused: start-up is over" "run 1: ... with its warning"
cp hsml.log run1.log

# a helper run of the port (its crash helper, the same exe) and a program that is no port: no core, LD_PRELOAD kept
out=$(run 2 --crash-watch 1 2 3 4 2>&1)
if cmp -s hsml.log run1.log; then echo "ok   run 2 (--crash-watch): the core does not start, hsml.log untouched"; else echo "FAIL run 2 (--crash-watch): hsml.log changed"; fail=1; fi
has "$out" "[child] LD_PRELOAD=$PRE" "run 2: ... and LD_PRELOAD stays for its children"
out=$(LD_PRELOAD="$PRE" sh -c 'echo "[sh] LD_PRELOAD=$LD_PRELOAD"')
has "$out" "[sh] LD_PRELOAD=$PRE" "a shell (no f_ symbols) keeps LD_PRELOAD, so a launcher script passes it on"
if cmp -s hsml.log run1.log; then echo "ok   ... and no hsml.log of its own"; else echo "FAIL the shell wrote hsml.log"; fail=1; fi

run 3 > /dev/null 2>&1; run 4 > /dev/null 2>&1   # runs 3 and 4
check hsml/hsml-2.log "[start-check] run tag: 1" "logs: run 1 kept as hsml/hsml-2.log"
check hsml/hsml-1.log "[start-check] run tag: 3" "logs: run 3 kept as hsml/hsml-1.log"
check hsml.log "[start-check] run tag: 4" "logs: run 4 in hsml.log"
[ -f hsml-3.log ] || [ -f hsml/hsml-3.log ] && { echo "FAIL logs: a fourth log"; fail=1; }

mv off/crash-init mods/crash-init   # run 5: a mod that crashes in HsmlInit (sorts before start-check)
run 5 > /dev/null 2>&1; code=$?
[ $code -eq 139 ] && echo "ok   run 5: the process ends by SIGSEGV (exit status 139)" || { echo "FAIL run 5: exit status $code, not 139"; fail=1; }
check hsml.log "crash-init/hsml/crash-init.so: init" "run 5: 'init' line before the crash"
check hsml.log "crash-init/hsml/crash-init.so: CRASH in HsmlInit: signal 11 (segmentation fault, address 10)" "run 5: the crash names the mod, the signal and the address"
check hsml.log "= crash-init.so+0x" "run 5: ... and the module + offset"
grep -F "CRASH" hsml.log
mv mods/crash-init off/crash-init
[ $fail -eq 0 ] && echo "test-start (linux): ok" || echo "test-start (linux): FAILED"
exit $fail
