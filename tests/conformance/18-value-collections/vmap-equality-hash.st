"EXPECT: #(true true false)"
"Addendum §4.7: two maps with the same 20 entries, inserted in opposite
 orders, are = and have the same hash."
| a b |
a := ValueMap new.
1 to: 20 do: [:i | a := a withAt: i put: i * i].
b := ValueMap new.
20 to: 1 by: -1 do: [:i | b := b withAt: i put: i * i].
{ a = b. a hash = b hash. a == b }
