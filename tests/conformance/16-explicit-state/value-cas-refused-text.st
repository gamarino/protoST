"EXPECT: #('Pt is a value class: its field ''y'' is fixed at birth; nothing was written' 'Pt is a value class: its field ''x'' is fixed at birth; nothing was written' 'Pt is a value class: its field ''x'' is fixed at birth; nothing was written')"
"Explicit-state spec §12 V13: the CAS messages on a value signal the V13
 text, whether or not the expected value matches (a lost race is never
 reported for a receiver that cannot be written)."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
| p |
p := Pt x: 1 y: 2.
{ [p compareAndSet: #y from: 2 to: 5] on: ModificationForbidden do: [:e | e messageText].
  [p compareAndSet: #x from: 7 to: 5] on: ModificationForbidden do: [:e | e messageText].
  [p update: #x with: [:v | v + 1]] on: ModificationForbidden do: [:e | e messageText] }
