"EXPECT-ERROR: super is not available in initialize of the value class Pt: the value does not exist yet (line 9)"
"Explicit-state spec §5.3, V10, conformance 9: super is a compile error in
 the initialize of a value class; the superclass's initializer has already
 run when the subclass's starts (automatic chaining)."
Object valueSubclass: #Pt
  instanceVariableNames: 'x y'.

Pt >> initialize
  super initialize.

(Pt x: 1 y: 2) x
