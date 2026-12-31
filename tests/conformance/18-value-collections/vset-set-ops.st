"EXPECT: #(#(1 2 3 4) #(2 3) #(1) true)"
"Addendum §4.5: union:, intersection: and difference: answer ValueSets."
| a b u i d |
a := ValueSet withAll: #(1 2 3).
b := ValueSet withAll: #(2 3 4).
u := a union: b.
i := a intersection: b.
d := a difference: b.
{ u asArray asSortedCollection asArray.
  i asArray asSortedCollection asArray.
  d asArray asSortedCollection asArray.
  (u class == ValueSet and: [i class == ValueSet and: [d class == ValueSet]]) }
