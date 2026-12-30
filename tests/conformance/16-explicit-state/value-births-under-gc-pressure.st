"EXPECT: true"
"ENV: PROTOCORE_HEAP_LIMIT_CELLS=100000"
"Explicit-state II, T6: values born on one actor and read on another while
 the collector runs. With the heap limit above, one producer actor builds
 60,000 Span values in batches of 100, each batch a ValueSequence grown with
 with:, and sends every batch to a consumer actor, which sums high - low over
 each value it receives. The batches are reachable only from the messages in
 flight and the consumer's frames, so a collection that lost one would show
 as a wrong sum or a crash. The expected sum is computed independently from
 the same formula over plain integers; the program also checks that the
 consumer saw 60,000 values in 600 batches.
 Collections, measured (no Smalltalk-visible counter exists): 2 fixed-limit
 cycles in each of 3 runs on the release build and on the ThreadSanitizer
 build (protoCore 3.7.2, 2026-12-30). The plan's 20,000 values ran 0 cycles
 (40,000: 1). Re-check after a protoCore heap change, expecting at least 1:
   PROTOCORE_HEAP_LIMIT_CELLS=100000 PROTOCORE_HEAP_TRACE=1 \
     protost --print-last value-births-under-gc-pressure.st 2>&1 >/dev/null \
     | grep -c 'fixed cycle'"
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
accepted := (producer produce: 60000 by: 100 into: consumer) wait.
expected := 0.
1 to: 60000 do: [:i | expected := expected + (i * 7 \\ 13)].
totals := consumer totals wait.
(accepted = 60000 and: [totals = {expected. 60000. 600}])
  ifTrue: [true]
  ifFalse: [{accepted. totals. expected} printString]
