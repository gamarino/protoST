"EXPECT: #(#(3 3 3) #(3 3 3) #(3 3 3))"
"Addendum §5.2 (C1), rule 2c: a temporary assigned inside an inlined loop whose
 body also makes a block that captures it stays a mutable binding shared by
 the iterations, so every block sees the last value (today's semantics,
 unchanged). In a method, in a block, and at top level."
Object subclass: #C.
C >> m  | t bs | bs := OrderedCollection new. 1 to: 3 do: [:i | t := i. bs add: [t]]. ^ (bs collect: [:b | b value]) asArray
| r t bs |
r := [ | t bs | bs := OrderedCollection new. 1 to: 3 do: [:i | t := i. bs add: [t]]. (bs collect: [:b | b value]) asArray ] value.
bs := OrderedCollection new. 1 to: 3 do: [:i | t := i. bs add: [t]].
{ C new m. r. (bs collect: [:b | b value]) asArray }
