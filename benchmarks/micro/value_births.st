"value_births.st <mode> <n>: the cost of a value-class birth and of a
 generated reader (protoST 0.20.0 only; explicit-state II, Task 18), n times
 in a method loop, for `perf stat`. births.st holds the ordinary-class
 counterparts (ctor, const-new, new-init, reader) that also run on 0.19.3.
 Modes:
   value        V2 a: i b: 1                   (generated constructor, no initialize)
   value-init   VI a: i b: 1, an initialize that validates (no block): the
                birth runs initialize in a nested engine
   value-block  VB a: i b: 1, an initialize whose block reads a field (C1 seals it)
   withx        v withA: i                     (one live value)
   value-read   v a                            (the generated reader: it pushes a frame)
 Each loop counts its own iterations (or sums what it reads) and the program
 prints `VERIFIED <n>`."
Object valueSubclass: #V2 instanceVariableNames: 'a b'.
Object valueSubclass: #VI instanceVariableNames: 'a b'.
VI >> initialize  a isNil ifTrue: [Error signal: 'a is required'].
Object valueSubclass: #VB instanceVariableNames: 'a b'.
VB >> initialize  ([:e | e < a] value: b) ifTrue: [Error signal: 'b below a'].

Object subclass: #ValueBench instanceVariableNames: ''.
ValueBench >> valueBirth: n | s | s := 0. 1 to: n do: [:i | V2 a: i b: 1. s := s + 1]. ^ s.
ValueBench >> valueInit: n | s | s := 0. 1 to: n do: [:i | VI a: i b: 1. s := s + 1]. ^ s.
ValueBench >> valueBlock: n | s | s := 0. 1 to: n do: [:i | VB a: 1 b: i. s := s + 1]. ^ s.
ValueBench >> withx: n | s v | s := 0. v := V2 a: 0 b: 1. 1 to: n do: [:i | v withA: i. s := s + 1]. ^ s.
ValueBench >> valueRead: n | s v | s := 0. v := V2 a: 1 b: 2. 1 to: n do: [:i | s := s + v a]. ^ s.

| mode n r sel |
mode := Smalltalk arguments first.
n := (Smalltalk arguments at: 2) asNumber.
sel := #('value' #valueBirth: 'value-init' #valueInit: 'value-block' #valueBlock:
  'withx' #withx: 'value-read' #valueRead:).
r := nil.
1 to: sel size by: 2 do: [:k | (sel at: k) = mode ifTrue: [r := sel at: k + 1]].
r isNil ifTrue: [Error signal: 'value_births: unknown mode ' , mode printString].
r := ValueBench new perform: r with: n.
r = n ifFalse: [Error signal: 'value_births ' , mode , ': ' , r printString , ', expected ' , n printString].
('VERIFIED ' , r printString) displayNl.
