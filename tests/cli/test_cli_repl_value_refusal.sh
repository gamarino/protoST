#!/usr/bin/env bash
# 0.20.1 review focus 2 and 3 (V5, V20): the value-class refusal follows the
# class's current declaration across REPL inputs. Each input is compiled on
# its own, so the methods that reach the generic allocators (and the generic
# shallowCopy) through super sends arrive after the value class exists and a
# value was born; the value class is then redeclared with another field, and
# the redeclarations across kinds are refused. Every route keeps refusing; the
# mutable class Q keeps its plain allocator.
set -uo pipefail
PROTOST="$1"
FIXTURE="$(dirname "$0")/fixtures/value_refusal_repl.txt"
out="$("$PROTOST" -i < "$FIXTURE" 2>&1)"
status=$?
fail() { echo "FAIL ($1): exit=$status"; echo "$out" | tail -30; exit 1; }
[ "$status" = "0" ] || fail "the REPL did not exit normally"
expect() { echo "$out" | grep -qxF "protoST> => $1" || fail "$1"; }
expect "R1 Pt is a value class: make one with x:y:"
expect "R2 Pt is a value class: make one with x:y:"
expect "R3 Pt is a value class: make one with x:y:"
expect "R4 true"
expect "R5 Pt is already declared as a value class; a class keeps the kind it was declared with"
expect "R6 Pt is a value class: make one with x:y:"
expect "R7 Pt is a value class: make one with x:y:z:"
expect "R8 Pt is a value class: make one with x:y:z:"
expect "R9 3"
expect "R10 Q is already declared as a mutable class; a class keeps the kind it was declared with"
expect "R11 true"
echo "PASS"
