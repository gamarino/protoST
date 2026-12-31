"EXPECT: #(#(30 40 5) #(0 30 40 5) #(1 1 2 3 3) #(1 1.5 2.5 3) #(7))"
"An OrderedCollection after removeFirst and after addFirst:, a
 copyReplaceFrom:to:with: whose replacement is the receiver, a NumericInterval
 replacement of a copy, and a SortedCollection as replacement."
| oc b out |
out := OrderedCollection new.
oc := OrderedCollection withAll: #(1 2 3 4 5).
oc removeFirst; removeFirst.
oc replaceFrom: 1 to: 2 with: #(30 40).
out add: oc asArray.
oc addFirst: -1.
oc replaceFrom: 1 to: 1 with: #(0).
out add: oc asArray.
b := {1. 2. 3}.
out add: (b copyReplaceFrom: 2 to: 2 with: b).
out add: (b copyReplaceFrom: 2 to: 2 with: (1.5 to: 2.5)).
out add: ({1} copyReplaceFrom: 1 to: 1 with: #(7) asSortedCollection).
out asArray
