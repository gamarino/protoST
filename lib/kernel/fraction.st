"Kernel: Fraction. Integer / Integer answers an exact, reduced Fraction when
 the division is not exact; mixed arithmetic with Integers and Floats works in
 both directions (the native primitives ask a Fraction argument to adapt the
 receiver: adaptToNumber:andSend:)."

"A Fraction is born immutable (0.20.2, D84): the kernel marks the class, as
 it marks NumericInterval, and every Fraction is made in one step by the
 private primitive __immutableNumerator:denominator:, which stores the two
 parts and reduces nothing. A reflective write signals ModificationForbidden,
 copy and shallowCopy answer the receiver, and basicNew answers an immutable
 Fraction without parts. (valueSubclass: cannot declare it: Number has a
 native representation, V18.) A class that inherits from Fraction (a
 program's subclass, a class given it as a mixin) declares no instance
 variables of its own (refused at declaration), its births go through the
 same primitive, and its basicNew answers an immutable Fraction of it
 without parts, as String's rule (LANGUAGE.md 12.4, STATUS D81)."
Number subclass: #Fraction instanceVariableNames: 'numerator denominator'.

"The reduced Fraction n/d, or the Integer when d divides n."
Fraction class >> numerator: n denominator: d
  | g num den |
  d = 0 ifTrue: [^ ZeroDivide new signal: 'ZeroDivide'].
  g := n gcd: d.
  num := n // g.
  den := d // g.
  den < 0 ifTrue: [num := num negated. den := den negated].
  den = 1 ifTrue: [^ num].
  ^ self __checkConstructed: (self __immutableNumerator: num denominator: den)
      selector: #numerator:denominator:.

"A Fraction is a number: shallowCopy (and so copy) and deepCopy answer the
 receiver, as an Integer's do. The kernel's mark answers so for a Fraction
 already; these methods answer so for a program subclass's instance too,
 whose class owns no mark."
Fraction >> shallowCopy
  ^ self.

Fraction >> deepCopy
  ^ self.

Fraction >> numerator
  ^ numerator.

Fraction >> denominator
  ^ denominator.

Fraction >> isFraction
  ^ true.

Fraction >> asFloat
  ^ numerator asFloat / denominator asFloat.

Fraction >> asFraction
  ^ self.

Fraction >> + aNumber
  aNumber isFloat ifTrue: [^ self asFloat + aNumber].
  aNumber isInteger ifTrue: [^ Fraction numerator: numerator + (aNumber * denominator) denominator: denominator].
  (self _isAdaptor: aNumber) ifTrue: [^ aNumber adaptToNumber: self andSend: #+].
  ^ Fraction numerator: (numerator * aNumber denominator) + (aNumber numerator * denominator)
      denominator: denominator * aNumber denominator.

Fraction >> - aNumber
  (self _isAdaptor: aNumber) ifTrue: [^ aNumber adaptToNumber: self andSend: #-].
  ^ self + aNumber negated.

Fraction >> * aNumber
  aNumber isFloat ifTrue: [^ self asFloat * aNumber].
  aNumber isInteger ifTrue: [^ Fraction numerator: numerator * aNumber denominator: denominator].
  (self _isAdaptor: aNumber) ifTrue: [^ aNumber adaptToNumber: self andSend: #*].
  ^ Fraction numerator: numerator * aNumber numerator denominator: denominator * aNumber denominator.

Fraction >> / aNumber
  aNumber isFloat ifTrue: [^ self asFloat / aNumber].
  aNumber isInteger ifTrue: [^ Fraction numerator: numerator denominator: denominator * aNumber].
  (self _isAdaptor: aNumber) ifTrue: [^ aNumber adaptToNumber: self andSend: #/].
  ^ Fraction numerator: numerator * aNumber denominator denominator: denominator * aNumber numerator.

Fraction >> // aNumber
  ^ (self / aNumber) floor.

Fraction >> \\ aNumber
  ^ self - ((self // aNumber) * aNumber).

Fraction >> negated
  ^ Fraction numerator: numerator negated denominator: denominator.

Fraction >> reciprocal
  ^ Fraction numerator: denominator denominator: numerator.

Fraction >> abs
  ^ numerator < 0 ifTrue: [self negated] ifFalse: [self].

"--- comparing ------------------------------------------------------------------
 Against a Fraction, an Integer of any size or a finite Float the order is
 exact and decided in one primitive call (__fractionCompare:by:, in
 src/primitives/fraction_prims.cpp): cross-multiplication, on machine words
 when every operand is a SmallInteger, and a Float taken as its exact value.
 No gcd, no intermediate Fraction, nothing rounds through Float; an
 unnormalized Fraction compares by its value. The primitive answers nil for
 the pairs it does not order (a NaN, a non-number, an adaptor such as a
 Decimal, an instance of another class); the general code after it decides
 those. Against NaN every ordering and = answer false and ~= answers true,
 as IEEE 754 and Pharo answer and as a Float does: <= and >= are the
 negations of > and <, so they answer false for a NaN before negating
 (S41)."

Fraction >> < aNumber
  (self __fractionCompare: aNumber by: #<) ifNotNil: [:answer | ^ answer].
  aNumber isFloat ifTrue: [^ self asFloat < aNumber].
  (self _isAdaptor: aNumber) ifTrue: [^ aNumber adaptToNumber: self andSend: #<].
  ^ (self - aNumber) numerator < 0.

Fraction >> > aNumber
  (self __fractionCompare: aNumber by: #>) ifNotNil: [:answer | ^ answer].
  ^ aNumber < self.

Fraction >> <= aNumber
  (self __fractionCompare: aNumber by: #<=) ifNotNil: [:answer | ^ answer].
  (aNumber isFloat and: [aNumber isNaN]) ifTrue: [^ false].
  ^ (self > aNumber) not.

Fraction >> >= aNumber
  (self __fractionCompare: aNumber by: #>=) ifNotNil: [:answer | ^ answer].
  (aNumber isFloat and: [aNumber isNaN]) ifTrue: [^ false].
  ^ (self < aNumber) not.

Fraction >> = aNumber
  (self __fractionCompare: aNumber by: #=) ifNotNil: [:answer | ^ answer].
  aNumber isNumber ifFalse: [
    ^ (self _isAdaptor: aNumber) and: [(aNumber adaptToNumber: self andSend: #=) == true]].
  "Exact, as in Pharo: (1/10) = 0.1 is false, (1/2) = 0.5 is true."
  aNumber isFloat ifTrue: [^ aNumber isFinite and: [self = aNumber asExactFraction]].
  aNumber isInteger ifTrue: [^ false].
  ^ numerator = aNumber numerator and: [denominator = aNumber denominator].

"An argument that is not a Number but adapts to one (a Decimal, from the
 decimal module): it answers the operation through adaptToNumber:andSend:,
 as it does for a native receiver (the numeric primitives ask it the same
 way). > , <= and >= reach it through <."
Number >> _isAdaptor: anObject
  ^ anObject isNumber not and: [anObject respondsTo: #adaptToNumber:andSend:].

Fraction >> hash
  "CPython's hash of a Fraction (R3), equal to the hash of every equal
   Integer, Float and Decimal: with P = 2^61 - 1, |numerator| * denominator^-1
   modulo P, with the numerator's sign; 314159 (the hash of infinity) when the
   denominator is a multiple of P and has no inverse; -1 becomes -2. P is
   prime, so the inverse is denominator^(P - 2) modulo P. The primitive
   (Integer >> __hashOver:) computes it on machine words."
  ^ numerator __hashOver: denominator.

Fraction >> truncated
  ^ numerator quo: denominator.

Fraction >> floor
  ^ numerator // denominator.

Fraction >> ceiling
  ^ (numerator + denominator - 1) // denominator.

Fraction >> rounded
  "Halves round away from zero, as in Pharo: (-1/2) rounded = -1."
  ^ (self + (self sign / 2)) truncated.

Fraction >> printOn: aStream
  aStream nextPut: $(; print: numerator; nextPut: $/; print: denominator; nextPut: $).

"Number has a native printString for native numbers; a Fraction prints
 through printOn: like any other object."
Fraction >> printString
  ^ String streamContents: [:s | self printOn: s].

Fraction >> displayString
  ^ numerator printString , '/' , denominator printString.

"Double dispatch from the native primitives: a native number op aFraction."
Fraction >> adaptToNumber: rcvr andSend: selector
  "Comparisons with a Float are exact; arithmetic with a Float is Float.
   A comparison with an Integer or a non-NaN Float is answered by the
   primitive, exactly; the rest by the code after it."
  (self __fractionCompareFrom: rcvr by: selector) ifNotNil: [:answer | ^ answer].
  (rcvr isFloat and: [#(#= #~= #< #> #<= #>=) includes: selector])
    ifTrue: [^ rcvr isFinite
      ifTrue: [rcvr asExactFraction perform: selector with: self]
      ifFalse: [rcvr asFloat perform: selector with: self asFloat]].
  rcvr isFloat ifTrue: [^ rcvr perform: selector with: self asFloat].
  ^ (Fraction __immutableNumerator: rcvr denominator: 1) perform: selector with: self.

Integer >> / aNumber
  aNumber isInteger ifTrue: [^ Fraction numerator: self denominator: aNumber].
  aNumber isFloat ifTrue: [^ self asFloat / aNumber].
  (self _isAdaptor: aNumber) ifTrue: [^ aNumber adaptToNumber: self andSend: #/].
  ^ (Fraction __immutableNumerator: self denominator: 1) / aNumber.

Integer >> numerator
  ^ self.

Integer >> denominator
  ^ 1.

Number >> isFraction
  ^ false.

Integer >> asFraction
  ^ self.

"--- the rest of the Number protocol for Fractions ----------------------------
 Fraction inherits the native number primitives through Number; each one that
 would read the Fraction as a native number is answered here instead: exactly
 where the result is rational, through asFloat where it is not."

Fraction >> ~= aNumber
  (self __fractionCompare: aNumber by: #~=) ifNotNil: [:answer | ^ answer].
  ^ (self = aNumber) not.

Fraction >> quo: aNumber
  ^ (self / aNumber) truncated.

Fraction >> rem: aNumber
  ^ self - ((self quo: aNumber) * aNumber).

Fraction >> isZero
  ^ numerator = 0.

Fraction >> sign
  ^ numerator sign.

Fraction >> squared
  ^ self * self.

Fraction >> even
  ^ false.

Fraction >> odd
  ^ false.

Fraction >> isEven
  ^ false.

Fraction >> isOdd
  ^ false.

Fraction >> asInteger
  ^ self truncated.

Fraction >> raisedTo: exponent
  exponent isInteger ifFalse: [^ self asFloat raisedTo: exponent asFloat].
  exponent < 0 ifTrue: [^ (self raisedTo: exponent negated) reciprocal].
  ^ (numerator raisedTo: exponent) / (denominator raisedTo: exponent).

Fraction >> sqrt
  ^ self asFloat sqrt.

Fraction >> sin
  ^ self asFloat sin.

Fraction >> cos
  ^ self asFloat cos.

Fraction >> tan
  ^ self asFloat tan.

Fraction >> arcSin
  ^ self asFloat arcSin.

Fraction >> arcCos
  ^ self asFloat arcCos.

Fraction >> arcTan
  ^ self asFloat arcTan.

Fraction >> ln
  ^ self asFloat ln.

Fraction >> exp
  ^ self asFloat exp.

Fraction >> log
  ^ self asFloat log.

Fraction >> log: aNumber
  ^ self asFloat log: aNumber.

Fraction >> factorial
  ^ self error: 'factorial is defined for non-negative integers only'.

Fraction >> gcd: aNumber
  ^ self error: 'gcd: is defined for integers only'.

Fraction >> lcm: aNumber
  ^ self error: 'lcm: is defined for integers only'.

"--- exact conversion of Floats ------------------------------------------------"

"The exact value of a finite Float: an Integer or a Fraction whose
 denominator is a power of two (Pharo's asExactFraction)."
Number >> asExactFraction
  | parts mantissa exponent |
  self isFloat ifFalse: [^ self].
  self isFinite ifFalse: [^ self error: 'cannot convert a non-finite Float to a Fraction'].
  parts := self __floatParts.
  mantissa := parts at: 1.
  exponent := parts at: 2.
  exponent >= 0 ifTrue: [^ mantissa * (2 raisedTo: exponent)].
  ^ mantissa / (2 raisedTo: exponent negated).

Number >> isFinite
  ^ self isFloat not or: [(self - self) = 0.0].
