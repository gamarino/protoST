"EXPECT-ERROR: initialize of the value class Pt must be compiled with its class declaration in view; it was compiled for the fields 'x y z', and Pt has 'x y' (line 9)"
"Explicit-state spec §5.3, V9, final review of 0.20.0 (ledger 59): when a
 value class is declared again later in the same module with other fields,
 an initialize written between the two declarations is compiled for the
 later fields and refused when it is installed. The V9 text then names both
 field lists, so it is not read as 'the declaration was out of view'; up to
 the review it gave the bare V9 text."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
Pt >> initialize  x := x
Object valueSubclass: #Pt instanceVariableNames: 'x y z'.
'not reached' printNl.
