"EXPECT: #(8 8)"
"Addendum §4.4: ValueSequence has with: up to eight keywords, enough for a
 seven-slot record without a brace literal (which would make a mutable Array
 first)."
| s |
s := ValueSequence with: 1 with: 2 with: 3 with: 4 with: 5 with: 6 with: 7 with: 8.
{ s size. s at: 8 }
