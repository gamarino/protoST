"EXPECT: 'Pt3 is made with x:y:z:, not x:y:'"
"Explicit-state spec §5.2, V6, conformance 22: the generated constructor is
 bound to its class; an inherited one sent to a value subclass is refused."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
Pt valueSubclass: #Pt3 instanceVariableNames: 'z'.
([Pt3 x: 1 y: 2] on: Error do: [:e | e messageText]) printString
