"EXPECT: #(2 3 9)"
"Addendum A6, plan decision D-e, pre-flight ruling C7 (review focus 1): a ^
 in a real block whose home is initialize lands on the pre-birth frame, which
 continues at its epilogue instead of returning. Both landing sites: the
 block of do: runs in a nested engine (the NonLocalReturn is caught), the
 block sent value: runs in the initializer's engine (the RETURN handler
 finds the home). The blocks capture the field low, so the epilogue reads it
 through its captured binding (pre-flight ruling C6); the statement after
 the ^ never runs."
Object valueSubclass: #Span
  instanceVariableNames: 'low high'.

Span >> initialize
  #(1 2) do: [:e | e = 2 ifTrue: [low := e. ^ nil]]

Object valueSubclass: #Span2
  instanceVariableNames: 'low high'.

Span2 >> initialize
  [:e | low := e. ^ nil] value: 3.
  low := 99

{ (Span low: 0 high: 9) low. (Span2 low: 1 high: 9) low. (Span2 low: 1 high: 9) high }
