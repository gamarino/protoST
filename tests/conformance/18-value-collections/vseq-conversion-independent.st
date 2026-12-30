"EXPECT: #(1 99 2)"
"Addendum §4.8: a conversion shares the snapshot but is a new object: a
 later write into the Array it came from, or into an Array made from it,
 never reaches the value."
| a v b |
a := Array withAll: #(1 2 3).
v := a asValueSequence.
a at: 1 put: 99.
b := v asArray.
b at: 2 put: 0.
{ v first. a first. v at: 2 }
