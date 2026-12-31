"EXPECT: #(true true true)"
"Explicit-state spec §5.4, conformance 40: withAll: with an empty collection,
 or with pairs whose values are identical to the current ones, answers the
 receiver; nothing is born."
Object valueSubclass: #Bounds instanceVariableNames: 'low high'.
| b |
b := Bounds low: 0 high: 3.
{ (b withAll: #()) == b.
  (b withAll: { #low -> b low }) == b.
  (b withAll: (OrderedCollection new add: #low -> 0; add: #high -> 3; yourself)) == b }
