"EXPECT: #('initialize of the value class Pt runs only before birth, from x:y:' true)"
"Explicit-state spec §5.3, V11, conformance 30: initialize of a value class
 runs only before birth. Sent to a born value it signals an Error; the class
 still lists it (includesSelector:)."
Object valueSubclass: #Pt
  instanceVariableNames: 'x y'.

Pt >> initialize
  x := x + 0.

{ [(Pt x: 1 y: 2) initialize] on: Error do: [:e | e messageText].
  Pt includesSelector: #initialize }
