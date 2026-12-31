"EXPECT: #(true true true)"
"The language-level acceptance of explicit state II (addendum §4.10, §6.2):
 ten thousand value-class births held in a ValueSequence, and a ValueMap of
 ten thousand entries, add no entry to protoCore's global mutable table and
 make no mutable (within the measurement slack of 16), while the same ten
 thousand objects of an ordinary class make at least ten thousand mutables
 and ten thousand table entries (they are written). Every handle count is a
 complete scan (not -1)."
Object valueSubclass: #Vec instanceVariableNames: 'x y'.
Object subclass: #MVec instanceVariableNames: 'x y'.
MVec >> setX: ax y: ay  x := ax. y := ay.
| b0 b1 b2 h0 h1 h2 vs ms m |
b0 := Smalltalk __mutableBirthCount. h0 := Smalltalk __mutableHandleCount.
vs := ValueSequence new. m := ValueMap new.
1 to: 10000 do: [:i | vs := vs with: (Vec x: i y: i). m := m withAt: i put: i].
b1 := Smalltalk __mutableBirthCount. h1 := Smalltalk __mutableHandleCount.
ms := Array new: 10000.
1 to: 10000 do: [:i | ms at: i put: (MVec new setX: i y: i)].
b2 := Smalltalk __mutableBirthCount. h2 := Smalltalk __mutableHandleCount.
{ (h0 >= 0) & (h1 >= 0) & (b1 - b0 <= 16) & (h1 - h0 <= 16). (b2 - b1 >= 10000) & (h2 >= 0) & (h2 - h1 >= 10000). (vs size + m size) = 20000 }
