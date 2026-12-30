"EXPECT: true"
"Explicit-state spec §5.4, §5.7, conformance 18: a superclass's withX: sent
 to an instance of a value subclass answers an instance of the subclass."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
Pt valueSubclass: #Pt3 instanceVariableNames: 'z'.
((Pt3 x: 1 y: 2 z: 3) withX: 9) class == Pt3
