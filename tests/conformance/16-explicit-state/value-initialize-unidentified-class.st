"EXPECT-ERROR: initialize of the value class K must be compiled with its class declaration in view"
"Explicit-state spec §5.1, V9: a value class bound any other way than by its
 declaration (here through Smalltalk at:put:) is not known to the compiler,
 which cannot compile its initialize before birth; installing one is
 refused."
Smalltalk at: #K put: (Object valueSubclass: #K instanceVariableNames: 'v').

K >> initialize
  v := 1

(K v: 0) v
