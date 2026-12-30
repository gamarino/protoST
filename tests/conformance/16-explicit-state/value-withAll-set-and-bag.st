"EXPECT: #(7 2 7 5)"
"Explicit-state spec §5.4 (fix round 1 ruling): withAll: takes any kernel
 collection of Associations. A Set and a Bag are read from their immutable
 snapshots, never converted."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
| p s g |
p := Pt x: 1 y: 2.
s := (p withAll: (Set new add: #x -> 7; yourself)).
g := (p withAll: (Bag new add: #x -> 7; add: #y -> 5; yourself)).
{ s x. s y. g x. g y }
