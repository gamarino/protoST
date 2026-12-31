"EXPECT-ERROR: cannot assign to the field 'x' of the value class Pt: a value is complete at birth; answer a new one with withX: (line 9)"
"Explicit-state spec §5.5, V12, conformance 10: a field of a value class is
 assigned only in its initialize; any other method that assigns one is a
 compile error."
Object valueSubclass: #Pt
  instanceVariableNames: 'x y'.

Pt >> moveX: d
  x := x + d.

(Pt x: 1 y: 2) x
