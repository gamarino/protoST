"EXPECT: true"
"ENV: PROTOCORE_HEAP_LIMIT_CELLS=100000"
"Explicit-state II, T7: value collections shared by actors without a proxy,
 under collector pressure. One ValueMap of 1,000 entries and one
 ValueSequence of 1,000 elements are given to 8 reader actors, each of which
 folds a checksum over both 50 times, while a ninth actor churns new value
 collections to drive collections. Each reader answers the checksum of its
 last fold, or nil if any of its 50 folds differed; every reader must answer
 the checksum the main program computed before the readers started."
Object subclass: #Folder instanceVariableNames: ''.
Folder >> checksumOf: aMap and: aSequence
  | c |
  c := 0.
  aMap keysAndValuesDo: [:k :v | c := c + (k * v) \\ 1000003].
  aSequence doWithIndex: [:e :i | c := c + (e * i) \\ 1000003].
  ^ c
Folder >> fold: aMap and: aSequence times: n
  | first |
  first := self checksumOf: aMap and: aSequence.
  2 to: n do: [:i | (self checksumOf: aMap and: aSequence) = first ifFalse: [^ nil]].
  ^ first

Object subclass: #Churner instanceVariableNames: ''.
Churner >> churn: n
  | made |
  made := 0.
  1 to: n do: [:round | | m s |
    m := ValueMap new.
    s := ValueSequence new.
    1 to: 100 do: [:i | m := m withAt: i put: round. s := s with: i + round].
    made := made + m size + s size].
  ^ made

| map seq expected readers churner futures churned answers |
map := ValueMap new.
1 to: 1000 do: [:i | map := map withAt: i put: i * 3 + 1].
seq := ValueSequence new.
1 to: 1000 do: [:i | seq := seq with: i * i].
expected := Folder new checksumOf: map and: seq.
readers := (1 to: 8) collect: [:i | Folder new asActor].
churner := Churner new asActor.
churned := churner churn: 200.
futures := readers collect: [:r | r fold: map and: seq times: 50].
answers := futures collect: [:f | f wait].
((answers allSatisfy: [:a | a = expected]) and: [churned wait = 40000])
  ifTrue: [true]
  ifFalse: [{expected. answers} printString]
