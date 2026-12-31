"EXPECT-ERROR: the value class P cannot use Tagged: it declares instance variables ('tag')"
"Explicit-state spec §5.1, V2, conformance 25: a mixin that addBehavior: adds
 to a value class declares and inherits no instance variables."
Object subclass: #Tagged instanceVariableNames: 'tag'.
Object valueSubclass: #P instanceVariableNames: 'x'.
P addBehavior: Tagged.
'not reached' printNl.
