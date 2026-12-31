"EXPECT-ERROR: the value class P cannot name a field 'all': its withAll: would collide with the generated withAll:"
"Explicit-state spec §5.2, V7, conformance 44: a field named all would generate
 withAll:, the selector of the generated several-fields update."
Object valueSubclass: #P instanceVariableNames: 'x all'.
'not reached' printNl.
