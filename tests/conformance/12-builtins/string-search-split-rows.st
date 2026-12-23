"EXPECT: 3 0 0 2 2 0 0 5 1 2 3 0 0 2 1 4097 4095 63 63 3 | an OrderedCollection('' 'b' '' 'ñ' '') an OrderedCollection('aé' 'c') an OrderedCollection('') an OrderedCollection('x') an OrderedCollection('' '') | 'ñx ' '' 'ñ' 'x' | 5 2 'él' 'ñ' '' #(1 2 3 4 5) 6 | true true"
"Correctness rows for the String search, split, trim and stream methods whose cost no longer grows with the receiver: findString:startingAt: (non-ASCII, an empty or longer pattern, a start past the match or past the end, an overlapping pattern, matches beside and across the boundaries of the slices the search reads (64 characters first, doubling)), occurrencesOfString: (non-overlapping, scanning from the left), splitOn: with a String, a Character and a Block (empty pieces kept), trimLeft/trimRight/trimmed, size, copyFrom:to: and a ReadStream on non-ASCII text, and the out-of-bounds errors of copyFrom:to:."
| join rows big errs |
join := [:c | c inject: '' into: [:acc :each | acc isEmpty ifTrue: [each] ifFalse: [acc , ' ' , each]]].
rows := OrderedCollection new.
rows add: ('añbñc' findString: 'bñ' startingAt: 1) printString.
rows add: ('abc' findString: '' startingAt: 1) printString.
rows add: ('ab' findString: 'abc' startingAt: 1) printString.
rows add: ('aaa' findString: 'aa' startingAt: 2) printString.
rows add: ('xaxa' findString: 'a' startingAt: 2) printString.
rows add: ('xaxa' findString: 'xa' startingAt: 4) printString.
rows add: ('xaxa' findString: 'a' startingAt: 9) printString.
rows add: ('ññññab' findString: 'ab' startingAt: 1) printString.
rows add: ('ññññab' findString: 'ñ' startingAt: 1) printString.
rows add: ('aaaa' occurrencesOfString: 'aa') printString.
rows add: ('aaaaaaa' occurrencesOfString: 'aa') printString.
rows add: ('abc' occurrencesOfString: 'x') printString.
rows add: ('' occurrencesOfString: 'a') printString.
rows add: ('éaéaé' occurrencesOfString: 'éa') printString.
rows add: ('ñ' occurrencesOfString: 'ñ') printString.
big := (String new: 4096 withAll: 'é' first) , 'XYZ' , (String new: 10 withAll: $a).
rows add: (big findString: 'XYZ' startingAt: 1) printString.
big := (String new: 4094 withAll: 'ñ' first) , 'XYZaa'.
rows add: (big findString: 'XYZ' startingAt: 1) printString.
rows add: (((String new: 62 withAll: 'ñ' first) , 'XYZ') findString: 'XYZ' startingAt: 1) printString.
rows add: (((String new: 62 withAll: 'ñ' first) , 'XYZ') findString: 'XYZ' startingAt: 3) printString.
rows add: ((String new: 5000 withAll: 'é' first) , 'XYZ' , (String new: 5000 withAll: 'ñ' first) , 'XYZ' , 'é' , 'XYZ' occurrencesOfString: 'XYZ') printString.
rows add: '|'.
rows add: (',b,,ñ,' splitOn: ',') printString.
rows add: ('aé--c' splitOn: '--') printString.
rows add: ('' splitOn: $,) printString.
rows add: ('x' splitOn: [:c | c isDigit]) printString.
rows add: ('ñ' splitOn: 'ñ') printString.
rows add: '|'.
rows add: (' 	 ñx ' trimLeft) printString.
rows add: ('   ' trimLeft) printString.
rows add: ('  ñ  ' trimmed) printString.
rows add: ('x' trimRight) printString.
rows add: '|'.
rows add: 'héllo' size printString.
rows add: 'ñé' size printString.
rows add: ('héllo' copyFrom: 2 to: 3) printString.
rows add: ('ñé' copyFrom: 1 to: 1) printString.
rows add: ('ñé' copyFrom: 2 to: 1) printString.
rows add: ((ReadStream on: 'ñaéb€') upToEnd size to: 1 by: -1) asArray reverse printString.
rows add: ((ReadStream on: 'ñaé' , (String with: Character lf) , 'b€') upToEnd size) printString.
rows add: '|'.
errs := OrderedCollection new.
errs add: ([('ñé' copyFrom: 0 to: 1). false] on: Error do: [:e | e messageText includesSubstring: 'out of bounds (size 2)']) printString.
errs add: ([('ñé' copyFrom: 1 to: 3). false] on: Error do: [:e | e messageText includesSubstring: 'out of bounds (size 2)']) printString.
(join value: rows) , ' ' , (join value: errs)
