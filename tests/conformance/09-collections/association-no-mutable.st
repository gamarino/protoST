"EXPECT: #(true true true)"
"Addendum §5.4 (C3), §6.2: ten thousand k -> k make no mutable (within the
 measurement slack of 16): an Association is born immutable; nor do ten
 thousand Association key: k value: k. Ten thousand instances of a user
 subclass made with new make at least ten thousand mutables (such an
 instance stays mutable)."
| b0 b1 b2 b3 r |
Association subclass: #Slot instanceVariableNames: ''.
b0 := Smalltalk __mutableBirthCount.
1 to: 10000 do: [:k | r := k -> k].
b1 := Smalltalk __mutableBirthCount.
1 to: 10000 do: [:k | r := Slot new key: k value: k].
b2 := Smalltalk __mutableBirthCount.
1 to: 10000 do: [:k | r := Association key: k value: k].
b3 := Smalltalk __mutableBirthCount.
{ b1 - b0 <= 16. b2 - b1 >= 10000. b3 - b2 <= 16 }
