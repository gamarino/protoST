"EXPECT: #(true #(1 2 3))"
"Addendum §5.3, §7 (VC4, D76): the full refusal text of at:put: on a literal
 array, and a bound literal is unchanged after a refused write."
| a text |
text := [#(1 2 3) at: 1 put: 9. nil] on: ModificationForbidden do: [:e | e messageText].
a := #(1 2 3).
[a at: 1 put: 9] on: ModificationForbidden do: [:e | ].
{ text = 'a literal Array is read-only: at:put: cannot change it; send copy for a writable Array'. a }
