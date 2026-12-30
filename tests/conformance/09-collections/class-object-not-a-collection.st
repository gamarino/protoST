"EXPECT: #(6 6 6 'collection does not understand iteration' #())"
"STATUS S53: a collection class object is not a collection. The messages that
 iterate their argument refuse it instead of reading it as empty, and an empty
 or unbuilt instance is still an empty collection."
| classes refusals |
Set subclass: #MySet.
classes := { Array. OrderedCollection. Set. Dictionary. Bag. MySet }.
refusals := [:block | | n |
  n := 0.
  classes do: [:c |
    [block value: c] on: Error do: [:e |
      e messageText = 'collection does not understand iteration' ifTrue: [n := n + 1]]].
  n].
{ refusals value: [:c | #(1) , c].
  refusals value: [:c | OrderedCollection withAll: c].
  refusals value: [:c | OrderedCollection new addAll: c].
  [(OrderedCollection withAll: Array) asArray] on: Error do: [:e | e messageText].
  #() , Array new , OrderedCollection new , Set new , Dictionary new , Bag new , MySet new }
