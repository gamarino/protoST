"EXPECT: #('withAll: ''area'' is a derived field of Rect; initialize computes it')"
"Explicit-state spec §5.4, §12, conformance 37: V15, a withAll: key that
 names a derived field: derived fields are computed by initialize, never
 given."
Object valueSubclass: #Rect
  instanceVariableNames: 'width height'
  derivedNames: 'area'.

Rect >> initialize
  area := width * height.

{ [(Rect width: 3 height: 4) withAll: { #area -> 1 }] on: InvalidArgument do: [:e | e messageText] }
