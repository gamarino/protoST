"EXPECT-ERROR: the value class P cannot declare atomicNames:: every field of a value is fixed at birth"
"Explicit-state spec §5.1, V4, final review of 0.20.0 (ledger 29): V4
 refuses the modifier clause itself, so a clause that names nothing is
 refused too; up to the review an empty atomicNames: '' was accepted."
Object valueSubclass: #P instanceVariableNames: 'x' atomicNames: ''.
'not reached' printNl.
