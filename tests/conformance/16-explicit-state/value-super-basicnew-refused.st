"EXPECT: #('Pt is a value class: make one with x:y:' 'Pt3 is a value class: make one with x:y:z:')"
"Explicit-state spec §5.2, V5: basicNew refuses a value class in the
 primitive itself, so a class-side `super basicNew`, which skips the
 refusals bound on the metaclass, still makes no instance."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
Pt valueSubclass: #Pt3 instanceVariableNames: 'z'.
Pt class >> make
  ^ super basicNew
Pt3 class >> make
  ^ super basicNew
{ [Pt make] on: Error do: [:e | e messageText]. [Pt3 make] on: Error do: [:e | e messageText] }
