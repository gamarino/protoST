"EXPECT: #(#(1 0.5 1.5) #(1) #(0.5 1.5) 2.0 #(0.5 1.5) #(0.5 1.5) 2 #(0.5 1.5) 'collection does not understand iteration')"
"STATUS S52: a NumericInterval (Float or Fraction bounds, or an empty
 interval) computes its elements and has no native bounds. The collection
 primitives read it through its own size and at:, instead of as a native
 interval with no elements. The class object Interval holds no elements and
 is not iterable."
| added all |
added := OrderedCollection new. added addAll: (0.5 to: 2).
all := OrderedCollection withAll: (0.5 to: 2).
{ #(1) , (0.5 to: 2).
  #(1) , (1 to: 0).
  (0.5 to: 2) asArray.
  (0.5 to: 2) inject: 0 into: [:a :b | a + b].
  added asArray.
  all asArray.
  (Bag withAll: (0.5 to: 2)) size.
  (0.5 to: 2) asOrderedCollection asArray.
  [#(1) , Interval] on: Error do: [:e | e messageText] }
