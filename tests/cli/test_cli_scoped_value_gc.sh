#!/usr/bin/env bash
# ScopedValue (LANGUAGE.md §8.8) under GC pressure: bound values stay reachable
# for as long as they are bound. The fixture allocates about 1.4 million cells
# (90,000 eight-slot Arrays plus the bound values) against a ceiling of 400,000
# cells, so collections run while values are bound, on the main thread and on
# a worker; every read must answer the bound Array intact.
set -uo pipefail
PROTOST="$1"
HERE="$(cd "$(dirname "$0")" && pwd)"
out="$(PROTOCORE_HEAP_LIMIT_CELLS=400000 PROTOST_WORKERS=2 timeout 300 "$PROTOST" --print-last "$HERE/fixtures/scoped_value_gc.st" 2>&1)"
rc=$?
want="#(1500 1500)"
[ "$rc" -eq 0 ] || { echo "FAIL: exit $rc: $out"; exit 1; }
[ "$(echo "$out" | tail -1)" = "$want" ] || { echo "FAIL: expected $want, got: $out"; exit 1; }
echo PASS
