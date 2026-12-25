#!/usr/bin/env bash
# ScopedValue (LANGUAGE.md §8.8): a binding survives waits made directly inside
# value:during: in an actor method, with one worker (the other actor's message
# can only run inside the wait, helped on the same thread) and with four.
set -uo pipefail
PROTOST="$1"
HERE="$(cd "$(dirname "$0")" && pwd)"
want="#(#(nil 'held') nil)"
for w in 1 4; do
    out="$(PROTOST_WORKERS=$w timeout 60 "$PROTOST" --print-last "$HERE/fixtures/scoped_value_wait_in_binding.st" 2>&1)"
    rc=$?
    [ "$rc" -eq 0 ] || { echo "FAIL ($w workers): exit $rc: $out"; exit 1; }
    [ "$(echo "$out" | tail -1)" = "$want" ] || { echo "FAIL ($w workers): expected $want, got: $out"; exit 1; }
done
echo PASS
