"EXPECT: #(false true)"
"Explicit-state spec §5.2, addendum A3, conformance 21: a value class without
 fields is made with new, and each new answers a distinct value."
Object valueSubclass: #Unit.
{ Unit new == Unit new. Unit new class == Unit }
