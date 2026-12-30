"EXPECT: #(#(3 6 9) #(3 6 9) #(3 6 9))"
"Addendum §5.2 (C1): a block parameter that an inner block captures seals the
 outer block's environment, one per activation, whose parent is the
 environment the outer block inherited. In a method, in a block, and at top
 level."
Object subclass: #C.
C >> m  ^ ((1 to: 3) collect: [:e | (1 to: 2) inject: 0 into: [:a :f | a + (e * f)]]) asArray
| r |
r := [ ((1 to: 3) collect: [:e | (1 to: 2) inject: 0 into: [:a :f | a + (e * f)]]) asArray ] value.
{ C new m. r. ((1 to: 3) collect: [:e | (1 to: 2) inject: 0 into: [:a :f | a + (e * f)]]) asArray }
