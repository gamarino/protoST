"EXPECT: #(#(true true true true true) #(true true true true true) #(true true true true true) #(true true true true true) #(true true true true true) #(true true true true true) #(true true true true true) #(true true true true true) #(true true true true true) #(true true true true true) '(nil/nil)' true 'a Fraction is made of an Integer numerator and a non-zero Integer denominator' '__immutableNumerator:denominator: builds only a Fraction, not SmallInteger; send numerator:denominator:' #(true true true true true true true true) '(1/2)')"
"0.20.2 (D84, STATUS S69): a Fraction is born immutable. The kernel marks
 Fraction, as it marks NumericInterval, and every Fraction comes from the
 private one-step birth __immutableNumerator:denominator:: the reducing
 constructor, every inexact division (Integer /, Fraction arithmetic, the
 reverse operands' n/1 carrier), Float asExactFraction, a Fraction range's
 elements and the results of collect: on it, a program subclass's birth,
 and the private copy with replaced parts (__copyWithInstVarValues:). Each row, for a Fraction from one route: a reflective
 write (instVarAt:put:, instVarNamed:put:) signals ModificationForbidden and
 writes nothing, copy, shallowCopy and deepCopy answer the receiver (a
 number, as an Integer), and the printString is unchanged.
 basicNew answers an immutable Fraction without parts; the birth refuses a
 zero or non-Integer part and a class that is not a Fraction. Hash and =
 agree across the numeric tower, as before: 1/2 with 0.5 and the Decimal
 0.5, an unreduced 8/2 with 4, and the reverse order."
Fraction subclass: #Third instanceVariableNames: ''.
| refused probe r c d half |
d := Import from: 'decimal'.
refused := [:block | [block value. false] on: ModificationForbidden do: [:e | true]].
probe := [:v | | before |
  before := v printString.
  { refused value: [v instVarAt: 1 put: 7].
    refused value: [v instVarNamed: 'denominator' put: 7].
    v copy == v and: [v shallowCopy == v].
    v deepCopy == v.
    v printString = before and: [v isFraction] } ].
r := (1/2) to: 3.
c := r collect: [:x | x + (1/3)].
half := 1/2.
{ probe value: half.
  probe value: (2/3) + (1/6).
  probe value: (1/3) * (3/5).
  probe value: 3 / (2/5).
  probe value: 0.1 asExactFraction.
  probe value: (r at: 2).
  probe value: (c at: 2).
  probe value: (half __copyWithInstVarValues: {3. 4}).
  probe value: (Third numerator: 2 denominator: 6).
  probe value: (Fraction __immutableNumerator: 8 denominator: 2).
  Fraction basicNew printString.
  refused value: [Fraction basicNew instVarAt: 1 put: 1].
  [Fraction __immutableNumerator: 1 denominator: 0] on: Error do: [:e | e messageText].
  [3 class __immutableNumerator: 1 denominator: 2] on: Error do: [:e | e messageText].
  { half = 0.5. 0.5 = half. half hash = 0.5 hash.
    half = (d Decimal fromString: '0.5'). half hash = (d Decimal fromString: '0.5') hash.
    (Fraction __immutableNumerator: 8 denominator: 2) = 4.
    (Fraction __immutableNumerator: 8 denominator: 2) hash = 4 hash.
    (Set new add: half; add: 0.5; add: (Fraction __immutableNumerator: 2 denominator: 4); yourself) size = 1 }.
  half printString }
