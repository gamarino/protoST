"EXPECT: #(1 3 2)"
"Explicit-state spec §5.4, conformance 15: withX: answers a new value with
 that field replaced and every other field copied; the receiver is
 unchanged."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
| p q |
p := Pt x: 1 y: 2.
q := p withX: 3.
{ p x. q x. q y }
