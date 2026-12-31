"births.st <mode> <n>: the cost of one birth (or one generated read) of each
 kind protoST 0.20.0 changed, n times in a method loop, for `perf stat` on
 the 0.19.3 reference and the 0.20.0 candidate (explicit-state II, Task 18).
 Every mode runs on both builds; value classes are in value_births.st.
 Modes:
   basicnew     P2 basicNew                    (the basicNew primitive, Task 4)
   new          P2 new                         (the frame-free new, no initialize)
   new-init     PI new, initialize assigns two ivars
   ctor         P2 new setA: i b: 1            (an ordinary two-field constructor)
   const-new    C2 a: i b: 1                   (a constantNames: generated constructor, 0.17)
   array-new    Array new: 4
   array-with   Array with: i with: i
   brace        {i. i. i. i}                   (MAKE_ARRAY gathers four operands, a fresh mutable Array)
   literal      #(1 2) size                    (a literal: mutable 0.19.3, immutable 0.20.0)
   assoc        i -> i                         (mutable 0.19.3, a value 0.20.0)
   assoc-sub    A2 new, A2 an Association subclass (class-side new, Task 14)
   interval     (1 to: i \\ 4 + 2) size, not inlined (mutable 0.19.3, a value 0.20.0)
   reader       p a, a hand-written reader on an ordinary class
 Each loop counts its own iterations (or sums what it reads) and the program
 prints `VERIFIED <checksum>`; the expected checksum is checked first."
Object subclass: #P2 instanceVariableNames: 'a b'.
P2 >> a ^ a.
P2 >> setA: x b: y a := x. b := y.
P2 subclass: #PI instanceVariableNames: ''.
PI >> initialize a := 1. b := 2.
Object subclass: #C2 constantNames: 'a b'.
Association subclass: #A2 instanceVariableNames: ''.

Object subclass: #BirthBench instanceVariableNames: ''.
BirthBench >> basicnew: n | s | s := 0. 1 to: n do: [:i | P2 basicNew. s := s + 1]. ^ s.
BirthBench >> new: n | s | s := 0. 1 to: n do: [:i | P2 new. s := s + 1]. ^ s.
BirthBench >> newInit: n | s | s := 0. 1 to: n do: [:i | PI new. s := s + 1]. ^ s.
BirthBench >> ctor: n | s | s := 0. 1 to: n do: [:i | P2 new setA: i b: 1. s := s + 1]. ^ s.
BirthBench >> constNew: n | s | s := 0. 1 to: n do: [:i | C2 a: i b: 1. s := s + 1]. ^ s.
BirthBench >> arrayNew: n | s | s := 0. 1 to: n do: [:i | Array new: 4. s := s + 1]. ^ s.
BirthBench >> arrayWith: n | s | s := 0. 1 to: n do: [:i | Array with: i with: i. s := s + 1]. ^ s.
BirthBench >> brace: n | s | s := 0. 1 to: n do: [:i | {i. i. i. i}. s := s + 1]. ^ s.
BirthBench >> literal: n | s | s := 0. 1 to: n do: [:i | s := s + #(1 2) size]. ^ s // 2.
BirthBench >> assoc: n | s | s := 0. 1 to: n do: [:i | i -> i. s := s + 1]. ^ s.
BirthBench >> assocSub: n | s | s := 0. 1 to: n do: [:i | A2 new. s := s + 1]. ^ s.
BirthBench >> interval: n | s | s := 0. 1 to: n do: [:i | s := s + (1 to: i \\ 4 + 2) size]. ^ s.
BirthBench >> reader: n | s p | s := 0. p := P2 new setA: 1 b: 2. 1 to: n do: [:i | s := s + p a]. ^ s.

| mode n o expected r sel |
mode := Smalltalk arguments first.
n := (Smalltalk arguments at: 2) asNumber.
o := BirthBench new.
sel := #('basicnew' #basicnew: 'new' #new: 'new-init' #newInit: 'ctor' #ctor:
  'const-new' #constNew: 'array-new' #arrayNew: 'array-with' #arrayWith: 'brace' #brace:
  'literal' #literal: 'assoc' #assoc: 'assoc-sub' #assocSub: 'interval' #interval:
  'reader' #reader:).
r := nil.
1 to: sel size by: 2 do: [:k | (sel at: k) = mode ifTrue: [r := sel at: k + 1]].
r isNil ifTrue: [Error signal: 'births: unknown mode ' , mode printString].
"interval: (1 to: i \\ 4 + 2) has i \\ 4 + 2 elements (an exact integer range)."
expected := n.
mode = 'interval' ifTrue: [expected := 0. 1 to: n do: [:i | expected := expected + (i \\ 4) + 2]].
r := o perform: r with: n.
r = expected ifFalse: [Error signal: 'births ' , mode , ': ' , r printString , ', expected ' , expected printString].
('VERIFIED ' , r printString) displayNl.
