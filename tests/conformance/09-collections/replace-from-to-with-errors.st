"EXPECT: #('Error size' 'Error size: the replacement has 1 element but' 'SubscriptOutOfBounds' 'SubscriptOutOfBounds' 'SubscriptOutOfBounds' 'SubscriptOutOfBounds' 'SubscriptOutOfBounds' 'SubscriptOutOfBounds' 'SubscriptOutOfBounds' 'Error integer' 'InvalidArgument' 'InvalidArgument' 'SequenceableCollection>>replaceFrom:to:with: range 2 to 9 out of bounds (size 3)' #(1 2 3))"
"The errors of replaceFrom:to:with: and replaceFrom:to:with:startingAt:: a
 replacement of another size, a range outside the receiver, a startingAt:
 range outside the replacement, an index that is not an Integer, and a class
 object or a non-collection as replacement. Nothing is written."
| a kind run |
a := {1. 2. 3}.
kind := [:e | | text |
  text := e messageText.
  e class = SubscriptOutOfBounds ifTrue: ['SubscriptOutOfBounds'] ifFalse: [
    (text includesSubstring: 'element') ifTrue: ['Error size'] ifFalse: [
      (text includesSubstring: 'Integer was expected') ifTrue: ['Error integer'] ifFalse: [
        (e class = InvalidArgument and: [text includesSubstring: 'a sequence was expected'])
          ifTrue: ['InvalidArgument'] ifFalse: [text]]]]].
run := [:block | [block value. 'no error'] on: Error do: [:e | kind value: e]].
{ run value: [a replaceFrom: 1 to: 2 with: #(7 8 9)].
  [a replaceFrom: 1 to: 2 with: #(7)] on: Error do: [:e |
    (e messageText includesSubstring: 'has 1 element but') ifTrue: ['Error size: the replacement has 1 element but']].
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
  [a replaceFrom: 2 to: 9 with: #()] on: Error do: [:e | e messageText].
  a }
