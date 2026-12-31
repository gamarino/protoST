"EXPECT: #('withAll: expects a collection, not Interval' 'withAll: expects a collection, not Interval' 'withAll: expects a collection, not NumericInterval')"
"Addendum §7 VC6: the class object Interval (or NumericInterval) is not a
 collection, and a ValueSequence conversion refuses it as it refuses any
 other argument that is not one."
{ [ValueSequence withAll: Interval] on: InvalidArgument do: [:e | e messageText].
  [(ValueSequence with: 1) withAll: Interval] on: InvalidArgument do: [:e | e messageText].
  [ValueSequence withAll: NumericInterval] on: InvalidArgument do: [:e | e messageText] }
