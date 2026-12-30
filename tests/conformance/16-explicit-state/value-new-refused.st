"EXPECT: #('Pt is a value class: make one with x:y:' 'Pt is a value class: make one with x:y:' 'Pt is a value class: make one with x:y:')"
"Explicit-state spec §5.2, V5, conformance 20: new (on a value class with
 non-derived fields), basicNew and newChild make no instance."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
{ [Pt new] on: Error do: [:e | e messageText].
  [Pt basicNew] on: Error do: [:e | e messageText].
  [Pt newChild] on: Error do: [:e | e messageText] }
