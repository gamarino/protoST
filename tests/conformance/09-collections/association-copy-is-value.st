"EXPECT: #(true true true true true true true true #(1 2) true)"
"Addendum §5.4 (D77), as D74 / D75: a copy of an Association is the value
 itself. copy and shallowCopy answer the receiver, deepCopy answers a new
 immutable Association of the deep copies, every one refuses a write, and a
 thousand copies make no mutable (within the slack of 16). A mutable
 instance of a user subclass keeps the ordinary copy, which it writes.
 Control: a thousand copies of that mutable instance count at least 1 000
 births."
| a b0 b1 b2 r refused s |
Association subclass: #Slot instanceVariableNames: ''.
a := 1 -> 2.
refused := [:block | [block value. false] on: ModificationForbidden do: [:e | e messageText includesSubstring: 'withValue:']].
b0 := Smalltalk __mutableBirthCount.
1 to: 1000 do: [:i | r := a copy. r := a shallowCopy. r := a deepCopy].
b1 := Smalltalk __mutableBirthCount.
s := Slot new key: 1 value: 2.
b2 := Smalltalk __mutableBirthCount.
1 to: 1000 do: [:i | r := s copy].
b2 := Smalltalk __mutableBirthCount - b2.
{ a copy == a. a shallowCopy == a.
  refused value: [a copy value: 9].
  refused value: [a shallowCopy value: 9].
  refused value: [a deepCopy value: 9].
  a deepCopy = a.
  b1 - b0 <= 16. b2 >= 1000.
  { a key. a value }.
  (s copy value: 3; yourself) value = 3 & (s value = 2) }
