"EXPECT: #('Bounds: low 5 > high 3' 10 1)"
"Explicit-state spec §5.4, conformance 35: chained withX: passes through the
 intermediate value 5..3, which breaks the invariant; withAll: changes both
 fields in one birth, validated once over the final values. The class-side
 counter, bumped by initialize, grows by exactly one for the withAll:."
Object valueSubclass: #Bounds
  instanceVariableNames: 'low high'
  classVariableNames: 'Births'.

Bounds class >> noteBirth
  Births := (Births ifNil: [0]) + 1

Bounds class >> births
  ^ Births ifNil: [0]

Bounds >> initialize
  low <= high ifFalse: [
    ^ InvalidArgument signal: 'Bounds: low ' , low printString , ' > high ' , high printString].
  Bounds noteBirth

| b chained before high |
b := Bounds low: 0 high: 3.
chained := [(b withLow: 5) withHigh: 10] on: InvalidArgument do: [:e | e messageText].
before := Bounds births.
high := (b withAll: { #low -> 5. #high -> 10 }) high.
{ chained. high. Bounds births - before }
