"EXPECT-ERROR: cannot assign to the field 'area' of the value class Rect: a value is complete at birth; initialize derives it (line 9)"
"Explicit-state spec §5.5, V12 (the derived-field variant, added in
 implementation, Task 5): a derived field has no withX: update, so the
 refusal of an assignment to it names initialize, which derives it."
Object valueSubclass: #Rect
  instanceVariableNames: 'width height' derivedNames: 'area'.

Rect >> resetArea
  area := 0

(Rect width: 3 height: 4) resetArea
