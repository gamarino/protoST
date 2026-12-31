"Mutable births per 10 000 evaluations of integer ranges (explicit-state II,
 Task 18, the NumericInterval gap): each range is built in a method from
 non-literal bounds, so the compiler cannot inline or fold it; `size` and
 `last` read it once. Prints one line per range: births, class name."
Object subclass: #RangeProbe instanceVariableNames: ''.
RangeProbe >> to: a from: s by: k times: n | r | 1 to: n do: [:i | r := s to: a by: k. r size]. ^ r.
RangeProbe >> to: a from: s times: n | r | 1 to: n do: [:i | r := s to: a. r size]. ^ r.
| p b0 r n |
p := RangeProbe new. n := 10000.
#( #(1 0 nil) #(1 1 nil) #(1 10 4) #(1 10 nil) #(1 10 1) #(10 1 -1) #(1 10 3) ) do: [:spec | | s a k |
  s := spec at: 1. a := spec at: 2. k := spec at: 3.
  b0 := Smalltalk __mutableBirthCount.
  r := k isNil ifTrue: [p to: a from: s times: n] ifFalse: [p to: a from: s by: k times: n].
  ((k isNil ifTrue: [s printString , ' to: ' , a printString] ifFalse: [s printString , ' to: ' , a printString , ' by: ' , k printString])
    , '  births ' , (Smalltalk __mutableBirthCount - b0) printString , '  class ' , r class name , '  size ' , r size printString , '  printString ' , r printString) displayNl].
