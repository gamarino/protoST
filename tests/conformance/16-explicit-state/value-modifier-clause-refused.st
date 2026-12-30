"EXPECT-ERROR: the value class P cannot declare atomicNames:: every field of a value is fixed at birth"
"Explicit-state spec §5.1, V4, conformance 26: constantNames:, writeOnceNames:
 and atomicNames: are clauses of subclass: only."
Object valueSubclass: #P instanceVariableNames: 'x' atomicNames: 'y'.
'not reached' printNl.
