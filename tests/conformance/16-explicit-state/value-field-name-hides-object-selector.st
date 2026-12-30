"EXPECT-ERROR: the value class P cannot name a field 'hash': its reader would hide Object>>hash"
"Explicit-state spec §5.2, V7, conformance 29: a field named after a unary
 selector Object understands would hide it behind its reader."
Object valueSubclass: #P instanceVariableNames: 'x hash'.
'not reached' printNl.
