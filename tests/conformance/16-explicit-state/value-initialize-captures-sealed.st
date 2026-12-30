"EXPECT: #(true 'high below low')"
"Addendum §5.2 (C1) with A6: the fields of a pre-birth initialize are
 temporaries bound before its body runs; a real block that reads a field the
 initializer never assigns seals the environment, so ten thousand births make
 no mutable (within the measurement slack of 16), and the validation still
 sees the fields."
Object valueSubclass: #Rng instanceVariableNames: 'low high'.
Rng >> initialize  ([:e | e < low] value: high) ifTrue: [Error signal: 'high below low']
| b0 b1 r |
b0 := Smalltalk __mutableBirthCount.
1 to: 10000 do: [:i | r := Rng low: i high: i + 1].
b1 := Smalltalk __mutableBirthCount.
{ b1 - b0 <= 16. [Rng low: 2 high: 1] on: Error do: [:e | e messageText] }
