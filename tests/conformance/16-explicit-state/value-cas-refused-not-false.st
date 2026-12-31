"EXPECT: #(true true 1)"
"Explicit-state spec §5.6, §11, conformance 14: compareAndSet:from:to: and
 update:with: on a value signal ModificationForbidden (V13) and never answer
 false: a retry loop would spin for ever on a write that can never succeed.
 The CAS names the value's current field value, so a writable receiver would
 win it. The handler answers #mf; the answers are compared with == because a
 Symbol of six bytes or fewer prints as a String (STATUS D35)."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
| p r1 r2 |
p := Pt x: 1 y: 2.
r1 := [p compareAndSet: #x from: 1 to: 2] on: ModificationForbidden do: [:e | #mf].
r2 := [p update: #x with: [:v | v + 1]] on: ModificationForbidden do: [:e | #mf].
{ r1 == #mf. r2 == #mf. p x }
