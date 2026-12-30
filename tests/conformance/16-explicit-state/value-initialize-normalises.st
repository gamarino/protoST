"EXPECT: 2"
"Explicit-state spec §5.3, conformance 4: initialize assigns a field, here to
 normalise the received values; the value is born with the normalised ones."
Object valueSubclass: #Span
  instanceVariableNames: 'low high'.

Span >> initialize
  low > high ifTrue: [ | t | t := low. low := high. high := t ].

(Span low: 5 high: 2) low
