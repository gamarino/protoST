"EXPECT: #(1 2 1 false 3)"
"Addendum §4.5: every ValueMap update answers a new map; the receiver never
 changes."
| m n o |
m := ValueMap new withAt: #a put: 1.
n := m withAt: #b put: 2.
o := n withoutKey: #a.
{ m size. n size. o size. (o includesKey: #a). ((m withAll: { #c -> 3 }) at: #c) }
