"Kernel: String and Symbol protocol. A String is a sequenceable collection of
 Characters: at:, size, copyFrom:to:, case mapping, searching, splitting and
 parsing are primitive; iteration and the rest are defined here."

String >> asString
  "Symbols dispatch to String; a Symbol answers the equal String."
  self class == Symbol ifTrue: [^ self __symbolAsString].
  ^ self.

String >> displayString
  ^ self.

String >> isSymbol
  "protoCore dispatches Symbol values to String; class tells them apart."
  ^ self class == Symbol.

String >> isEmpty
  ^ self size = 0.

String >> notEmpty
  ^ self size > 0.

String >> ifEmpty: aBlock
  ^ self isEmpty ifTrue: [aBlock value] ifFalse: [self].

String >> first
  ^ self at: 1.

String >> last
  ^ self at: self size.

String >> first: n
  ^ self copyFrom: 1 to: n.

String >> last: n
  ^ self copyFrom: self size - n + 1 to: self size.

String >> allButFirst
  ^ self copyFrom: 2 to: self size.

String >> allButLast
  ^ self copyFrom: 1 to: self size - 1.

String >> reverse
  ^ self reversed.

"--- iteration ----------------------------------------------------------------"

String >> do: aBlock
  1 to: self size do: [:i | aBlock value: (self at: i)].

String >> reverseDo: aBlock
  self size to: 1 by: -1 do: [:i | aBlock value: (self at: i)].

String >> withIndexDo: aBlock
  1 to: self size do: [:i | aBlock value: (self at: i) value: i].

String >> doWithIndex: aBlock
  ^ self withIndexDo: aBlock.

String >> keysAndValuesDo: aBlock
  1 to: self size do: [:i | aBlock value: i value: (self at: i)].

String >> do: aBlock separatedBy: separatorBlock
  1 to: self size do: [:i |
    i > 1 ifTrue: [separatorBlock value].
    aBlock value: (self at: i)].

String >> collect: aBlock
  | out |
  out := ''.
  self do: [:c | out := out , (aBlock value: c) asString].
  ^ out.

String >> select: aBlock
  | out |
  out := ''.
  self do: [:c | (aBlock value: c) ifTrue: [out := out , c asString]].
  ^ out.

String >> reject: aBlock
  ^ self select: [:c | (aBlock value: c) not].

String >> detect: aBlock ifNone: noneBlock
  self do: [:c | (aBlock value: c) ifTrue: [^ c]].
  ^ noneBlock value.

String >> detect: aBlock
  ^ self detect: aBlock ifNone: [self error: 'no element satisfies the condition'].

String >> inject: initial into: aBlock
  | acc |
  acc := initial.
  self do: [:c | acc := aBlock value: acc value: c].
  ^ acc.

String >> count: aBlock
  ^ self inject: 0 into: [:n :c | (aBlock value: c) ifTrue: [n + 1] ifFalse: [n]].

String >> anySatisfy: aBlock
  self do: [:c | (aBlock value: c) ifTrue: [^ true]].
  ^ false.

String >> allSatisfy: aBlock
  self do: [:c | (aBlock value: c) ifFalse: [^ false]].
  ^ true.

"--- searching ----------------------------------------------------------------"

String >> indexOf: aCharacter
  1 to: self size do: [:i | (self at: i) = aCharacter ifTrue: [^ i]].
  ^ 0.

String >> includes: aCharacter
  ^ (self indexOf: aCharacter) > 0.

String >> occurrencesOf: aCharacter
  ^ self count: [:c | c = aCharacter].

String >> beginsWith: prefix
  ^ self size >= prefix size and: [(self copyFrom: 1 to: prefix size) = prefix].

String >> endsWith: suffix
  ^ self size >= suffix size
      and: [(self copyFrom: self size - suffix size + 1 to: self size) = suffix].

"--- building -----------------------------------------------------------------"

String >> copyWith: aCharacter
  ^ self , aCharacter asString.

String >> asArray
  | out |
  out := OrderedCollection new.
  self do: [:c | out add: c].
  ^ out asArray.

