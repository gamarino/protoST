"EXPECT: #(true 9 2 0)"
"Explicit-state spec §5.4, §5.7, conformance 42: withAll: on an instance of
 a value subclass answers an instance of that subclass, with the fields it
 does not name copied."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
Pt valueSubclass: #Pt3 instanceVariableNames: 'z'.
| r |
r := (Pt3 x: 1 y: 2 z: 3) withAll: { #x -> 9. #z -> 0 }.
{ r class == Pt3. r x. r y. r z }
