"EXPECT: 0"
"ENV: PROTOCORE_HEAP_LIMIT_CELLS=100000"
"§9.11: ValueMap withAll: reads the key -> value pairs of its argument before
 it runs any user code (= and hash), and keeps them alive while that code
 runs. Here the argument holds two mutable Pairs (a user subclass of
 Association, D77); the first key's hash empties the second Pair and then
 allocates past the heap limit set above, so collections run while the
 second Pair's old value is held only by the primitive. Up to the 0.20.0
 final review that primitive kept the pairs as raw pointers in a C++ vector,
 not in a GC root: a collection freed the old value, and the map was built
 over a recycled cell (a wrong value or a crash). The answer counts the
 rounds whose map lost the old value."
Association subclass: #Pair.
Object subclass: #Key instanceVariableNames: 'n victim'.
Key >> n: anInteger victim: aPair  n := anInteger. victim := aPair
Key >> n  ^ n
Key >> = other  ^ (other isKindOf: Key) and: [n = other n]
Key >> hash
  victim ifNotNil: [:p |
    victim := nil.
    p value: nil.
    1 to: 60000 do: [:k | Array new: 3]].
  ^ n hash
Key class >> pairFor: aKey round: i
  "The value is born in this method's context, so once it returns the Pair
   is the value's only holder."
  ^ Pair key: aKey value: (Array with: 40 + i with: i)
| bad k1 k2 p1 p2 m |
bad := 0.
1 to: 10 do: [:i |
  k2 := Key new n: 2 victim: nil.
  p2 := Key pairFor: k2 round: i.
  k1 := Key new n: 1 victim: p2.
  p1 := Pair key: k1 value: i.
  ([m := ValueMap withAll: { p1. p2 }.
    1 to: 30000 do: [:k | Array new: 3].
    p2 value isNil and: [(m at: k2) = (Array with: 40 + i with: i) and: [(m at: k1) = i]]]
      on: Error do: [:e | false])
    ifFalse: [bad := bad + 1]].
bad.
