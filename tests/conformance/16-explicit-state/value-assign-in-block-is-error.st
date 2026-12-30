"EXPECT-ERROR: cannot assign to the field 'x' of the value class Pt: a value is complete at birth; answer a new one with withX: (line 8)"
"Explicit-state spec §5.5, V12, conformance 11: the rule holds inside a block
 of an ordinary method too."
Object valueSubclass: #Pt
  instanceVariableNames: 'x y'.

Pt >> moveX: d
  ^ [x := x + d] value.

(Pt x: 1 y: 2) x
