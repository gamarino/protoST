"EXPECT: #('Bounds: low 5 > high 3' 0)"
"Explicit-state spec §5.4, conformance 43: a withAll: whose final values
 break the invariant signals, and nothing is born: the class-side counter,
 bumped by initialize after its validation, is unchanged."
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

| b before text |
b := Bounds low: 0 high: 3.
before := Bounds births.
text := [b withAll: { #low -> 5 }] on: InvalidArgument do: [:e | e messageText].
{ text. Bounds births - before }
