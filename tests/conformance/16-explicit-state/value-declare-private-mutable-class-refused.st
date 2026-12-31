"EXPECT: #(true false true true)"
"Plan decision D-a, final review of 0.20.0 (A M2): the private,
 compiler-emitted __declareValueClass:fields:derived: declares only a class
 that a textual valueSubclass: declaration built, or redeclares a value
 class. Sent to an existing mutable class, which may already have mutable
 instances, it is refused and the class stays mutable; up to the review it
 made the class a value class, and an older mutable instance was then taken
 for a value. A textual declaration and its redeclaration still work."
Object subclass: #M.
Object valueSubclass: #V instanceVariableNames: 'x'.
Object valueSubclass: #V instanceVariableNames: 'x'.
| m refused |
m := M new.
refused := [M __declareValueClass: Object fields: 'x' derived: nil. false]
  on: Error do: [:e | true].
{ refused. M isValueClass. V isValueClass. (V x: 3) x = 3 }
