"EXPECT: #('a ValueMap is a value: at:put: cannot change it; answer a new one with withAt:put:' 'a ValueMap is a value: removeKey: cannot change it; answer a new one with withoutKey:' 'a ValueMap is a value: at:ifAbsentPut: cannot change it; build a new one with the with… messages' 1)"
"Addendum §4.5, §7 VC1: a mutator sent to a ValueMap signals
 ModificationForbidden naming the alternative (the generic ending when there
 is none), and the receiver keeps its entries."
| m |
m := ValueMap new withAt: #a put: 1.
{ [m at: #a put: 9] on: ModificationForbidden do: [:e | e messageText].
  [m removeKey: #a] on: ModificationForbidden do: [:e | e messageText].
  [m at: #b ifAbsentPut: [2]] on: ModificationForbidden do: [:e | e messageText].
  m at: #a }
