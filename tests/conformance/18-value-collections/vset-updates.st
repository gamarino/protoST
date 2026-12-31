"EXPECT: #(3 1 2 true)"
"Addendum §4.5: every ValueSet update answers a new set; the receiver never
 changes."
| s |
s := ValueSet withAll: #(1 2).
{ (s with: 3) size. (s without: 1) size. s size. ((s withAll: #(5 6)) includes: 6) }
