"EXPECT: #(false false true false)"
"Addendum §4.7: a ValueMap is equal only to a ValueMap (a Dictionary with the
 same entries is not one, either way round); a different value at one key
 makes two maps unequal."
| d m |
d := Dictionary new at: #a put: 1; at: #b put: 2; yourself.
m := ValueMap withAll: d.
{ m = d. d = m. m = d asValueMap. m = (m withAt: #b put: 3) }
