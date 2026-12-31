"EXPECT: #(true true true false false #(1 3 5) #(1 3 5) #(1 3 5) #(2 6 10) 0 7)"
"Addendum §5.5 (C4): no path makes a mutable integer Interval. Ten thousand
 copy, shallowCopy and Interval basicNew make no mutable (within the slack of
 16). As before, a copy is another object with the same elements, deepCopy and
 collect: answer Arrays, and Interval basicNew reads as empty. An instance of
 a program's subclass made with basicNew stays mutable."
| i b0 b1 b2 b3 |
Interval subclass: #Tagged instanceVariableNames: 'tag'.
Tagged >> tag: t  tag := t.
Tagged >> tag  ^ tag.
i := 1 to: 5 by: 2.
b0 := Smalltalk __mutableBirthCount.
1 to: 10000 do: [:k | i copy].
b1 := Smalltalk __mutableBirthCount.
1 to: 10000 do: [:k | i shallowCopy].
b2 := Smalltalk __mutableBirthCount.
1 to: 10000 do: [:k | Interval basicNew].
b3 := Smalltalk __mutableBirthCount.
{ b1 - b0 <= 16. b2 - b1 <= 16. b3 - b2 <= 16.
  i copy == i. i shallowCopy == i.
  i copy asArray. i shallowCopy asArray. i deepCopy.
  i collect: [:x | x * 2]. Interval basicNew size.
  Tagged basicNew tag: 7; tag }
