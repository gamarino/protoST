"EXPECT-ERROR: the value class P3 needs a value class or a class without instance variables as its superclass; Base declares 'a'"
"Explicit-state spec §5.1, V1, conformance 24: the superclass of a value class
 is a value class or declares and inherits no instance variables."
Object subclass: #Base instanceVariableNames: 'a'.
Base valueSubclass: #P3 instanceVariableNames: 'z'.
'not reached' printNl.
