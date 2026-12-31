"EXPECT: #(#('NumericInterval' 0 #() #() #() false false '(1 to: 0)' true true true false 'NumericInterval' '(1 to: 0)' true 'Array' #() 1 0 1 '(1 to: 0)') #('NumericInterval' 1 #(1) #(1) #(2) true false '(1 to: 1)' true true true false 'NumericInterval' '(1 to: 1)' true 'Array' #(1) 1 1 1 '(1 to: 1)') #('NumericInterval' 3 #(1 5 9) #(9 5 1) #(2 10 18) true true '(1 to: 10 by: 4)' true true true false 'NumericInterval' '(1 to: 10 by: 4)' true 'Array' #(1 5 9) 1 10 4 '(1 to: 10 by: 4)') #('NumericInterval' 5 #(0.0 0.25 0.5 0.75 1.0) #(1.0 0.75 0.5 0.25 0.0) #(0.0 0.5 1.0 1.5 2.0) true false '(0.0 to: 1.0 by: 0.25)' true true true false 'NumericInterval' '(0.0 to: 1.0 by: 0.25)' true 'Array' #(0.0 0.25 0.5 0.75 1.0) 0.0 1.0 0.25 '(0.0 to: 1.0 by: 0.25)') #('NumericInterval' 3 #((1/2) (3/2) (5/2)) #((5/2) (3/2) (1/2)) #(1 3 5) false false '((1/2) to: 3)' true true true false 'NumericInterval' '((1/2) to: 3)' true 'Array' #((1/2) (3/2) (5/2)) (1/2) 3 1 '((1/2) to: 3)'))"
"0.20.1, Review Focus 4 (maintainer decision 3b): a NumericInterval used as a
 collection answers as in 0.20.0, where it was mutable (this expectation is
 0.20.0's output): an empty, a one-element, an inexact-stride, a Float-step
 and a Fraction range under do:, reverseDo:, collect:, includes:,
 printString, =, hash, copy (another NumericInterval, equal) and deepCopy (an
 Array). The bounds read last are the ones the range was built with, so no
 operation wrote into the receiver."
| ranges out |
ranges := { 1 to: 0. 1 to: 1. 1 to: 10 by: 4. 0.0 to: 1.0 by: 0.25. 1/2 to: 3 }.
out := ranges collect: [:r | | d rd c cp dc |
  d := OrderedCollection new. r do: [:x | d add: x].
  rd := OrderedCollection new. r reverseDo: [:x | rd add: x].
  cp := r copy. dc := r deepCopy.
  { r class name. r size. d asArray. rd asArray. (r collect: [:x | x * 2]).
    (r includes: 1). (r includes: 5). r printString.
    r = r copy. r = (r intervalStart to: r intervalStop by: r increment). r hash = r copy hash.
    cp == r. cp class name. cp printString. cp = r.
    dc class name. dc.
    r intervalStart. r intervalStop. r increment. r printString } ].
out printString displayNl.
