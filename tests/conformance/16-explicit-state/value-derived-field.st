"EXPECT: 12"
"Explicit-state spec §5.3, conformance 5: a derived field is not received by
 the constructor; initialize computes it before birth."
Object valueSubclass: #Rect
  instanceVariableNames: 'width height'
  derivedNames: 'area'.

Rect >> initialize
  area := width * height.

(Rect width: 3 height: 4) area
