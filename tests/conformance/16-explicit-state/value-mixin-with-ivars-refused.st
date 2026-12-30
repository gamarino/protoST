"EXPECT-ERROR: the value class P cannot use Tagged: it declares instance variables ('tag')"
"Explicit-state spec §5.1, V2, conformance 25: a uses: mixin of a value class
 declares and inherits no instance variables. value-mixin-addbehavior-refused.st
 checks the same through addBehavior:."
Object subclass: #Tagged instanceVariableNames: 'tag'.
Object valueSubclass: #P instanceVariableNames: 'x' uses: {Tagged}.
'not reached' printNl.
