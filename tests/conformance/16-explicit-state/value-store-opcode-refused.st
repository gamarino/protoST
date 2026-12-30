"EXPECT: #('Pt is a value class: its field ''x'' is fixed at birth; nothing was written' 'Pt is a value class: its field ''x'' is fixed at birth; nothing was written' 1 2)"
"Explicit-state spec §5.6, §12 V13: the store opcodes on a value signal
 ModificationForbidden with the V13 text. The compiler refuses an
 assignment to a field outside initialize (V12), so the route of
 store-immutable-receiver-is-modification-forbidden.st is taken: a real
 block made in a method of M, whose argument stands for the method's self
 slot, is installed on Pt with the private __installMethod:as: and sent to
 a value. setX reaches STORE_INSTVAR; setXY assigns a run of two
 variables, which reaches IVAR_GROUP and IVAR_GROUP_END (the run is refused
 whole and the text names its first variable). Nothing is written."
Object subclass: #M instanceVariableNames: 'x y'.
M >> grabOne
  ^ [:ignored | x := 9]
M >> grabRun
  ^ [:ignored | x := 9. y := 8. nil]
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
| p caught |
Pt __installMethod: M new grabOne as: #setX.
Pt __installMethod: M new grabRun as: #setXY.
p := Pt x: 1 y: 2.
caught := [:block | block on: ModificationForbidden do: [:e | e messageText]].
{ caught value: [p setX]. caught value: [p setXY]. p x. p y }
