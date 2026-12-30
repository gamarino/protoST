"EXPECT: #(false Set true 2 #(1 2 3) ValueSet)"
"Addendum §4.8: asValueSet shares a Set's map (a later add: on the Set never
 reaches the value); asSet answers a new mutable Set; a ValueSet converted to
 one answers itself; any other collection is read, deduplicated."
| set v w |
set := Set withAll: #(1 2).
v := set asValueSet.
set add: 3.
w := v asSet.
w add: 4.
{ v includes: 3. w class. v asValueSet == v. v size.
  #(3 1 2 1) asValueSet asArray asSortedCollection asArray.
  (1 to: 3) asValueSet class }
