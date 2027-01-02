"EXPECT: #('3@4' true true true true true '7@4' '3@9' true true true 'dnu' 'Point is a value class: make one with x:y:' 'Point is a value class: subclass it with valueSubclass:' #(true true true) '4@6' true)"
"0.20.2 (D84, STATUS S68, maintainer decision of 2027-01-02): Point is a
 value class. x @ y, the generated constructor x:y: and the arithmetic
 make Points born complete; a reflective write signals
 ModificationForbidden and writes nothing; copy and shallowCopy answer the
 receiver; withX: and withY: answer new Points; = and hash keep their
 answers (a subclass's instance equals a Point with the same coordinates,
 both ways); setX:y: is removed; new and subclass: are refused, and a
 subclass is declared with valueSubclass:, whose instances the inherited
 arithmetic builds as Points."
Point valueSubclass: #Pin instanceVariableNames: 'label'.
| p refused pin |
refused := [:block | [block value. false] on: ModificationForbidden do: [:e | true]].
p := 3 @ 4.
pin := Pin x: 3 y: 4 label: 'a'.
{ p printString.
  p class isValueClass.
  refused value: [p instVarAt: 1 put: 9].
  refused value: [p instVarNamed: 'y' put: 9].
  refused value: [(p + 1) instVarAt: 2 put: 9].
  p copy == p and: [p shallowCopy == p].
  (p withX: 7) printString.
  (p withY: 9) printString.
  p = (Point x: 3 y: 4) and: [p hash = (3 @ 4) hash].
  p = pin and: [pin = p].
  (Set new add: p; add: (3 @ 4); yourself) size = 1.
  [p setX: 1 y: 2] on: MessageNotUnderstood do: [:e | 'dnu'].
  [Point new] on: Error do: [:e | e messageText].
  [Point subclass: #P9 instanceVariableNames: 'z'] on: Error do: [:e | e messageText].
  { (pin withLabel: 'b') label = 'b'. (pin withX: 5) x = 5. refused value: [pin instVarAt: 3 put: 'c'] }.
  (pin + (1 @ 2)) printString.
  ((1 @ 2) dist: (4 @ 6)) = 5.0 }
