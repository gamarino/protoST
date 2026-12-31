"EXPECT: #('nil->nil' true 7 true true 9 true 1)"
"Addendum §5.4 (D77): Association new is a class-side primitive (Task 18;
 it was a Smalltalk method with super new). Sent to Association itself it
 answers an immutable nil -> nil, which refuses a write. Sent to a user
 subclass it answers an ordinary mutable instance of that subclass and sends
 initialize once, as Object class >> new does; a subclass's own class-side
 new that runs super new keeps working; and a subclass with constants gets
 the end-of-construction check from its generated new."
Association subclass: #Slot instanceVariableNames: 'count'.
Slot >> initialize  count := (count ifNil: [0]) + 1. self value: 7.
Slot >> count ^ count.
Association subclass: #Slot2 instanceVariableNames: ''.
Slot2 class >> new  ^ super new key: #k value: 9; yourself.
Association subclass: #Slot3 constantNames: 'c'.
Slot3 >> initialize  c := 1.
Slot3 >> c ^ c.
| s t u |
s := Slot new.
t := Slot2 new.
u := Slot3 new.
{ Association new printString.
  [Association new value: 2. false] on: ModificationForbidden do: [:e | e messageText includesSubstring: 'withValue:'].
  s value.
  s class == Slot.
  (s value: 8; value) = 8.
  t value.
  s count = 1.
  u c }
