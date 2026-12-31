"EXPECT: #('withY: is a generated update of the value class Pt and cannot be redefined; give your method another name (line 4)' 'withAll: is a generated update of the value class Pt and cannot be redefined; give your method another name (line 4)' 5)"
"Explicit-state spec §5.2, V8, conformance 27, the install-time path for
 withX: and withAll:: a value class built by the message form with an
 expression receiver is not wholly in the compiler's view, so
 __installMethod:as: refuses the redefinitions when they are installed. The
 refused methods are in helper modules, so the refusals are caught here.
 The generated withY: still works afterwards."
(Object yourself) valueSubclass: #Pt instanceVariableNames: 'x y'.
| refuse |
refuse := [:module | [Import from: module. 'installed'] on: Error do: [:e | e messageText]].
{ refuse value: '_value_redefine_withy'. refuse value: '_value_redefine_withall'. ((Pt x: 1 y: 2) withY: 5) y }
