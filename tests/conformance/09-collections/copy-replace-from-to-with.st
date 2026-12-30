"EXPECT: #(#(1 9 9 2 3) #(9 1 2 3) #(1 2 3 9) #(3) #(1 7 8 9 3) #(1 9) #(1 2 3) true true true true true)"
"copyReplaceFrom:to:with: answers a new collection of the receiver's species:
 insertion (stop = start - 1), deletion, growth and shrinkage; the receiver is
 unchanged. A literal receiver answers a writable Array, an OrderedCollection
 an OrderedCollection, a ValueSequence a ValueSequence."
| a ins oc ocCopy vs vsCopy lit |
a := {1. 2. 3}.
oc := a asOrderedCollection.
ocCopy := oc copyReplaceFrom: 2 to: 2 with: #(7).
vs := a asValueSequence.
vsCopy := vs copyReplaceFrom: 2 to: 2 with: (7 to: 8).
lit := #(1 2 3) copyReplaceFrom: 1 to: 2 with: #(7 8).
lit at: 1 put: 0.
{ a copyReplaceFrom: 2 to: 1 with: #(9 9).
  a copyReplaceFrom: 1 to: 0 with: #(9).
  a copyReplaceFrom: 4 to: 3 with: #(9).
  a copyReplaceFrom: 1 to: 2 with: #().
  a copyReplaceFrom: 2 to: 2 with: #(7 8 9).
  a copyReplaceFrom: 2 to: 3 with: #(9).
  a.
  lit = #(0 8 3).
  ocCopy class = OrderedCollection and: [ocCopy asArray = #(1 7 3) and: [oc asArray = #(1 2 3)]].
  vsCopy class = ValueSequence and: [vsCopy asArray = #(1 7 8 3)].
  vs asArray = #(1 2 3).
  (a copyReplaceFrom: 1 to: 0 with: #()) ~~ a }
