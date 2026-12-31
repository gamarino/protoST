"EXPECT: #(true true true)"
"Addendum §4.5, identity rule: an update that changes nothing answers the
 receiver."
| m |
m := ValueMap new withAt: #a put: 1.
{ (m withAt: #a put: (m at: #a)) == m.
  (m withoutKey: #zz) == m.
  (m withAll: #()) == m }
