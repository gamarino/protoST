"EXPECT: #(5 0)"
"Explicit-state spec §5.3, addendum A6: a ^ in initialize only ends that
 initializer; its value is ignored, and the value is born with the fields as
 they are at that point: for low: 5 high: 1, low is still 5. Without the ^
 the initializer runs to its end (low: 1 high: 5 gives low 0)."
Object valueSubclass: #Span
  instanceVariableNames: 'low high'.

Span >> initialize
  low > high ifTrue: [^ 99].
  low := 0

{ (Span low: 5 high: 1) low. (Span low: 1 high: 5) low }
