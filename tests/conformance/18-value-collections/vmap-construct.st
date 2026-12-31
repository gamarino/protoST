"EXPECT: #(0 2 2 3)"
"Addendum §4.4: ValueMap new is empty; withAll: reads a collection of
 Associations (a later key replaces an earlier one, as Dictionary at:put:
 does) or a Dictionary."
{ ValueMap new size.
  (ValueMap withAll: { #a -> 1. #b -> 2 }) size.
  (ValueMap withAll: { #a -> 1. #a -> 2 }) at: #a.
  (ValueMap withAll: (Dictionary new at: #k put: 3; yourself)) at: #k }
