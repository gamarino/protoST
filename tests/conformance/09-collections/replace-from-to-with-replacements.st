"EXPECT: #(#(0 7 8 0) #(0 5 6 0) #(0 3 4 0) #(0 1 2 0) #(0 1 1 0) true)"
"The replacement of replaceFrom:to:with: may be any kernel collection, read
 without creating a mutable: an OrderedCollection, an Interval (also a
 NumericInterval), a ValueSequence, a literal Array and a Bag."
| run numeric |
run := [:replacement | | a |
  a := {0. 9. 9. 0}.
  a replaceFrom: 2 to: 3 with: replacement.
  a].
numeric := {0. 9. 9. 0}.
numeric replaceFrom: 2 to: 3 with: (1.5 to: 2.5).
{ run value: #(7 8) asOrderedCollection.
  run value: (5 to: 6).
  run value: #(3 4) asValueSequence.
  run value: #(1 2).
  run value: (Bag withAll: #(1 1)).
  numeric = #(0 1.5 2.5 0) }
