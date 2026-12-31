"EXPECT: #(true true)"
"Addendum §5.6 (C5), §6.2: ten thousand evaluations of #{ k. k } make no
 mutable (within the measurement slack of 16): each is one immutable
 ValueSequence birth, never a mutable Array first. The control: ten thousand
 evaluations of the brace { k. k } make at least ten thousand mutables (a
 brace stays a mutable Array, C5)."
| b0 b1 b2 r s |
b0 := Smalltalk __mutableBirthCount.
1 to: 10000 do: [:k | r := #{ k. k }].
b1 := Smalltalk __mutableBirthCount.
1 to: 10000 do: [:k | s := { k. k }].
b2 := Smalltalk __mutableBirthCount.
{ (b1 - b0 <= 16) & (r = (ValueSequence with: 10000 with: 10000)). (b2 - b1 >= 10000) & (s = {10000. 10000}) }
