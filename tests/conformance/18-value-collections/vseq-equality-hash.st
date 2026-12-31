"EXPECT: #(true true false false 1 1)"
"Addendum §4.7: = and hash are SequenceableCollection's (same species, same
 elements), so two equal sequences find each other in a Dictionary and a
 Set; a ValueSequence is not equal to an Array."
| a b |
a := ValueSequence withAll: #(1 2).
b := ValueSequence withAll: #(1 2).
{ a = b.
  a hash = b hash.
  a == b.
  a = #(1 2).
  (Dictionary new at: a put: 1; yourself) at: b.
  (Set new add: a; add: b; yourself) size }
