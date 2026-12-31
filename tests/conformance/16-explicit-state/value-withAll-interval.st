"EXPECT: #(true true 'withAll: expects field -> value Associations, not 0.5' 'withAll: expects field -> value Associations, not 1')"
"Explicit-state spec §5.4 (V17), Task 8 fix round 2: a value's withAll: reads
 an Interval as ValueSequence withAll: does, from the same snapshot reader:
 an empty interval (the kernel's NumericInterval) names nothing and answers
 the receiver, as #() does; a Float-bounded or native interval yields its
 elements, which are not Associations."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
| p |
p := Pt x: 1 y: 2.
{ (p withAll: (1 to: 0)) == p.
  (p withAll: #()) == p.
  [p withAll: (0.5 to: 2)] on: InvalidArgument do: [:e | e messageText].
  [p withAll: (1 to: 3)] on: InvalidArgument do: [:e | e messageText] }
