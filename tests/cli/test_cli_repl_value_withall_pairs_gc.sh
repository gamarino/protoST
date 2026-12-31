#!/usr/bin/env bash
# Final review of 0.20.0, I3 (value-class path): a value's withAll: reads the
# key -> value pairs of its argument's Associations and then runs user code
# (here the pre-birth initialize of the superclass). A user subclass of
# Association is mutable, so that code can empty the Association it was given
# and churn the heap; before the fix the pair's value was held only by a C++
# vector and was freed, so the new value's field read freed memory (a wrong
# field, then SIGSEGV on 562e6b1). The fix pins the pairs as one immutable
# list before any user code runs.
#
# The reproducer (fixtures/value_withall_pairs_gc_repl.txt, from the final
# re-review) is split into REPL inputs so the field is reclaimed between
# inputs, which the single-module conformance guard
# 16-explicit-state/value-withAll-pairs-survive-gc.st does not achieve. Each
# of eight rounds builds an Association, births a value from it, churns, and
# prints the field; the last line prints how many fields were wrong.
set -uo pipefail
PROTOST="$1"
FIXTURE="$(dirname "$0")/fixtures/value_withall_pairs_gc_repl.txt"
out="$(PROTOCORE_HEAP_LIMIT_CELLS=60000 "$PROTOST" -i < "$FIXTURE" 2>&1)"
status=$?
fail() { echo "FAIL ($1): exit=$status"; echo "$out" | grep -v '=> 0$' | tail -20; exit 1; }
[ "$status" = "0" ] || fail "the REPL did not exit normally"
for n in 1 2 3 4 5 6 7 8; do
  echo "$out" | grep -qxF "protoST> #($((40 + n)) $n)" || fail "round $n field"
done
echo "$out" | grep -qxF "protoST> 0" || fail "a field was wrong"
echo "PASS"
