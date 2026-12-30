"EXPECT: #('asValueSequence expects a collection with a native store, not a Stack; send it asArray first' 'withAll: expects a collection with a native store, not a Stack; send it asArray first' 'withAll: expects a collection, not 3' #(1 2))"
"Addendum §7 VC6: a collection without a native store (a program's
 Collection subclass) can only be walked through its do:, which gathers into
 a mutable, so a ValueSequence conversion refuses it with InvalidArgument and
 names asArray as the way out; an argument that is not a collection is
 refused too."
Collection subclass: #Stack instanceVariableNames: 'items'.
Stack >> initialize  items := OrderedCollection new.
Stack >> push: x  items add: x.
Stack >> do: aBlock  items do: aBlock.
| s |
s := Stack new. s push: 1; push: 2.
{ [s asValueSequence] on: InvalidArgument do: [:e | e messageText].
  [ValueSequence withAll: s] on: InvalidArgument do: [:e | e messageText].
  [(ValueSequence with: 1) withAll: 3] on: InvalidArgument do: [:e | e messageText].
  (ValueSequence withAll: s asArray) asArray }
