"EXPECT: #(true true)"
"Addendum §5.2 (C1), §6.2 criterion 5: ten thousand calls of a method whose
 block captures its argument make no mutable (within the measurement slack of
 16): the environment is sealed, an immutable object. The collection is built
 once and held in a variable, so no literal is born per call. Ten thousand
 calls of a method whose block assigns its captured temporary make at least
 ten thousand mutables (one mutable environment per call)."
Object subclass: #C.
C >> m: x in: coll  ^ coll detect: [:e | e = x] ifNone: [nil]
C >> s: c  | t | t := 0. c do: [:e | t := t + e]. ^ t
| o coll b0 b1 b2 r |
o := C new. coll := OrderedCollection new add: 1; add: 2; yourself.
b0 := Smalltalk __mutableBirthCount.
1 to: 10000 do: [:i | r := o m: i \\ 3 in: coll].
b1 := Smalltalk __mutableBirthCount.
1 to: 10000 do: [:i | r := o s: coll].
b2 := Smalltalk __mutableBirthCount.
{ b1 - b0 <= 16. b2 - b1 >= 10000 }
