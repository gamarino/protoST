"scoped_value.st: the cost of ScopedValue (LANGUAGE.md §8.8). 10^6 reads of a
 scoped value unbound (the default), bound in the caller, and bound under
 three bindings of other scoped values; against them, 10^6 reads of an
 instance variable (the loop itself) and 10^6 sends of a method that answers
 one (the cost of a send with no work). Then
 10^5 value:during: of an empty block, against 10^5 ensure: of an empty block.
 Every loop counts the iterations whose read answered the expected value and
 the program checks the counts, so a loop that failed or was skipped cannot
 look fast. Prints one line per form: name, iterations, hits, milliseconds;
 then 'scoped_value ok'."
Object subclass: #ScopedBench instanceVariableNames: 'field s a b c'.

ScopedBench >> setUp
  field := 1.
  s := ScopedValue default: 1.
  a := ScopedValue new. b := ScopedValue new. c := ScopedValue new.

ScopedBench >> field
  ^ field.

ScopedBench >> loop: n
  | hits |
  hits := 0.
  1 to: n do: [ :i | hits := hits + field ].
  ^ hits.

ScopedBench >> sendLoop: n
  | hits |
  hits := 0.
  1 to: n do: [ :i | hits := hits + self field ].
  ^ hits.

ScopedBench >> readLoop: n
  | hits |
  hits := 0.
  1 to: n do: [ :i | hits := hits + s value ].
  ^ hits.

ScopedBench >> boundReadLoop: n
  ^ s value: 1 during: [ self readLoop: n ].

ScopedBench >> deepReadLoop: n
  ^ s value: 1 during: [ a value: 2 during: [ b value: 3 during: [ c value: 4 during: [ self readLoop: n ] ] ] ].

ScopedBench >> bindLoop: n
  | hits |
  hits := 0.
  1 to: n do: [ :i | hits := hits + (s value: 1 during: [ 1 ]) ].
  ^ hits.

ScopedBench >> ensureLoop: n
  | hits |
  hits := 0.
  1 to: n do: [ :i | hits := hits + ([ 1 ] ensure: [ nil ]) ].
  ^ hits.

| bench n m run |
bench := ScopedBench new setUp; yourself.
n := 1000000.
m := 100000.
run := [ :name :count :blk | | hits ms |
  ms := Time millisecondsToRun: [ hits := blk value ].
  hits = count ifFalse: [ Error signal: name , ' answered ' , hits printString ].
  (name , ' ' , count printString , ' ' , hits printString , ' ' , ms printString , ' ms') displayNl ].
run value: 'loop' value: n value: [ bench loop: n ].
run value: 'send' value: n value: [ bench sendLoop: n ].
run value: 'value-unbound' value: n value: [ bench readLoop: n ].
run value: 'value-bound' value: n value: [ bench boundReadLoop: n ].
run value: 'value-under-3' value: n value: [ bench deepReadLoop: n ].
run value: 'value:during:' value: m value: [ bench bindLoop: m ].
run value: 'ensure:' value: m value: [ bench ensureLoop: m ].
('scoped_value ok') displayNl.
