"EXPECT-ERROR: P is already declared as a mutable class; a class keeps the kind it was declared with"
"Addendum A11, V20: redeclaring a mutable class with valueSubclass: is refused."
Object subclass: #P instanceVariableNames: 'x'.
Object valueSubclass: #P instanceVariableNames: 'x'.
'not reached' printNl.
