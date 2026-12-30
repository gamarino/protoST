"EXPECT: #(true false true)"
"Explicit-state spec §6.8, §11, conformance 103: instVarIsSet: on a value is
 true for a field given a value, false for a field given nil, and true for a
 derived field that initialize computed."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
Object valueSubclass: #Rect instanceVariableNames: 'width height' derivedNames: 'area'.
Rect >> initialize
  area := width * height.

{ (Pt x: 1 y: nil) instVarIsSet: #x. (Pt x: 1 y: nil) instVarIsSet: #y. (Rect width: 2 height: 3) instVarIsSet: #area }
