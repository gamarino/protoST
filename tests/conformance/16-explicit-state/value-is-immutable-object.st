"EXPECT: 1"
"Explicit-state spec §5.6: a value is an immutable protoCore object, so a
 reflective write is refused and the field keeps its value. A regression pin:
 instVarNamed:put: already refuses an immutable receiver; the V13 text is
 pinned separately."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
| p |
p := Pt x: 1 y: 2.
[p instVarNamed: 'x' put: 9] on: ModificationForbidden do: [:e | #mf].
p x
