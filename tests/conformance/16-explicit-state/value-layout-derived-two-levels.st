"EXPECT: #(1 2 3 4 nil nil nil)"
"Addendum A2, with derived fields at two levels and a third class: each
 argument lands in its own field, and every derived field stays unset."
Object valueSubclass: #A instanceVariableNames: 'a1 a2' derivedNames: 'ad'.
A valueSubclass: #B instanceVariableNames: 'b1' derivedNames: 'bd'.
B valueSubclass: #C instanceVariableNames: 'c1' derivedNames: 'cd'.
| c |
c := C a1: 1 a2: 2 b1: 3 c1: 4.
{ c a1. c a2. c b1. c c1. c ad. c bd. c cd }
