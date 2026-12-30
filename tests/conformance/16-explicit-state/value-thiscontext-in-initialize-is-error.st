"EXPECT-ERROR: thisContext is not available in initialize of the value class Pt: the value does not exist yet (line 10)"
"Addendum A6, V10: thisContext would expose the pre-birth frame, so it is a
 compile error in the initialize of a value class, with V10's text. Elsewhere
 thisContext is a compile error with another text (STATUS D17); the
 pre-birth rule is tested first."
Object valueSubclass: #Pt
  instanceVariableNames: 'x y'.

Pt >> initialize
  x := thisContext.

(Pt x: 1 y: 2) x
