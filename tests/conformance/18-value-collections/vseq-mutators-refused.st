"EXPECT: #('a ValueSequence is a value: at:put: cannot change it; answer a new one with withAt:put:' 'a ValueSequence is a value: add: cannot change it; answer a new one with with:' #(1 2 3))"
"Addendum §4.5, §7 VC1: a mutator sent to a ValueSequence signals
 ModificationForbidden with a text that names the alternative, and the
 receiver keeps its elements."
| s |
s := ValueSequence withAll: #(1 2 3).
{ [s at: 1 put: 0] on: ModificationForbidden do: [:e | e messageText].
  [s add: 4] on: ModificationForbidden do: [:e | e messageText].
  s asArray }
