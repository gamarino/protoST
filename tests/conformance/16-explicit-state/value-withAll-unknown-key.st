"EXPECT: #('withAll: Bounds has no field ''width''' 0)"
"Explicit-state spec §5.4, §12, conformance 36: V14, a withAll: key that
 names no field of the receiver's class. The check is made before anything
 runs: no initialize ran for it."
Object valueSubclass: #Bounds
  instanceVariableNames: 'low high'
  classVariableNames: 'Births'.

Bounds class >> noteBirth
  Births := (Births ifNil: [0]) + 1

Bounds class >> births
  ^ Births ifNil: [0]

Bounds >> initialize
  Bounds noteBirth

| b before text |
b := Bounds low: 0 high: 3.
before := Bounds births.
text := [b withAll: { #low -> 1. #width -> 3 }] on: InvalidArgument do: [:e | e messageText].
{ text. Bounds births - before }
