"EXPECT: 2"
"Explicit-state spec §5.2, §5.3, conformance 1: a value class answers its
 generated keyword constructor, and the value is born with every field."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
(Pt x: 1 y: 2) y
