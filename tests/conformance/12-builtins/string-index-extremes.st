"EXPECT: 0 0 0 0 0 0 0 0 | 1 1 1 1 1 1 | 2 2 | true true true true true true | '' '' '' '' | 3 'abc'"
"Index arguments at the extremes, for the String primitives whose arithmetic changed: findString:startingAt: answers 0 for a start just past the end, at the SmallInteger maximum and at a LargePositiveInteger (10 raisedTo: 30), with patterns of one and two characters (the sum of the start and the pattern's length must not overflow); a start of 0, a negative one, the SmallInteger minimum and a LargeNegativeInteger search from 1. copyFrom:to: signals SubscriptOutOfBounds, naming the index as given, for a bound below 1 or past the end, LargeIntegers included, and answers '' whenever the end is before the start, whatever the values; size of the empty String is 0."
| s big max min rows join oob |
join := [:c | c inject: '' into: [:acc :each | acc isEmpty ifTrue: [each] ifFalse: [acc , ' ' , each]]].
s := 'abc'.
big := 10 raisedTo: 30.
max := SmallInteger maxVal.
min := SmallInteger minVal.
rows := OrderedCollection new.
"a start past the end: 0"
rows add: (s findString: 'zz' startingAt: 4) printString.
rows add: (s findString: 'c' startingAt: 4) printString.
rows add: (s findString: 'zz' startingAt: max) printString.
rows add: (s findString: 'ab' startingAt: max) printString.
rows add: (s findString: 'zz' startingAt: big) printString.
rows add: (s findString: 'ab' startingAt: big) printString.
rows add: (s findString: 'a' startingAt: big) printString.
rows add: (s findString: 'abcd' startingAt: max - 1) printString.
rows add: '|'.
"a start below 1: from 1"
rows add: (s findString: 'ab' startingAt: 0) printString.
rows add: (s findString: 'ab' startingAt: -5) printString.
rows add: (s findString: 'ab' startingAt: min) printString.
rows add: (s findString: 'ab' startingAt: big negated) printString.
rows add: (s findString: 'a' startingAt: min) printString.
rows add: (s findString: 'abc' startingAt: big negated) printString.
rows add: '|'.
rows add: (s findString: 'bc' startingAt: 2) printString.
rows add: (s findString: 'b' startingAt: min) printString.
rows add: '|'.
oob := [:from :to | [(s copyFrom: from to: to). false]
  on: SubscriptOutOfBounds do: [:e | (e messageText includesSubstring: from printString) and: [e messageText includesSubstring: to printString]]].
rows add: (oob value: 0 value: 1) printString.
rows add: (oob value: 1 value: 4) printString.
rows add: (oob value: 1 value: max) printString.
rows add: (oob value: min value: 2) printString.
rows add: (oob value: big negated value: 2) printString.
rows add: (oob value: 2 value: big) printString.
rows add: '|'.
rows add: (s copyFrom: 3 to: 2) printString.
rows add: (s copyFrom: max to: min) printString.
rows add: (s copyFrom: big to: 1) printString.
rows add: (s copyFrom: -5 to: -10) printString.
rows add: '|'.
rows add: s size printString , ' ' , (s copyFrom: 1 to: 3) printString , ('' size = 0 ifTrue: [''] ifFalse: ['!']).
join value: rows
