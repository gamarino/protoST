"EXPECT: #('nil->nil' true true 5)"
"Addendum §5.4 (D77), as D75 (ValueSequence basicNew): Association basicNew,
 sent to Association itself, answers an immutable Association (nil -> nil),
 which refuses a write; a user subclass's basicNew makes an ordinary mutable
 instance, which it writes."
| s |
Association subclass: #Slot instanceVariableNames: ''.
s := Slot basicNew.
s value: 5.
{ Association basicNew printString.
  [Association basicNew key: 1 value: 2. false] on: ModificationForbidden do: [:e | e messageText includesSubstring: 'answer a new one with ->'].
  s class == Slot.
  s value }
