"EXPECT: true"
"Explicit-state spec §5.4, conformance 17: a withX: whose new value is
 identical to the current one answers the receiver; nothing is born."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
| p |
p := Pt x: 1 y: 2.
(p withX: p x) == p
