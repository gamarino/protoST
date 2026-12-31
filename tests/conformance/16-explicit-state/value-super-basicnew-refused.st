"EXPECT: #('Pt is a value class: make one with x:y:' 'Pt3 is a value class: make one with x:y:z:')"
"Explicit-state spec §5.2, V5: a class-side `super basicNew`, which skips
 the refusals bound on the metaclass, still makes no instance: since 0.20.1
 the allocator refuses a value class on the cold path of the instance
 template, which a value class always takes (it never holds one)."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
Pt valueSubclass: #Pt3 instanceVariableNames: 'z'.
Pt class >> make
  ^ super basicNew
Pt3 class >> make
  ^ super basicNew
{ [Pt make] on: Error do: [:e | e messageText]. [Pt3 make] on: Error do: [:e | e messageText] }
