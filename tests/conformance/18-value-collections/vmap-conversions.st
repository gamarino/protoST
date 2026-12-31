"EXPECT: #(1 Dictionary true 1)"
"Addendum §4.8: asValueMap shares a Dictionary's map (a later at:put: on the
 Dictionary never reaches the value); asDictionary answers a Dictionary; a
 ValueMap converted to one answers itself; a collection of Associations
 converts too."
| d v |
d := Dictionary new at: #a put: 1; yourself.
v := d asValueMap.
d at: #a put: 2.
{ v at: #a. v asDictionary class. v asValueMap == v. ({ #x -> 1 } asValueMap) at: #x }
