"EXPECT: #(true 0)"
"Explicit-state spec §5.3, addendum A6 (review focus 1): a non-local return
 out of initialize to an outer home (a block received as a field) leaves the
 initializer and nothing is born: the class-side counter bumped at the end
 of initialize stays 0, and the method that made the block answers."
Object valueSubclass: #Span
  instanceVariableNames: 'low high'
  classVariableNames: 'Births'.

Span class >> noteBirth
  Births := (Births ifNil: [0]) + 1

Span class >> births
  ^ Births ifNil: [0]

Span >> initialize
  low value.
  Span noteBirth

Object subclass: #Probe.

Probe >> run
  Span low: [^ #escaped] high: 1.
  ^ #notReached

{ Probe new run == #escaped. Span births }
