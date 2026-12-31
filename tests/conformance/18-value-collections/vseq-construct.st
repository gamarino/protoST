"EXPECT: #(3 nil 7 5 true)"
"Addendum §4.4: the class-side constructors of ValueSequence: with:,
 new: (nil elements), new:withAll:, withAll: of any collection, and new
 (the empty sequence)."
{ (ValueSequence with: 1 with: 2 with: 3) size.
  (ValueSequence new: 2) first.
  (ValueSequence new: 2 withAll: 7) last.
  (ValueSequence withAll: #(4 5)) at: 2.
  ValueSequence new isEmpty }
