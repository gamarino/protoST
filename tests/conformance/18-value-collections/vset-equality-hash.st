"EXPECT: #(true true false false true)"
"Addendum §4.7: two sets with the same elements are = and have the same hash
 whatever their insertion order; a ValueSet is not equal to a Set."
| a b |
a := ValueSet new.
1 to: 20 do: [:i | a := a with: i].
b := ValueSet new.
20 to: 1 by: -1 do: [:i | b := b with: i].
{ a = b. a hash = b hash. a == b. a = (Set withAll: (1 to: 20)). a = (Set withAll: (1 to: 20)) asValueSet }
