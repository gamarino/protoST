"EXPECT: true"
"Parent explicit-state spec, conformance 33: one value read by many actors.
 A Ledger value holds a name and a ValueSequence of 1,000 amounts; it is
 passed as is, without a proxy, to 16 actors, each of which sums the amounts
 20 times. Every actor answers the same sum, the one computed before they
 started, and the value is unchanged afterwards."
Object valueSubclass: #Ledger instanceVariableNames: 'name amounts'.

Object subclass: #Summer instanceVariableNames: ''.
Summer >> sum: aLedger times: n
  | total |
  total := nil.
  1 to: n do: [:i | | t |
    t := aLedger amounts inject: 0 into: [:acc :e | acc + e].
    (total isNil or: [total = t]) ifFalse: [^ nil].
    total := t].
  ^ {aLedger name. total}

| amounts ledger expected futures answers |
amounts := ValueSequence new.
1 to: 1000 do: [:i | amounts := amounts with: i * 3].
ledger := Ledger name: 'shared' amounts: amounts.
expected := ledger amounts inject: 0 into: [:acc :e | acc + e].
futures := (1 to: 16) collect: [:i | Summer new asActor sum: ledger times: 20].
answers := futures collect: [:f | f wait].
((answers allSatisfy: [:a | a = {'shared'. expected}])
  and: [expected = 1501500 and: [ledger amounts == amounts]])
  ifTrue: [true]
  ifFalse: [{expected. answers} printString]
