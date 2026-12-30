"EXPECT: #('a literal Array is read-only: replaceFrom:to:with: cannot change it; send copy for a writable Array' 'a literal Array is read-only: replaceFrom:to:with:startingAt: cannot change it; send copy for a writable Array' true #(1 2 3) 'a ValueSequence is a value: replaceFrom:to:with: cannot change it; answer a new one with copyReplaceFrom:to:with:' 'a ValueSequence is a value: replaceFrom:to:with:startingAt: cannot change it; answer a new one with copyReplaceFrom:to:with:' #(1 2 3))"
"A literal Array refuses replaceFrom:to:with: (VC4, naming the selector), the
 empty range included, and is unchanged; a ValueSequence refuses it (VC1)."
| lit vs run |
lit := #(1 2 3).
vs := #(1 2 3) asValueSequence.
run := [:block | [block value. true] on: ModificationForbidden do: [:e | e messageText]].
{ run value: [lit replaceFrom: 1 to: 2 with: #(7 8)].
  run value: [lit replaceFrom: 1 to: 2 with: #(7 8) startingAt: 1].
  (run value: [lit replaceFrom: 1 to: 0 with: #()]) ~= true.
  lit.
  run value: [vs replaceFrom: 1 to: 2 with: #(7 8)].
  run value: [vs replaceFrom: 1 to: 2 with: #(7 8) startingAt: 1].
  vs asArray }
