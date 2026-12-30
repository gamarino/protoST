"EXPECT: #(true true true)"
"The private diagnostics of the explicit-state II acceptance
 (docs/debugging.md, Counting mutables): both answer an Integer, the handle
 count is not -1 (a truncated scan), and making an object raises the birth
 count."
| b |
b := Smalltalk __mutableBirthCount.
Object new.
{ Smalltalk __mutableHandleCount isInteger.
  Smalltalk __mutableHandleCount >= 0.
  Smalltalk __mutableBirthCount > b }.
