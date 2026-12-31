"EXPECT: #(true false true true #('x' 'y'))"
"Explicit-state spec §11 and addendum A12, the declaration half of conformance
 32: isValueClass, instVarModifierOf: answering #field for non-derived and
 derived fields alike, and instVarNames listing the fields. The modifiers
 are compared, not printed: a Symbol of six bytes or fewer prints as a String
 (STATUS D35)."
Object valueSubclass: #P instanceVariableNames: 'x y'.
Object valueSubclass: #R instanceVariableNames: 'width height' derivedNames: 'area'.
{ P isValueClass. Object isValueClass. (P instVarModifierOf: #x) == #field. (R instVarModifierOf: #area) == #field. P instVarNames } printNl.
