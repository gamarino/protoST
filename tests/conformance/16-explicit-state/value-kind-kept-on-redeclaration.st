"EXPECT-ERROR: P is already declared as a value class; a class keeps the kind it was declared with"
"Addendum A11, V20: redeclaring a value class with subclass: is refused.
 value-kind-kept-mutable-first.st checks the other direction."
Object valueSubclass: #P instanceVariableNames: 'x'.
Object subclass: #P instanceVariableNames: 'x'.
'not reached' printNl.
