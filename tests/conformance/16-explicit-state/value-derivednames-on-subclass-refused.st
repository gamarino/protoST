"EXPECT-ERROR: derivedNames: is a clause of valueSubclass: only; Account is declared with subclass:"
"Addendum A10, V19: derivedNames: declares fields that the pre-birth initialize
 computes, which only a value class has."
Object subclass: #Account instanceVariableNames: 'a' derivedNames: 'b'.
'not reached' printNl.
