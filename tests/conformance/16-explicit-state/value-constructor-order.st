"EXPECT: #(1 true)"
"Explicit-state spec §5.2, conformance 2: the constructor of a value subclass
 takes the inherited fields first, then its own, and is bound on its own
 metaclass."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
Pt valueSubclass: #Pt3 instanceVariableNames: 'z'.
{ (Pt3 x: 1 y: 2 z: 3) x. (Pt3 class includesSelector: #x:y:z:) }
