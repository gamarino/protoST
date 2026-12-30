"EXPECT: #(#(0.5 1.5) true 3 #(1 2 3))"
"Addendum §4.8: an Interval converts to its elements, the kernel's
 NumericInterval (Float or Fraction bounds, an empty interval) included,
 whose elements are computed, not stored."
{ (0.5 to: 2) asValueSequence asArray.
  (1 to: 0) asValueSequence isEmpty.
  (ValueSequence withAll: (1 to: 2 by: 1/2)) size.
  (1 to: 3) asValueSequence asArray }
