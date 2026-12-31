"EXPECT: #(#('NumericInterval' 4 4 false) #('NumericInterval' 10 10 false) #('NumericInterval' 0 0 true) #('NumericInterval' 1 1 false) #('NumericInterval' 6 6 false) #('NumericInterval' 4 4 false) #('NumericInterval' 6 6 false) #('NumericInterval' 4 4 false) #('NumericInterval' 2 2 false) #('NumericInterval' 0 0 true) #('NumericInterval' 4 4 false) #('NumericInterval' 4 4 false) #('NumericInterval' 5 5 false) #('NumericInterval' 7 7 false) #('NumericInterval' 1 1 false) #('NumericInterval' 2 2 false))"
"0.20.1, Review Focus 4 (maintainer decision 3b): the size of a
 NumericInterval with Integer bounds and step is computed with // since
 0.20.1 (0.20.0 used (span / step) floor, which made a Fraction for an
 inexact stride). These pins are 0.20.0's output: negative strides, spans
 that cross zero in both directions, empty ranges whose step points away
 from the stop, and LargeInteger bounds and steps. size agrees with the
 number of elements asArray answers."
| big cases |
big := 2 raisedTo: 70.
cases := {
  NumericInterval from: 10 to: 1 by: -3.
  NumericInterval from: 10 to: 1 by: -1.
  NumericInterval from: 1 to: 10 by: -2.
  NumericInterval from: 10 to: 10 by: -4.
  NumericInterval from: -7 to: 8 by: 3.
  NumericInterval from: -7 to: 8 by: 5.
  NumericInterval from: 8 to: -7 by: -3.
  NumericInterval from: 8 to: -7 by: -5.
  NumericInterval from: -1 to: 1 by: 2.
  NumericInterval from: 1 to: -1 by: 2.
  big to: big + 10 by: 3.
  big + 10 to: big by: -3.
  big negated to: big by: big // 2.
  big to: big negated by: (big // 3) negated.
  0 to: big by: big + 1.
  big to: big * 2 by: big - 1 } .
(cases collect: [:r | { r class name. r size. r asArray size. r isEmpty }]) printString displayNl.
