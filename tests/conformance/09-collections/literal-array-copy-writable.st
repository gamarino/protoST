"EXPECT: #(#(9 2 3) #(1 2 3))"
"Addendum §5.3 (C2, D76): copy of a literal array is a writable Array, and a
 conversion of a literal builds a new collection."
| a |
a := #(1 2 3) copy.
a at: 1 put: 9.
{ a. (#(3 1 2) asSortedCollection) asArray }
