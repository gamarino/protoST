"EXPECT: #(true true)"
"Addendum §5.3 (C2), §6.2: ten thousand evaluations of a literal array make no
 mutable (within the measurement slack of 16): the literal is born an
 immutable Array. Ten thousand evaluations of a brace make at least ten
 thousand mutables (a brace stays a mutable Array, C5)."
| b0 b1 b2 r |
b0 := Smalltalk __mutableBirthCount.
1 to: 10000 do: [:i | r := #(1 2 3) size].
b1 := Smalltalk __mutableBirthCount.
1 to: 10000 do: [:i | r := {1. 2. 3} size].
b2 := Smalltalk __mutableBirthCount.
{ b1 - b0 <= 16. b2 - b1 >= 10000 }
