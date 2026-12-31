"EXPECT-ERROR: x:y: is the generated constructor of the value class Pt and cannot be redefined; give your constructor another name (line 6)"
"Explicit-state spec §5.2, V8, conformance 27 (the constructor half): the
 generated constructor cannot be redefined. The class is in the compiler's
 view, so the definition is a compile error."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
Pt class >> x: a y: b
  ^ nil

'not reached' printNl.
