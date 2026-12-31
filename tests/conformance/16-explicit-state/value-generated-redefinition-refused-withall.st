"EXPECT-ERROR: withAll: is a generated update of the value class Pt3 and cannot be redefined; give your method another name (line 7)"
"Explicit-state spec §5.2, V8, conformance 27 (the withAll: half): withAll:
 cannot be redefined, on a value subclass either. The class is in the
 compiler's view, so the definition is a compile error."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
Pt valueSubclass: #Pt3 instanceVariableNames: 'z'.
Pt3 >> withAll: c
  ^ nil

'not reached' printNl.
