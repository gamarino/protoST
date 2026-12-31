"EXPECT: #(true #(1 2 3 4 5) #(1 4 7 10) 3)"
"Addendum §5.5 (C4): ten thousand integer intervals make no mutable (within
 the measurement slack of 16): the native Interval is born immutable. The
 interval is the receiver of size, so it is built, not inlined; (1 to: 1) is
 a NumericInterval, the one mutable the slack covers. The intervals read as
 before."
| b0 b1 |
b0 := Smalltalk __mutableBirthCount.
1 to: 10000 do: [:k | (1 to: k) size].
b1 := Smalltalk __mutableBirthCount.
{ b1 - b0 <= 16. (1 to: 5) asArray. (1 to: 10 by: 3) asArray. (5 to: 1 by: -2) size }
