"EXPECT: #(3 0 2 true)"
"Addendum §5.4 (D77): withKey: and withValue: answer a new Association and
 leave the receiver unchanged."
| a |
a := 1 -> 2.
{ (a withValue: 3) value. (a withKey: 0) key. a value. (a withValue: 2) = a }
