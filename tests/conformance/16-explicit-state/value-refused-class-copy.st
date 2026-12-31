"EXPECT: #('Pt is a value class: make one with x:y:' 'Pt is a value class: make one with x:y:' 'Pt is a value class: make one with x:y:' 'Pt is a value class: make one with x:y:' true true)"
"0.20.1 review focus 2, V5: a copy of a value class is a value class. Its
 basicNew, new and the class-side super basicNew it copied from the
 original make no instance, and deepCopy of a class answers the class."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
Pt class >> make
  ^ super basicNew
| c d |
c := Pt shallowCopy.
d := Pt copy.
{ [c basicNew] on: Error do: [:e | e messageText].
  [c new] on: Error do: [:e | e messageText].
  [c make] on: Error do: [:e | e messageText].
  [d basicNew] on: Error do: [:e | e messageText].
  c isValueClass.
  Pt deepCopy == Pt }
