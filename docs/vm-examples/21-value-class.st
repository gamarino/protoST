Object valueSubclass: #Span
  instanceVariableNames: 'low high'.

Span >> initialize
  low > high ifTrue: [^ nil].
  #(1 2) do: [:e | high := high + e]

(Span low: 1 high: 5) high printNl.
