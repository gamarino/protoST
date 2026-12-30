"EXPECT: #(true true true 1 2)"
"Explicit-state spec §5.8 (carried from the Task 4 review): no copy of a
 value is a writable instance. A reflective write to the answer of copy,
 shallowCopy or deepCopy is refused, and the deep copy keeps the fields."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
| p refused d |
p := Pt x: 1 y: 2.
refused := [:c | [c instVarNamed: 'x' put: 5. false] on: ModificationForbidden do: [:e | true]].
d := p deepCopy.
{ refused value: p copy. refused value: p shallowCopy. refused value: d. d x. d y }
