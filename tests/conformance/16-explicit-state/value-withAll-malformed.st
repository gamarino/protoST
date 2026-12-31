"EXPECT: #('withAll: expects field -> value Associations, not 3' 'withAll: expects field -> value Associations, not 3' 'withAll: expects field -> value Associations, not nil')"
"Explicit-state spec §5.4, §12, conformance 39: V17, an element that is not
 an Association ({ 3 }), and an argument that is not a collection (3, nil)."
Object valueSubclass: #Bounds instanceVariableNames: 'low high'.
| b refuse |
b := Bounds low: 0 high: 3.
refuse := [:arg | [b withAll: arg] on: InvalidArgument do: [:e | e messageText]].
{ refuse value: { 3 }. refuse value: 3. refuse value: nil }
