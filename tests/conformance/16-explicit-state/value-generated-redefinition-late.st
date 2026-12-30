"EXPECT: #('x:y: is the generated constructor of the value class Pt and cannot be redefined; give your constructor another name (line 4)' 2)"
"Explicit-state spec §5.2, V8, conformance 27, the install-time path: a value
 class built by the message form with an expression receiver is not wholly in
 the compiler's view, so __installClassMethod:as: refuses the redefinition
 when it is installed. The refused method is in a helper module, so the
 refusal is caught here. The generated constructor still works afterwards."
(Object yourself) valueSubclass: #Pt instanceVariableNames: 'x y'.
| refused |
refused := [Import from: '_value_redefine_pt'. 'installed'] on: Error do: [:e | e messageText].
{ refused. (Pt x: 1 y: 2) y }
