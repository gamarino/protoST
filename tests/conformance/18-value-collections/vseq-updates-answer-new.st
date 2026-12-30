"EXPECT: #(#(1 2 3) #(1 9 3))"
"Addendum §4.5: an update answers a new value; the receiver never changes."
| s t |
s := ValueSequence withAll: #(1 2 3).
t := s withAt: 2 put: 9.
{ s asArray. t asArray }
