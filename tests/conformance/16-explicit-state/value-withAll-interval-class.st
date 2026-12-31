"EXPECT: #('withAll: expects field -> value Associations, not Interval' 'withAll: expects field -> value Associations, not NumericInterval')"
"Explicit-state spec §5.4 (V17): the class object Interval (or
 NumericInterval) is not a collection, and withAll: refuses it as it refuses
 any other argument that is not one."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
| p |
p := Pt x: 1 y: 2.
{ [p withAll: Interval] on: InvalidArgument do: [:e | e messageText].
  [p withAll: NumericInterval] on: InvalidArgument do: [:e | e messageText] }