String >> lines
  "Answer the lines of the receiver as an Array. CR, LF and CRLF each end a
   line; empty lines are kept, and a final line terminator adds no empty line.
   Linear in the receiver's size: one scan with at: finds where each line ends
   and whether it is empty, and the non-empty lines, which are exactly the runs
   between CR and LF characters, are copied once by substrings:. Answering
   size and copyFrom:to: per line would decode the whole receiver each time."
  | out pieces next n i c cr lf empty |
  cr := Character cr.
  lf := Character lf.
  pieces := self substrings: (String with: cr with: lf).
  next := 0.
  out := OrderedCollection new.
  n := self size.
  empty := true.
  i := 1.
  [i <= n] whileTrue: [
    c := self at: i.
    (c = cr or: [c = lf])
      ifTrue: [
        out add: (empty ifTrue: [''] ifFalse: [pieces at: (next := next + 1)]).
        (c = cr and: [i < n and: [(self at: i + 1) = lf]]) ifTrue: [i := i + 1].
        empty := true]
      ifFalse: [empty := false].
    i := i + 1].
  empty ifFalse: [out add: (pieces at: next + 1)].
  ^ out asArray.

String >> linesDo: aBlock
  self lines do: aBlock.

String >> join: aCollection
  | out first |
  out := ''.
  first := true.
  aCollection do: [:each |
    first ifFalse: [out := out , self].
    out := out , each asString.
    first := false].
  ^ out.

String class >> with: aCharacter
  ^ aCharacter asString.

String class >> with: first with: second
  ^ first asString , second asString.

String class >> new: size withAll: aCharacter
  | out |
  out := ''.
  size timesRepeat: [out := out , aCharacter asString].
  ^ out.

String class >> new: size
  ^ String new: size withAll: Character space.

String class >> new
  "An empty String (a String is immutable, so every empty String will do)."
  ^ ''.

String class >> basicNew
  "The empty String, as new answers (S60): a String has no uninitialised
   form. A program's subclass of String answers it too: a String's content
   lives in a string cell, whose class is always String (LANGUAGE.md §12.4)."
  ^ ''.

Symbol class >> basicNew
  "protoST has no empty Symbol ('' asSymbol answers ''): a Symbol is made by
   interning a String (S60)."
  ^ self error: self name , ' basicNew: there is no empty Symbol; send asSymbol to a String'.

String class >> withAll: aCollection
  "A String of the Characters of aCollection."
  ^ String streamContents: [:s | aCollection do: [:c | s nextPut: c]].

String class >> cr
  ^ String with: Character cr.

String class >> lf
  ^ String with: Character lf.

String class >> crlf
  ^ String with: Character cr with: Character lf.

String class >> tab
  ^ String with: Character tab.

String class >> space
  ^ String with: Character space.

"--- immutability ---------------------------------------------------------------"

String >> at: anIndex put: aCharacter
  ^ ModificationForbidden new signal: 'Strings are immutable in protoST: at:put: cannot change a String. Build a new String with a WriteStream (String new writeStream, or String streamContents: [:stream | ...]), or copy it with copyReplaceAll:with: or copyReplacing:with:'.

"--- trimming -------------------------------------------------------------------"

String >> trimLeft
  | i |
  i := 1.
  [i <= self size and: [(self at: i) isSeparator]] whileTrue: [i := i + 1].
  ^ self copyFrom: i to: self size.

String >> trimRight
  | i |
  i := self size.
  [i >= 1 and: [(self at: i) isSeparator]] whileTrue: [i := i - 1].
  ^ self copyFrom: 1 to: i.

String >> trimSeparators
  ^ self trimLeft trimRight.

String >> trimmed
  ^ self trimSeparators.

"--- splitting ------------------------------------------------------------------"

String >> subStrings
  ^ self substrings.

String >> subStrings: separators
  "separators: a String of separator Characters, a Character, or a collection
   of Characters. Empty tokens are dropped."
  separators isString ifTrue: [^ self substrings: separators].
  separators isCharacter ifTrue: [^ self substrings: separators asString].
  ^ self substrings: (String withAll: separators).

String >> findTokens: delimiters
  ^ (self subStrings: delimiters) asOrderedCollection.

String >> splitOn: aSeparator
  "Pharo 8+: split at every occurrence of aSeparator and answer the pieces in
   an OrderedCollection, empty pieces included. aSeparator is a String (matched
   as a whole), a Character, or a one-argument Block that selects separator
   Characters."
  | pieces start index |
  pieces := OrderedCollection new.
  start := 1.
  aSeparator isBlock ifTrue: [
    1 to: self size do: [:i |
      (aSeparator value: (self at: i)) ifTrue: [
        pieces add: (self copyFrom: start to: i - 1).
        start := i + 1]].
    pieces add: (self copyFrom: start to: self size).
    ^ pieces].
  aSeparator isCharacter ifTrue: [^ self splitOn: [:c | c = aSeparator]].
  aSeparator isEmpty ifTrue: [^ pieces add: self; yourself].
  [(index := self findString: aSeparator startingAt: start) > 0] whileTrue: [
    pieces add: (self copyFrom: start to: index - 1).
    start := index + aSeparator size].
  pieces add: (self copyFrom: start to: self size).
  ^ pieces.

