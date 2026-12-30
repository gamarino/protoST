"EXPECT: #('withAll: names the field ''low'' of Bounds twice' 'withAll: names the field ''low'' of Bounds twice' 'withAll: names the field ''high'' of Bounds twice')"
"Explicit-state spec §5.4, §12, conformance 38: V16, a field named twice in
 one withAll:, with two values, with the same value twice, and once as a
 Symbol and once as a String (one name, STATUS D35)."
Object valueSubclass: #Bounds instanceVariableNames: 'low high'.
| b refuse |
b := Bounds low: 0 high: 3.
refuse := [:pairs | [b withAll: pairs] on: InvalidArgument do: [:e | e messageText]].
{ refuse value: { #low -> 1. #low -> 2 }.
  refuse value: { #low -> 1. #low -> 1 }.
  refuse value: { #high -> 4. 'high' -> 4 } }
