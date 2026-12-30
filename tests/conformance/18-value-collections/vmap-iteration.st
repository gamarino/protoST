"EXPECT: #(#(10 20) ValueSequence 3 #('a' 'b') 3 #(1 2) true)"
"Addendum §4.6: the shared iteration protocol over a ValueMap visits its
 values; keysDo:, keysAndValuesDo: and associationsDo: are as for a
 Dictionary."
| m keys sum assocValues |
m := ValueMap withAll: { #a -> 1. #b -> 2 }.
keys := OrderedCollection new.
sum := 0.
assocValues := OrderedCollection new.
m keysDo: [:k | keys add: k].
m keysAndValuesDo: [:k :v | sum := sum + v].
m associationsDo: [:a | assocValues add: a value].
{ (m collect: [:v | v * 10]) asArray asSortedCollection asArray.
  (m select: [:v | v > 1]) class.
  m inject: 0 into: [:acc :v | acc + v].
  keys asArray asSortedCollection asArray.
  sum.
  assocValues asArray asSortedCollection asArray.
  m includes: 2 }