"--- formatting and case ----------------------------------------------------------"

String >> format: aCollection
  "Replace each {n} with (aCollection at: n) asString, or each {key} with
   (aCollection at: 'key') asString when aCollection is a Dictionary. A
   backslash makes the next character literal."
  | in out c key |
  in := ReadStream on: self.
  out := WriteStream on: String new.
  [in atEnd] whileFalse: [
    c := in next.
    c = ${
      ifTrue: [
        key := in upTo: $}.
        (key notEmpty and: [key allSatisfy: [:d | d isDigit]]) ifTrue: [key := key asInteger].
        out nextPutAll: (aCollection at: key) asString]
      ifFalse: [
        c = $\
          ifTrue: [in atEnd ifFalse: [out nextPut: in next]]
          ifFalse: [out nextPut: c]]].
  ^ out contents.

String >> capitalized
  self isEmpty ifTrue: [^ self].
  ^ self first asUppercase asString , (self copyFrom: 2 to: self size).

"--- searching (continued) ---------------------------------------------------------"

String >> includesSubString: aString
  ^ self includesSubstring: aString.

String >> findString: aString
  ^ self findString: aString startingAt: 1.

"findString:startingAt: is a primitive (string_prims.cpp): the index where
 aString next occurs at or after start, or 0, in time linear in the distance
 scanned."

String >> indexOf: aCharacter ifAbsent: aBlock
  | index |
  index := self indexOf: aCharacter.
  ^ index = 0 ifTrue: [aBlock value] ifFalse: [index].

String >> noneSatisfy: aBlock
  ^ (self anySatisfy: aBlock) not.

"--- copying and converting ---------------------------------------------------------"

String >> copyReplacing: oldCharacter with: newCharacter
  ^ self collect: [:c | c = oldCharacter ifTrue: [newCharacter] ifFalse: [c]].

String >> copyWithout: aCharacter
  ^ self reject: [:c | c = aCharacter].

String >> readStream
  ^ ReadStream on: self.

String >> writeStream
  ^ WriteStream on: self.

String >> asOrderedCollection
  | out |
  out := OrderedCollection new.
  self do: [:c | out add: c].
  ^ out.

String >> asSet
  | out |
  out := Set new.
  self do: [:c | out add: c].
  ^ out.

String >> asBag
  | out |
  out := Bag new.
  self do: [:c | out add: c].
  ^ out.

String >> asSortedCollection
  ^ self asArray asSortedCollection.

String >> asSortedCollection: aBlock
  ^ self asArray asSortedCollection: aBlock.


"--- selectors as blocks (Symbol protocol) -------------------------------------
 Symbols dispatch to String, and a Symbol shorter than about 8 bytes is
 represented as the equal String, so these methods are defined on String and
 therefore also answer for a String that spells a selector ('squared' value:
 3 answers 9, where Pharo would not understand value:)."

String >> value: anObject
  "Send the receiver, as a unary selector, to anObject: #squared value: 3."
  ^ anObject perform: self.

String >> value: anObject value: anArgument
  "Send the receiver, as a one-argument selector, to anObject: #+ value: 3 value: 4."
  ^ anObject perform: self with: anArgument.

String >> numArgs
  "The number of arguments the receiver takes as a selector: 1 for a binary
   selector, otherwise the number of colons."
  | c |
  self isEmpty ifTrue: [^ 0].
  c := self first.
  (c isLetter or: [c = $_]) ifFalse: [^ 1].
  ^ self occurrencesOf: $:.

"--- sorting, comparing and searching (continued) --------------------------------"

String >> sorted
  "A String of the receiver's Characters in ascending order."
  ^ String withAll: self asArray sort.

String >> sorted: aBlock
  ^ String withAll: (self asArray sort: aBlock).

String >> sameAs: aString
  "Equality ignoring case."
  ^ self asLowercase = aString asLowercase.

String >> indexOf: aCharacter startingAt: start
  start to: self size do: [:i | (self at: i) = aCharacter ifTrue: [^ i]].
  ^ 0.

String >> occurrencesOfString: aString
  "The number of non-overlapping occurrences of aString, scanning from the left."
  | count index |
  count := 0.
  index := 1.
  [(index := self findString: aString startingAt: index) > 0] whileTrue: [
    count := count + 1.
    index := index + aString size].
  ^ count.

String >> includesSubstring: aString caseSensitive: aBoolean
  aBoolean ifTrue: [^ self includesSubstring: aString].
  ^ self asLowercase includesSubstring: aString asLowercase.
