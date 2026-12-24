#!/usr/bin/env bash
# ScopedValue (LANGUAGE.md §8.8): with one worker, another actor's message run
# on the waiting actor's thread during a nested wait (waitHelping) sees none of
# the waiting actor's bindings, two levels deep, and every binding is back when
# its wait ends. One worker makes the interleaving deterministic: each helper
# message can only run inside the wait above it. The Warning a helper signals
# is not caught by the holder's handler (it answers nil, the default action,
# after printing its text), as for handlers (HandlerBarrier).
set -uo pipefail
PROTOST="$1"
HERE="$(cd "$(dirname "$0")" && pwd)"
out="$(PROTOST_WORKERS=1 timeout 60 "$PROTOST" --print-last "$HERE/fixtures/scoped_value_helped_messages.st" 2>&1)"
rc=$?
want="#(#(#(nil #(#(nil 'h1' nil)) nil) 'holder'))"
[ "$rc" -eq 0 ] || { echo "FAIL: exit $rc: $out"; exit 1; }
[ "$(echo "$out" | tail -1)" = "$want" ] || { echo "FAIL: expected $want, got: $out"; exit 1; }
echo "$out" | grep -q "not the holder's" || { echo "FAIL: the helper's Warning did not reach its default action: $out"; exit 1; }
echo PASS
