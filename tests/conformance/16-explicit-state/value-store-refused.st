"EXPECT: #('Pt is a value class: its field ''x'' is fixed at birth; nothing was written' 'Pt is a value class: its field ''x'' is fixed at birth; nothing was written' 1)"
"Explicit-state spec §5.6, §11, §12 V13, conformance 13: instVarNamed:put:
 and instVarAt:put: on a value signal ModificationForbidden with the V13
 text, and the field keeps its value."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
| p |
p := Pt x: 1 y: 2.
{ [p instVarNamed: 'x' put: 9] on: ModificationForbidden do: [:e | e messageText].
  [p instVarAt: 1 put: 9] on: ModificationForbidden do: [:e | e messageText].
  p x }
