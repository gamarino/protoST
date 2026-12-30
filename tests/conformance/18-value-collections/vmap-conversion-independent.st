"EXPECT: #(1 3 2 1)"
"Addendum §4.8: a Dictionary made by asDictionary shares the map, yet a write
 into it replaces its own map and never reaches the value, nor the
 Dictionary the value came from."
| d v w |
d := Dictionary new at: #a put: 1; yourself.
v := d asValueMap.
d at: #a put: 2.
w := v asDictionary.
w at: #a put: 3.
{ v at: #a. w at: #a. d at: #a. w size }
