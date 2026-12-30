"EXPECT: #(#(1 2 3 4) #(0 1 2 3) #(1 2 3 4) #(1 2 3 9) #(9 1 2 3) #(1 3) #(2 3) #(1 2) #(3) #(2) #(1 2 3 4 5) #(1 2 3 4) #(2 3))"
"Addendum §4.5: every update of the ValueSequence table, each answering a
 new sequence; withAt:insert: accepts size + 1."
| s |
s := ValueSequence withAll: #(1 2 3).
{ (s with: 4) asArray.
  (s withFirst: 0) asArray.
  (s withLast: 4) asArray.
  (s withAt: 4 insert: 9) asArray.
  (s withAt: 1 insert: 9) asArray.
  (s withoutAt: 2) asArray.
  s withoutFirst asArray.
  s withoutLast asArray.
  (s withoutFrom: 1 to: 2) asArray.
  ((ValueSequence withAll: #(1 2 1)) without: 1) asArray.
  (s withAll: #(4 5)) asArray.
  (s , #(4)) asArray.
  (s copyFrom: 2 to: 3) asArray }
