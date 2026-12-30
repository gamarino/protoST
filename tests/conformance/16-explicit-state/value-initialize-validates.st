"EXPECT: #('Span: low and high are numbers' 0)"
"Explicit-state spec §5.3, conformance 3: initialize of a value class runs
 before birth and validates the received fields. A bad argument signals the
 program's error and nothing is born: the class-side counter that the
 initializer bumps only after its validation stays 0."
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

{ [Span low: 1 high: 'x'] on: InvalidArgument do: [:e | e messageText]. Span births }
