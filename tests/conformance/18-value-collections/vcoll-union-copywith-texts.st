"EXPECT: #('union: expects a collection, not 3' true true)"
"§9.11, final review of 0.20.0 (ledgers 114, 115): ValueSet union: refuses
 an argument that is no collection with a text that names union:, the
 message the program sent (up to the review it named withAll:). ValueMap
 copyWith: anAssociation answers the map with that key -> value, as a
 Dictionary's copy add:s it, and leaves the receiver unchanged (up to the
 review it inherited Collection's copyWith:, which sent add: and was refused
 naming add:)."
| m |
m := ValueMap new withAt: #a put: 1.
{ [(ValueSet with: 1) union: 3] on: InvalidArgument do: [:e | e messageText].
  (m copyWith: #b -> 2) = ((ValueMap new withAt: #a put: 1) withAt: #b put: 2).
  m size = 1 }
