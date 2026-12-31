"EXPECT: #(0 true true #(3 1 2))"
"Addendum §5.3 (VC4, D76), final review of 0.20.0 (A M6): sort: on a
 literal Array is refused before the sort runs, so the comparison block never
 runs and none of its side effects happen (up to the review the block ran on
 every comparison and the refusal came after it). The refusal texts of sort:
 and sort are the VC4 text of the other literal writers, and the literal is
 unchanged."
| calls text1 text2 a |
calls := 0.
text1 := [#(3 1 2) sort: [:x :y | calls := calls + 1. x <= y]. nil]
  on: ModificationForbidden do: [:e | e messageText].
text2 := [#(3 1 2) sort. nil] on: ModificationForbidden do: [:e | e messageText].
a := #(3 1 2).
[a sort] on: ModificationForbidden do: [:e | ].
{ calls.
  text1 = 'a literal Array is read-only: sort: cannot change it; send copy for a writable Array'.
  text2 = 'a literal Array is read-only: sort cannot change it; send copy for a writable Array'.
  a }
