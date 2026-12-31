"EXPECT: #('Pt is a value class: make one with x:y:' 'Pt is a value class: make one with x:y:' 'Pt is a value class: make one with x:y:' true 1)"
"0.20.1 review focus 3: the refusal does not depend on what was compiled
 with the declaration. The methods that reach the generic allocators and
 the generic shallowCopy through super sends arrive in a later module
 (_value_late_makers.st), after the value class exists and after a value
 was born: each still makes no instance and no mutable copy."
Object subclass: #Base.
Base valueSubclass: #Pt instanceVariableNames: 'x y'.
| p |
p := Pt x: 1 y: 2.
Import from: '_value_late_makers'.
{ [Pt lateMake] on: Error do: [:e | e messageText].
  [Pt lateBaseMake] on: Error do: [:e | e messageText].
  [Pt lateBaseChild] on: Error do: [:e | e messageText].
  p lateCopy == p.
  p x }
