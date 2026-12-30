"EXPECT: 5"
"Addendum A13: a value's withAll: takes a ValueMap, read through protoCore's
 hashed helper, as it takes a Dictionary."
Object valueSubclass: #Bounds instanceVariableNames: 'low high'.
| b |
b := Bounds low: 0 high: 3.
(b withAll: ((ValueMap new withAt: #low put: 1) withAt: #high put: 5)) high
