"EXPECT: 42"
"Explicit-state spec §5.2, addendum A5 and plan decision D-c, conformance 28:
 a generated reader can be overridden. The readers live on a hidden parent of
 the class, so a user method on the class wins. value-reader-override-redeclared.st
 checks the other order."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
Pt >> x
  ^ 42
(Pt x: 1 y: 2) x
