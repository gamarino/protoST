"EXPECT: #('SubscriptOutOfBounds' 'SubscriptOutOfBounds' 'SubscriptOutOfBounds' 'InvalidArgument' 'InvalidArgument' 'SequenceableCollection>>copyReplaceFrom:to:with: range 1 to 4 out of bounds (size 3)' 'MessageNotUnderstood')"
"The errors of copyReplaceFrom:to:with: (a range outside the receiver, a class
 object or a non-collection as replacement). An Interval does not understand
 it."
| a run |
a := {1. 2. 3}.
run := [:block | [block value. 'no error'] on: Error do: [:e | e class name asString]].
{ run value: [a copyReplaceFrom: 0 to: 1 with: #()].
  run value: [a copyReplaceFrom: 5 to: 4 with: #()].
  run value: [a copyReplaceFrom: 3 to: 1 with: #()].
  run value: [a copyReplaceFrom: 1 to: 2 with: OrderedCollection].
  run value: [a copyReplaceFrom: 1 to: 2 with: nil].
  [a copyReplaceFrom: 1 to: 4 with: #()] on: Error do: [:e | e messageText].
  run value: [(1 to: 3) copyReplaceFrom: 1 to: 2 with: #()] }
