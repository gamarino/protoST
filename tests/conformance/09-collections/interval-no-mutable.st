"EXPECT: #(true true #(1 2 3 4 5) #(1 4 7 10) 3)"
"Addendum §5.5 (C4): ten thousand integer intervals make no mutable (within
 the measurement slack of 16): the native Interval is born immutable. The
 interval is the receiver of size, so it is built, not inlined; (1 to: 1) is
 a NumericInterval, immutable too since 0.20.1. The intervals read as before.
 Control: the same loop over a program's subclass of NumericInterval, whose
 instances are mutable, counts at least 10 000 births, so the counter is
 reading the loop (up to 0.20.0 the control was the kernel's NumericInterval
 itself)."
NumericInterval subclass: #OwnRange instanceVariableNames: ''.
| b0 b1 c0 c1 |
b0 := Smalltalk __mutableBirthCount.
1 to: 10000 do: [:k | (1 to: k) size].
b1 := Smalltalk __mutableBirthCount.
c0 := Smalltalk __mutableBirthCount.
1 to: 10000 do: [:k | (OwnRange from: 0.5 to: k by: 1) size].
c1 := Smalltalk __mutableBirthCount.
{ b1 - b0 <= 16. c1 - c0 >= 10000. (1 to: 5) asArray. (1 to: 10 by: 3) asArray. (5 to: 1 by: -2) size }
