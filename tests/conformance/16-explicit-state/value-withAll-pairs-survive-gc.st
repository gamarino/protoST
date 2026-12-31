"EXPECT: 0"
"ENV: PROTOCORE_HEAP_LIMIT_CELLS=100000"
"§4.14 (spec §5.4): aValue withAll: reads the field -> value pairs of its
 argument before any user code runs, and keeps the values alive while the
 pre-birth initialize of the new value runs. Here the argument holds a
 mutable Pair (a user subclass of Association, D77) for the field x, which
 Box adds to Base; Base's initialize, which does not see x, empties that
 Pair and then allocates past the heap limit set above, so collections run while the Pair's old value is held only by the primitive.
 Up to the 0.20.0 final review the primitive kept the values as raw pointers
 in a C++ vector, not in a GC root: a collection could free the old value,
 and the new value be born over a recycled cell (a wrong field or a
 crash). On the release build this program did not fail before the fix: the
 field past the prefix was not reclaimed during the initializer, so it guards
 the fix rather than reproducing the loss. The reproducer is the CLI test
 cli_repl_value_withall_pairs_gc (tests/cli/test_cli_repl_value_withall_pairs_gc.sh),
 which splits the same shape into REPL inputs and crashed 562e6b1;
 vmap-withall-pairs-survive-gc.st reproduces it for ValueMap withAll:.
 The answer counts the rounds whose new value lost the field."
Association subclass: #Pair.
Object subclass: #Dropper.
Dropper class >> drop
  | p |
  p := Smalltalk at: #Victim ifAbsent: [nil].
  p ifNotNil: [:pair |
    Smalltalk at: #Victim put: nil.
    pair value: nil.
    1 to: 60000 do: [:k | Array new: 3]]
Dropper class >> pairRound: i
  "The value is born in this method's context, so once it returns the Pair
   is the value's only holder."
  ^ Pair key: #x value: (Array with: 40 + i with: i)
Object valueSubclass: #Base instanceVariableNames: 'y'.
Base >> initialize  Dropper drop
Base valueSubclass: #Box instanceVariableNames: 'x'.
| bad b p |
bad := 0.
b := Box y: 0 x: 0.
1 to: 10 do: [:i | | nb |
  p := Dropper pairRound: i.
  Smalltalk at: #Victim put: p.
  ([nb := b withAll: { p }.
    1 to: 60000 do: [:k | Array new: 3].
    p value isNil and: [nb x = (Array with: 40 + i with: i) and: [nb y = 0]]]
      on: Error do: [:e | e messageText printNl. false])
    ifFalse: [bad := bad + 1]].
bad.
