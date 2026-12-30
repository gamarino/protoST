"EXPECT: true"
"ENV: PROTOCORE_HEAP_LIMIT_CELLS=100000"
"Explicit-state II, T6: values born on one actor and read on another while
 the collector runs. With the heap limit above, one producer actor builds
 20,000 Span values in batches of 100, each batch a ValueSequence grown with
 with:, and sends every batch to a consumer actor, which sums high - low over
 each value it receives. The batches are reachable only from the messages in
 flight and the consumer's frames, so a collection that lost one would show
 as a wrong sum or a crash. The expected sum is computed independently from
 the same formula over plain integers; the program also checks that the
 consumer saw 20,000 values in 200 batches."
Object valueSubclass: #Span instanceVariableNames: 'low high'.

Span >> initialize
  low <= high ifFalse: [^ InvalidArgument signal: 'Span: low <= high'].

Object subclass: #Consumer instanceVariableNames: 'sum count batches'.
Consumer >> initialize
  sum := 0. count := 0. batches := 0.
Consumer >> accept: aBatch
  aBatch do: [:span | sum := sum + (span high - span low). count := count + 1].
  batches := batches + 1.
  ^ aBatch size
Consumer >> totals
  ^ {sum. count. batches}

Object subclass: #Producer instanceVariableNames: ''.
Producer >> produce: n by: size into: aConsumer
  | futures accepted |
  futures := OrderedCollection new.
  0 to: n - 1 by: size do: [:base | | batch |
    batch := ValueSequence new.
    1 to: size do: [:j | | i |
      i := base + j.
      batch := batch with: (Span low: i high: i + (i * 7 \\ 13))].
    futures add: (aConsumer accept: batch)].
  accepted := 0.
  futures do: [:f | accepted := accepted + f wait].
  ^ accepted

| consumer producer accepted expected totals |
consumer := Consumer new asActor.
producer := Producer new asActor.
accepted := (producer produce: 20000 by: 100 into: consumer) wait.
expected := 0.
1 to: 20000 do: [:i | expected := expected + (i * 7 \\ 13)].
totals := consumer totals wait.
(accepted = 20000 and: [totals = {expected. 20000. 200}])
  ifTrue: [true]
  ifFalse: [{accepted. totals. expected} printString]
