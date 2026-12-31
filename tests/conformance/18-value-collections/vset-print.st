"EXPECT: a ValueSet(1)"
"Addendum §4.9: a ValueSet prints in the style of Set (one element, so the
 unspecified hashed order cannot matter; the runner shows a String result
 without its quotes)."
(ValueSet with: 1) printString
