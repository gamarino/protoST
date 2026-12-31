"EXPECT: #(true true true false)"
"Addendum §4.5, the identity rule: an update that changes nothing answers
 the receiver; one that changes something answers a new value."
| s |
s := ValueSequence withAll: #(1 2 3).
{ (s withAt: 1 put: (s at: 1)) == s.
  (s without: 99) == s.
  (s withAll: #()) == s.
  (s withAt: 1 put: 7) == s }
