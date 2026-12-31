"EXPECT: #(true true #('x' 'y'))"
"Explicit-state spec §11, addendum A12, conformance 32: Pt isValueClass,
 Pt instVarModifierOf: #x is #field, and instVarNames lists the fields. The
 modifier is compared with == because a Symbol of six bytes or fewer prints
 as a String (STATUS D35). value-reflection-declaration.st asserts the same
 facts beside derived fields."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
{ Pt isValueClass. (Pt instVarModifierOf: #x) == #field. Pt instVarNames }
