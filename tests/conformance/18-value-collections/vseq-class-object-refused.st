"EXPECT: #('withAll: expects a collection, not Array' 'withAll: expects a collection, not Set' 'withAll: expects a collection, not Dictionary' 'withAll: expects a collection, not OrderedCollection' 'withAll: expects a collection, not Bag' 'withAll: expects a collection, not Array' 'withAll: expects a collection, not Set')"
"Addendum §7 VC6: a collection class object is not a collection, and a
 ValueSequence conversion refuses it instead of reading it as empty."
{ [ValueSequence withAll: Array] on: InvalidArgument do: [:e | e messageText].
  [ValueSequence withAll: Set] on: InvalidArgument do: [:e | e messageText].
  [ValueSequence withAll: Dictionary] on: InvalidArgument do: [:e | e messageText].
  [ValueSequence withAll: OrderedCollection] on: InvalidArgument do: [:e | e messageText].
  [ValueSequence withAll: Bag] on: InvalidArgument do: [:e | e messageText].
  [(ValueSequence with: 1) withAll: Array] on: InvalidArgument do: [:e | e messageText].
  [(ValueSequence with: 1) , Set] on: InvalidArgument do: [:e | e messageText] }
