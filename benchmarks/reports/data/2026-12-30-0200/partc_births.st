"Mutable births per 10 000 evaluations of each Part C case of addendum §6.2
 criterion 5 (explicit-state II, Task 18), measured with
 Smalltalk __mutableBirthCount around a method loop. Values first, then the
 controls. Prints one line per case: births, case."
Object subclass: #PartC instanceVariableNames: 'coll d'.
PartC >> setUp  coll := (1 to: 2) asArray. d := Dictionary new. d at: 1 put: 2.
PartC >> detectArg: n | r | 1 to: n do: [:x | r := coll detect: [:e | e = x] ifNone: [nil]]. ^ r.
PartC >> nested: n | r | 1 to: n do: [:x | r := [:a | [a + 1] value] value: x]. ^ r.
PartC >> assignedOnce: n | r | 1 to: n do: [:x | | t | t := x. r := coll detect: [:e | e = t] ifNone: [nil]]. ^ r.
PartC >> literal: n | r | 1 to: n do: [:x | r := #(1 2 3)]. ^ r.
PartC >> arrow: n | r | 1 to: n do: [:k | r := k -> k]. ^ r.
PartC >> assocKV: n | r | 1 to: n do: [:k | r := Association key: k value: k]. ^ r.
PartC >> associations: n | r | 1 to: n do: [:k | r := d associations]. ^ r.
PartC >> interval: n | r | 1 to: n do: [:k | r := 1 to: k + 1]. ^ r.
PartC >> valueLiteral: n | r | 1 to: n do: [:k | r := #{ k. k }]. ^ r.
PartC >> assignedInside: n | r | 1 to: n do: [:x | | t | t := 0. coll do: [:e | t := t + e]. r := t]. ^ r.
PartC >> assignedAfter: n | r | 1 to: n do: [:x | | t b | t := 0. b := [t]. t := x. r := b value]. ^ r.
PartC >> brace: n | r | 1 to: n do: [:k | r := {k. k}]. ^ r.
PartC >> arrayNew: n | r | 1 to: n do: [:k | r := Array new: 2]. ^ r.
| p n b0 specs |
p := PartC new setUp; yourself. n := 10000.
specs := #( #detectArg: 'detect: capturing an argument (C1)' #nested: 'inner block captures the outer parameter (C1)'
   #assignedOnce: 'temporary assigned once before its block (C1)' #literal: 'literal #(1 2 3) (C2)'
   #arrow: 'k -> k (C3)' #assocKV: 'Association key:value: (C3)' #associations: 'd associations, one entry (C3)'
   #interval: '(1 to: k + 1) not inlined (C4)' #valueLiteral: '#{ k. k } (C5)'
   #assignedInside: 'control: temporary assigned inside its block' #assignedAfter: 'control: temporary assigned after its block'
   #brace: 'control: brace {k. k}' #arrayNew: 'control: Array new: 2' ).
1 to: specs size by: 2 do: [:i | | sel label |
  sel := specs at: i. label := specs at: i + 1.
  b0 := Smalltalk __mutableBirthCount.
  p perform: sel with: n.
  ((Smalltalk __mutableBirthCount - b0) printString , '  ' , label) displayNl].
