"EXPECT: #('Pt is a value class: make one with x:y:' 'Unit is a value class: make one with new')"
"Explicit-state spec §5.2, V5: newChild refuses a value class in the
 primitive itself, so a class-side `super newChild` makes no instance, also
 for a value class whose constructor is new."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
Object valueSubclass: #Unit.
Pt class >> make
  ^ super newChild
Unit class >> make
  ^ super newChild
{ [Pt make] on: Error do: [:e | e messageText]. [Unit make] on: Error do: [:e | e messageText] }
