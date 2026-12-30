"EXPECT: #(true true #(1 5 9) #(100 5 9))"
"A SortedCollection keeps its order: replaceFrom:to:with: and its startingAt:
 variant refuse it, as at:put: does, and write nothing.
 copyReplaceFrom:to:with: answers an OrderedCollection."
| s run |
s := SortedCollection new.
s add: 5; add: 1; add: 9.
run := [:block | [block value. false] on: Error do: [:e | e messageText includesSubstring: 'not appropriate for this object']].
{ run value: [s replaceFrom: 1 to: 2 with: #(100 200)].
  run value: [s replaceFrom: 1 to: 2 with: #(100 200) startingAt: 1].
  s asArray.
  (s copyReplaceFrom: 1 to: 1 with: #(100)) asArray }
