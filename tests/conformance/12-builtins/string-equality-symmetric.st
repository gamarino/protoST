"EXPECT: ok"
"§12.4: String = and ~= compare a String or a Symbol by content and answer
false (~= true) for any other argument, without converting it (S55). Before
0.20.1 the argument was converted with asString, which yields the empty
string for a non-string, so '' = 7 was true while 7 = '' was false. Then,
over twelve values of mixed kinds, every pair is symmetric, and every pair
that = answers true for hashes alike."
Object subclass: #Spoof.
Spoof >> asString  ^ ''.
Object subclass: #Agreeable.
Agreeable >> = anObject  ^ true.
Agreeable >> hash  ^ 0.
| failures check values blank |
failures := OrderedCollection new.
check := [:label :actual :expected |
  actual = expected ifFalse: [failures add: label, ' -> ', actual printString]].
check value: 'empty = 7' value: ('' = 7) value: false.
check value: 'empty = nil' value: ('' = nil) value: false.
check value: 'empty = #()' value: ('' = #()) value: false.
check value: 'empty = $a' value: ('' = $a) value: false.
check value: 'empty = 1.0' value: ('' = 1.0) value: false.
check value: 'empty = ByteArray' value: ('' = (ByteArray new: 0)) value: false.
check value: 'empty = Spoof' value: ('' = Spoof new) value: false.
"An argument whose own = answers true for everything does not make String =
true: String = reads only its argument's representation. The mirror,
Agreeable new = '', is the argument's own = and answers true."
check value: 'empty = Agreeable' value: ('' = Agreeable new) value: false.
check value: 'abc = Agreeable' value: ('abc' = Agreeable new) value: false.
check value: 'Agreeable = empty' value: (Agreeable new = '') value: true.
check value: 'abc = 7' value: ('abc' = 7) value: false.
check value: '''7'' = 7' value: ('7' = 7) value: false.
check value: 'a = $a' value: ('a' = $a) value: false.
check value: 'empty ~= 7' value: ('' ~= 7) value: true.
check value: 'empty ~= nil' value: ('' ~= nil) value: true.
check value: 'abc ~= 7' value: ('abc' ~= 7) value: true.
check value: 'abc = #abc' value: ('abc' = #abc) value: true.
check value: 'abc ~= #abc' value: ('abc' ~= #abc) value: false.
check value: 'abcdefghij = #abcdefghij' value: ('abcdefghij' = #abcdefghij) value: true.
check value: 'abc = abc copy' value: ('abc' = 'abc' copy) value: true.
check value: 'abc = rope' value: ('abc' = ('ab' , 'c')) value: true.
check value: 'abc = abd' value: ('abc' = 'abd') value: false.
"A String child that is not a string cell has no content: it equals itself
only, from either side."
blank := String newChild.
check value: 'empty = String newChild' value: ('' = blank) value: false.
check value: 'String newChild = empty' value: (blank = '') value: false.
check value: 'String newChild ~= empty' value: (blank ~= '') value: true.
check value: 'String newChild = itself' value: (blank = blank) value: true.
check value: 'String newChild = another' value: (blank = String newChild) value: false.
"Nor can it be interned: asSymbol signals instead of answering nil."
check value: 'String newChild asSymbol'
  value: ([blank asSymbol. 'answered'] on: Error do: [:e | e messageText])
  value: 'asSymbol expects a String or Symbol receiver'.
values := {
  ''. 'abc'. 'ab' , 'c'. #abc. 'abcdefghij'. #abcdefghij.
  7. 1.0. nil. $a. #(). ByteArray new: 0 }.
values do: [:x |
  values do: [:y |
    (x = y) = (y = x) ifFalse: [
      failures add: 'asymmetric ', x printString, ' = ', y printString].
    (x = y) ~= (x ~= y) ifFalse: [
      failures add: '= and ~= not negations for ', x printString, ' ', y printString].
    ((x = y) and: [x hash ~= y hash]) ifTrue: [
      failures add: 'hash differs for ', x printString, ' = ', y printString]]].
failures isEmpty ifTrue: ['ok'] ifFalse: [failures asArray printString].
