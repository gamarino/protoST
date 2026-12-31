"EXPECT: #(0 10000 10000)"
"Explicit-state II, T3 (parent spec §8.1 under contention): one Sensor holds
 one Gauge value in one atomic variable. 4 writer actors each record 2,500
 values drawn from a Random seeded per writer, through update:with: over the
 Gauge constructor, while 4 reader actors each take 2,500 snapshots and check
 low <= last <= high on every one. A reader sees one whole version, never a
 mix of two, so no snapshot violates the invariant. Every actor reports the
 work it did, and the program prints { violations. writes. reads }. The
 final Gauge is checked too: its high is the largest value any writer drew,
 recomputed from the same seeds, and its count is 10,000: count is a field
 every record: increments, so an update that update:with: lost (a writer
 overwriting a newer version) would leave it short. The violation count is
 a sanity check: a snapshot is one immutable value that passed initialize, so
 it holds by construction; the count of 10,000 is the acceptance."
Object valueSubclass: #Gauge instanceVariableNames: 'low high last count'.

Gauge >> initialize
  (low <= last and: [last <= high]) ifFalse: [
    ^ InvalidArgument signal: 'Gauge: low <= last <= high'].

Object subclass: #Sensor atomicNames: 'gauge'.

Sensor >> initialize
  self compareAndSet: #gauge from: nil to: (Gauge low: 0 high: 0 last: 0 count: 0).

Sensor >> record: x
  ^ self update: #gauge with: [:g |
      Gauge low: (g low min: x) high: (g high max: x) last: x count: g count + 1].

Sensor >> snapshot
  ^ gauge.

Object subclass: #Writer instanceVariableNames: ''.
Writer >> record: n into: aSensor seed: k
  | rng made |
  rng := Random seed: k.
  made := 0.
  1 to: n do: [:i | aSensor record: (rng between: 0 and: 100000). made := made + 1].
  ^ made

Object subclass: #Reader instanceVariableNames: ''.
Reader >> read: n from: aSensor
  | bad made |
  bad := 0.
  made := 0.
  1 to: n do: [:i | | g |
    g := aSensor snapshot.
    (g low <= g last and: [g last <= g high]) ifFalse: [bad := bad + 1].
    made := made + 1].
  ^ {bad. made}

| s writers readers wf rf violations writes reads top final |
s := Sensor new.
writers := (1 to: 4) collect: [:i | Writer new asActor].
readers := (1 to: 4) collect: [:i | Reader new asActor].
wf := (1 to: 4) collect: [:i | (writers at: i) record: 2500 into: s seed: 1000 + i].
rf := readers collect: [:r | r read: 2500 from: s].
violations := 0. writes := 0. reads := 0.
wf do: [:f | writes := writes + f wait].
rf do: [:f | | r | r := f wait. violations := violations + (r at: 1). reads := reads + (r at: 2)].
top := 0.
1 to: 4 do: [:i | | rng |
  rng := Random seed: 1000 + i.
  1 to: 2500 do: [:j | top := top max: (rng between: 0 and: 100000)]].
final := s snapshot.
(final high = top and: [final count = 10000 and: [final low = 0 and: [final low <= final last and: [final last <= final high]]]])
  ifTrue: [{violations. writes. reads}]
  ifFalse: [{#finalGauge. final low. final high. final last. final count. top}]
