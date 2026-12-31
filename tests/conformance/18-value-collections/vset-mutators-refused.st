"EXPECT: #('a ValueSet is a value: add: cannot change it; answer a new one with with:' 'a ValueSet is a value: remove: cannot change it; answer a new one with without:' 2)"
"Addendum §4.5, §7 VC1: a mutator sent to a ValueSet signals
 ModificationForbidden naming the alternative, and the receiver keeps its
 elements."
| s |
s := ValueSet withAll: #(1 2).
{ [s add: 3] on: ModificationForbidden do: [:e | e messageText].
  [s remove: 1] on: ModificationForbidden do: [:e | e messageText].
  s size }
