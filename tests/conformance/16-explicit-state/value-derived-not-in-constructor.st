"EXPECT: true"
"Explicit-state spec §5.2, conformance 6: a derived field is not a keyword of
 the constructor, so a constructor naming it is not understood. The answer is
 compared with #mnu, not printed: a Symbol of six bytes or fewer prints as a
 String (STATUS D35)."
Object valueSubclass: #Rect instanceVariableNames: 'width height' derivedNames: 'area'.
([Rect width: 1 height: 2 area: 3] on: MessageNotUnderstood do: [:e | #mnu]) == #mnu
