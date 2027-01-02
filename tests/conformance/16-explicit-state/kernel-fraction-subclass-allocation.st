"EXPECT: #(#('F2' true true '(nil/nil)') #('F2' true true '(nil/nil)') #('F2' true true '(nil/nil)') #('F2' true true '(nil/nil)') #('FM' true true '(nil/nil)') #('F2' true true '(1/4)') 'FE makes only immutable instances: signal and a constant constructor, which fill a new instance, make none' 'F3 inherits from Fraction and cannot declare instance variables (unit): a Fraction is born immutable with its numerator and denominator only (D84); hold other state in another object' 'FM3 inherits from Fraction and cannot declare instance variables (u): a Fraction is born immutable with its numerator and denominator only (D84); hold other state in another object' false false '(1/4)' 'written' 'refused')"
"0.20.2 (D84, STATUS S69, fix round 2; the 0.20.1 String rule of S60 and
 S64 applied to Fraction): a class that inherits from the kernel's
 Fraction, a program's subclass or a class given Fraction as a mixin, holds
 no instance template, so every allocation route (basicNew, new, perform:
 #basicNew, a class-side super basicNew) answers an immutable Fraction of
 that class without parts, and a write into it is refused. Before the fix
 (8969965) F2 basicNew was a mutable instance that two writes made the
 working number 1/4 and a third changed to 3/4 under whoever held it. The
 allocators that fill a new instance (signal: of a class composed with
 Exception) refuse such a class as they refuse a marked kernel class (S64),
 and a class inheriting from Fraction that declares instance variables of
 its own is refused at declaration: the birth holds the two parts only.
 Each row: the class, a write by instVarNamed:put: refused, one by
 instVarAt:put: refused, the printString. The births by the constructor
 stay immutable. The last element is the reviewer's probe: on 8969965 it
 answered #('(1/2)' '(3/4)'). newChild, the prototype derivation a class declaration
 sends, keeps its D81 exception: it answers a child the declaration fills
 (the elements before the last)."
Fraction subclass: #F2.
F2 class >> fresh
  ^ super basicNew.
Object subclass: #FM uses: {Fraction}.
Fraction subclass: #FE uses: {Error}.
| refused probe decl child |
refused := [:block | [block value. false] on: ModificationForbidden do: [:e | true]].
probe := [:v | { v class name.
  refused value: [v instVarNamed: 'numerator' put: 1. v instVarNamed: 'denominator' put: 4].
  refused value: [v instVarAt: 1 put: 3].
  v printString } ].
decl := [:block | [block value. 'declared'] on: Error do: [:e | e messageText]].
child := F2 newChild.
child instVarNamed: 'numerator' put: 1.
child instVarNamed: 'denominator' put: 4.
{ probe value: F2 basicNew.
  probe value: F2 new.
  probe value: (F2 perform: #basicNew).
  probe value: F2 fresh.
  probe value: FM basicNew.
  probe value: (F2 numerator: 2 denominator: 8).
  [FE signal: 'x'. 'made'] on: Error do: [:e | e messageText].
  decl value: [Fraction subclass: #F3 instanceVariableNames: 'unit'].
  decl value: [Object subclass: #FM3 instanceVariableNames: 'u' uses: {Fraction}].
  Smalltalk includesKey: #F3.
  Smalltalk includesKey: #FM3.
  child printString.
  [child instVarNamed: 'numerator' put: 3. 'written'] on: ModificationForbidden do: [:e | 'refused'].
  [| g first |
    g := F2 basicNew.
    g instVarNamed: 'numerator' put: 1. g instVarNamed: 'denominator' put: 4.
    first := (g + (1/4)) printString.
    g instVarNamed: 'numerator' put: 3.
    {first. g printString}] on: ModificationForbidden do: [:e | 'refused'] }
