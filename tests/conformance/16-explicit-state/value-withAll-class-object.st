"EXPECT: #('withAll: expects field -> value Associations, not Array' 'withAll: expects field -> value Associations, not Dictionary' 'withAll: expects field -> value Associations, not Set' 'withAll: expects field -> value Associations, not OrderedCollection')"
"Explicit-state spec §5.4 (V17): a collection class object is not a
 collection, and a value's withAll: refuses it instead of answering the
 receiver."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
| p |
p := Pt x: 1 y: 2.
{ [p withAll: Array] on: InvalidArgument do: [:e | e messageText].
  [p withAll: Dictionary] on: InvalidArgument do: [:e | e messageText].
  [p withAll: Set] on: InvalidArgument do: [:e | e messageText].
  [p withAll: OrderedCollection] on: InvalidArgument do: [:e | e messageText] }
