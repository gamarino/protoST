"EXPECT: #(2 true true false)"
"Explicit-state spec §5.6, conformance 45: immutability is shallow. A field
 may hold an OrderedCollection; add: through the reader changes that
 collection, the field still holds the same object, and the value's =
 with a value built earlier with an equal collection changes, as
 LANGUAGE.md documents."
Object valueSubclass: #Box instanceVariableNames: 'items'.
| c b other before |
c := OrderedCollection new.
c add: 1.
b := Box items: c.
other := Box items: (OrderedCollection new add: 1; yourself).
before := b = other.
b items add: 2.
{ b items size. b items == c. before. b = other }
