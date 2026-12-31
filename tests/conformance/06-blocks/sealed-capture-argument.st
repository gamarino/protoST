"EXPECT: #(2 0 2 0 2 0)"
"Addendum §5.2 (C1): a captured argument is never assigned, so the scope that
 declares it seals its environment (one immutable object per activation)
 instead of making a mutable one. The block still sees the argument. The case
 runs in a method, in a block whose argument an inner block captures, and at
 top level (whose variables live in the module dictionary, never sealed)."
Object subclass: #C.
C >> m: x  ^ (OrderedCollection new add: 1; add: 2; yourself) detect: [:e | e = x] ifNone: [0]
| blk |
blk := [:x | (OrderedCollection new add: 1; add: 2; yourself) detect: [:e | e = x] ifNone: [0]].
{ C new m: 2. C new m: 5. blk value: 2. blk value: 5.
  (OrderedCollection new add: 1; add: 2; yourself) detect: [:e | e = 2] ifNone: [0].
  (OrderedCollection new add: 1; add: 2; yourself) detect: [:e | e = 5] ifNone: [0] }
