"EXPECT: 1"
"Addendum A5: withX: reads the receiver's raw fields, never the overridable
 readers, so an overridden reader does not leak into the copied fields."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
Pt >> x
  ^ 42

((Pt x: 1 y: 2) withY: 5) instVarNamed: 'x'
