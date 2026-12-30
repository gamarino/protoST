"EXPECT: #('Error size' 'Error size' 'SubscriptOutOfBounds' 'SubscriptOutOfBounds' 'SubscriptOutOfBounds' 'SubscriptOutOfBounds' 'SubscriptOutOfBounds' 'SubscriptOutOfBounds' 'SubscriptOutOfBounds' 'Error integer' 'Error collection' 'Error collection' 'Error collection' 'SequenceableCollection>>replaceFrom:to:with: range 2 to 9 out of bounds (size 3)' #(1 2 3))"
"The errors of replaceFrom:to:with: and replaceFrom:to:with:startingAt:: a
 replacement of another size, a range outside the receiver, a startingAt:
 range outside the replacement, an index that is not an Integer, and a class
 object or a non-collection as replacement. Nothing is written."
| a kind run |
a := {1. 2. 3}.
kind := [:e | | text |
  text := e messageText.
  e class = SubscriptOutOfBounds ifTrue: ['SubscriptOutOfBounds'] ifFalse: [
    (text includesSubstring: 'elements') ifTrue: ['Error size'] ifFalse: [
      (text includesSubstring: 'Integer was expected') ifTrue: ['Error integer'] ifFalse: [
        (text includesSubstring: 'a collection was expected')
          ifTrue: ['Error collection'] ifFalse: [text]]]]].
run := [:block | [block value. 'no error'] on: Error do: [:e | kind value: e]].
{ run value: [a replaceFrom: 1 to: 2 with: #(7 8 9)].
  run value: [a replaceFrom: 1 to: 2 with: #(7)].
  run value: [a replaceFrom: 0 to: 1 with: #(7 8)].
  run value: [a replaceFrom: 5 to: 4 with: #()].
  run value: [a replaceFrom: 2 to: 0 with: #()].
  run value: [a replaceFrom: 3 to: 4 with: #(7 8)].
  run value: [a replaceFrom: 1 to: 2 with: #(7 8) startingAt: 2].
  run value: [a replaceFrom: 1 to: 2 with: #(7 8) startingAt: 0].
  run value: [a replaceFrom: 1 to: 100000000000000000000 with: #(7 8)].
  run value: [a replaceFrom: 1.0 to: 2 with: #(7 8)].
  run value: [a replaceFrom: 1 to: 2 with: Array].
  run value: [a replaceFrom: 1 to: 2 with: 42].
  run value: [a replaceFrom: 1 to: 2 with: 'ab'].
  [a replaceFrom: 2 to: 9 with: #()] on: Error do: [:e | e messageText].
  a }
