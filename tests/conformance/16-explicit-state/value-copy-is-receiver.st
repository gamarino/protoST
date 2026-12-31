"EXPECT: #(true true true false)"
"Explicit-state spec §5.8, conformance 31: copy and shallowCopy of a value
 answer the receiver; deepCopy answers an equal value built through the
 constructor, not the receiver."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
| p |
p := Pt x: 1 y: 2.
{ p copy == p. p shallowCopy == p. p deepCopy = p. p deepCopy == p }
