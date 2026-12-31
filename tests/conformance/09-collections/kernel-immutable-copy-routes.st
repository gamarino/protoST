"EXPECT: #(true 'ro' true 'ro' true true true true true true 'ro' #(2 5) #(2 5))"
"0.20.1, S59: the other kernel objects born immutable (the native Interval,
 an Association, the value collections) have no writable copy either. A
 super send from an extension method of the class skips the kernel's own
 shallowCopy and reaches Object's, which in 0.20.0 answered a writable copy.
 Now it answers the receiver itself, and so does Object's deepCopy reached
 the same way (these classes declare no instance variable, so the
 copy-with-values primitive has nothing to replace). A mutable instance of
 such a class keeps its ordinary copy: an Association made by newChild (the
 documented deviation D81: a class-side super send to basicNew answers
 nil -> nil since S61's fix, kernel-immutable-basicnew-routes.st), and an
 instance of a program's subclass."
Interval >> rawCopyI
  ^ super shallowCopy
Association >> rawCopyA
  ^ super shallowCopy
Association >> rawDeepA
  ^ super deepCopy
ValueSequence >> rawCopyV
  ^ super shallowCopy
ValueMap >> rawCopyM
  ^ super shallowCopy
ValueSet >> rawCopyS
  ^ super shallowCopy
Association subclass: #Slot.
| w i a m s c mc vs vm vt |
w := [:o :k | [o instVarNamed: k put: 99. #written] on: ModificationForbidden do: [:e | #ro]].
i := 1 to: 5.
a := 1 -> 2.
m := Association newChild.
m key: 1 value: 2.
s := Slot new key: 1 value: 2.
c := s rawCopyA. c value: 5.
mc := m rawCopyA. mc value: 5.
vs := ValueSequence with: 1.
vm := ValueMap new withAt: 1 put: 2.
vt := ValueSet with: 1.
{ i rawCopyI == i. w value: i rawCopyI value: 'zork'.
  a rawCopyA == a. w value: a rawCopyA value: 'key'.
  a rawDeepA == a.
  vs rawCopyV == vs. vm rawCopyM == vm. vt rawCopyS == vt.
  mc ~~ m. c ~~ s.
  ([a value: 7. #written] on: ModificationForbidden do: [:e | #ro]).
  {m value. mc value}. {s value. c value} }
