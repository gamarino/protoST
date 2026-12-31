"EXPECT: 1"
"Explicit-state spec §5.4, conformance 41: a Dictionary argument gives its
 entries as the field -> value pairs, and a String key names a field as a
 Symbol key does."
Object valueSubclass: #Bounds instanceVariableNames: 'low high'.
| b |
b := Bounds low: 0 high: 3.
(b withAll: (Dictionary new at: 'low' put: 1; yourself)) low
