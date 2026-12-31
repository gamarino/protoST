"EXPECT: #(true true)"
"Addendum §4.5, identity rule: adding a present element or removing an
 absent one answers the receiver."
| s |
s := ValueSet withAll: #(1 2).
{ (s with: 1) == s. (s without: 99) == s }
