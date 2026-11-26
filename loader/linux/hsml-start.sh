#!/bin/sh
# HSML on Linux: starts the port in the folder above this one with HSML's stage 0 preloaded.
#   sh hsml/hsml-start.sh [port binary] [its arguments]
# The port binary defaults to bin/hookshot. The same as the one line
#   LD_PRELOAD="$PWD/hsml/libhsml_preload.so${LD_PRELOAD:+:$LD_PRELOAD}" ./bin/hookshot
# run in the game folder. An LD_PRELOAD that is already set (Steam's overlay) is kept, after HSML's. LD_PRELOAD splits
# at spaces and colons, so in a game folder whose path has one, HSML is named relative to it (./hsml/...): the game
# starts in that folder, and its Restart starts it again there.
cd "$(dirname "$0")/.." || exit 1
exe=bin/hookshot
case "$1" in */*) exe=$1; shift ;; esac
[ -x "$exe" ] || { echo "hsml-start.sh: no $PWD/$exe (give the port's binary: sh hsml/hsml-start.sh bin/<name>)" >&2; exit 1; }
case "$PWD" in *" "*|*:*) pre=./hsml/libhsml_preload.so ;; *) pre="$PWD/hsml/libhsml_preload.so" ;; esac
LD_PRELOAD="$pre${LD_PRELOAD:+:$LD_PRELOAD}"
export LD_PRELOAD
exec "$exe" "$@"
