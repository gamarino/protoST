"EXPECT: #(42 2)"
"Explicit-state spec §5.2, addendum A5 and plan decision D-c, conformance 28,
 the REPL order: the override is defined first and the declaration runs again
 after it. The declaration reinstalls the generated readers on the hidden
 parent, never on the class, so the user method still wins and the other
 reader still answers its field."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
Pt >> x
  ^ 42
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
{ (Pt x: 1 y: 2) x. (Pt x: 1 y: 2) y }
