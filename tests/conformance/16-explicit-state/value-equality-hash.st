"EXPECT: #(true true false true 1)"
"Explicit-state spec §5.2, addendum A5, conformance 19: values of one class
 with equal fields are = and have equal hashes, are not ==, and work as a
 Dictionary key and as a Set element. The Dictionary answer is compared
 with == #a, because a Symbol of six bytes or fewer prints as a String
 (STATUS D35)."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
{ (Pt x: 1 y: 2) = (Pt x: 1 y: 2).
  (Pt x: 1 y: 2) hash = (Pt x: 1 y: 2) hash.
  (Pt x: 1 y: 2) == (Pt x: 1 y: 2).
  ((Dictionary new at: (Pt x: 1 y: 2) put: #a; yourself) at: (Pt x: 1 y: 2)) == #a.
  (Set new add: (Pt x: 1 y: 2); add: (Pt x: 1 y: 2); yourself) size }
