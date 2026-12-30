"EXPECT: #('Span: low and high are numbers' 1)"
"Explicit-state spec §5.4, conformance 16: withX: is the receiver's class's
 constructor, so its initialize runs again and an invalid update signals the
 program's error. Nothing is born for it: the class-side counter, bumped by
 initialize after its validation, counts only the first value."
Object valueSubclass: #Span
  instanceVariableNames: 'low high'
  classVariableNames: 'Births'.

Span class >> noteBirth
  Births := (Births ifNil: [0]) + 1

Span class >> births
  ^ Births ifNil: [0]

Span >> initialize
  (low isNumber and: [high isNumber]) ifFalse: [
    ^ InvalidArgument signal: 'Span: low and high are numbers'].
  Span noteBirth

| s |
s := Span low: 1 high: 3.
{ [s withLow: 'a'] on: InvalidArgument do: [:e | e messageText]. Span births }
