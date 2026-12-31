"EXPECT-ERROR: P is a value class: subclass it with valueSubclass:"
"Explicit-state spec §5.1, V3, conformance 23: a value class is subclassed
 only with valueSubclass:, so no mutable kind of a value class exists."
Object valueSubclass: #P instanceVariableNames: 'x'.
P subclass: #Q.
'not reached' printNl.
