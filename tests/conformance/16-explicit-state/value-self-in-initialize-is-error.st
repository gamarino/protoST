"EXPECT-ERROR: self is not available in initialize of the value class Pt: the value does not exist yet (line 8)"
"Explicit-state spec §5.3, V10, conformance 8: the value does not exist while
 its initialize runs, so self is a compile error there."
Object valueSubclass: #Pt
  instanceVariableNames: 'x y'.

Pt >> initialize
  self check.

(Pt x: 1 y: 2) x
