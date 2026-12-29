"EXPECT: #(4.0 -1.0 3.75 2.5 -0.5 3.0 true false false true false false false true true 42 4.0)"
"+ - * and the comparisons on Floats are computed without a send while the
 class answers them with the primitive: the same values, IEEE 754 for NaN and
 exact against an Integer beyond 2^53. A method added to Float for one of them
 is reached by the send sites that ran before."
Object subclass: #FL instanceVariableNames: ''.
FL >> add: a to: b
  ^ a + b
FL >> lt: a to: b
  ^ a < b
| f r nan big |
f := FL new.
r := OrderedCollection new.
r add: (f add: 1.5 to: 2.5).
r add: 1.5 - 2.5.
r add: 1.5 * 2.5.
r add: 1 + 1.5.
r add: 1 - 1.5.
r add: 1.5 * 2.
r add: (f lt: 1.5 to: 2.5).
r add: 1.5 > 2.5.
nan := Float nan.
r add: nan = nan.
r add: nan = nan | (1.5 = 1.5).
r add: nan < 1.0.
r add: nan >= 1.0.
big := 9007199254740993.
r add: big = 9007199254740992.0.
r add: big > 9007199254740992.0.
r add: 1.5 <= 2.
Float >> + other
  ^ 42
r add: (f add: 1.5 to: 2.5).
r add: 1.5 - -2.5.
r asArray
