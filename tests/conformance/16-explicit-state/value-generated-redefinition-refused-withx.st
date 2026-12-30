"EXPECT-ERROR: withX: is a generated update of the value class Pt and cannot be redefined; give your method another name (line 6)"
"Explicit-state spec §5.2, V8, conformance 27 (the withX: half): a generated
 withX: cannot be redefined. The class is in the compiler's view, so the
 definition is a compile error."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
Pt >> withX: v
  ^ nil

'not reached' printNl.
