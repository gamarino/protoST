#!/usr/bin/env bash
# Runs each exercise and compares its output with expected/NN.out.
# Lines that start with "~" are measurements (timings, counts that depend on
# the race between threads) and are not compared.
# Usage: ./verify.sh            (uses the protost on the PATH)
#        PROTOST=/path/to/protost ./verify.sh
set -u
cd "$(dirname "$0")"
PROTOST="${PROTOST:-protost}"
echo "$("$PROTOST" --version)"
failures=0
for f in [0-9][0-9]-*.st; do
  n="${f%%-*}"
  got="$("$PROTOST" "$f" 2>&1 | grep -v '^~' | tr -d '\r')"
  if [ "$got" == "$(tr -d '\r' < "expected/$n.out")" ]; then
    echo "ok     $f"
  else
    echo "DIFFERS $f"
    diff <(echo "$got") <(tr -d '\r' < "expected/$n.out") | head -20
    failures=$((failures + 1))
  fi
done
[ "$failures" -eq 0 ] && echo "all exercises give the expected output" || echo "$failures exercise(s) differ"
exit "$failures"
