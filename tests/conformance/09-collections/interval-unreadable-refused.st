"EXPECT: #('collection does not understand iteration' 'collection does not understand iteration' 'collection does not understand iteration' 'collection does not understand iteration')"
"STATUS S52/S53: an Interval or NumericInterval subclass instance whose size
 is not an Integer cannot be read, and the collection primitives refuse it
 instead of recursing or failing inside its do:."
| a b |
Interval subclass: #OddNative.
OddNative >> size  ^ nil.
NumericInterval subclass: #OddNumeric.
OddNumeric >> size  ^ 'two'.
a := OddNative basicNew.
b := OddNumeric basicNew.
{ [#(1) , a] on: Error do: [:e | e messageText].
  [#(1) , b] on: Error do: [:e | e messageText].
  [OrderedCollection new addAll: a] on: Error do: [:e | e messageText].
  [OrderedCollection new addAll: b] on: Error do: [:e | e messageText] }
