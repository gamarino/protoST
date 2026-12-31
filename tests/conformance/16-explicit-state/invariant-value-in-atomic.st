"EXPECT: #(true 50)"
"Explicit-state spec §8.1, conformance 46: fields that change together form
 one value held in one atomic variable; every change is an update:with:
 over the value's constructor. Run sequentially: 100 records of values in
 0..50; the snapshot is one whole version that passed initialize."
Object valueSubclass: #Gauge instanceVariableNames: 'low high last'.

Gauge >> initialize
  (low <= last and: [last <= high]) ifFalse: [
    ^ InvalidArgument signal: 'Gauge: low <= last <= high'].

Object subclass: #Sensor atomicNames: 'gauge'.

Sensor >> initialize
  self compareAndSet: #gauge from: nil to: (Gauge low: 0 high: 0 last: 0).

Sensor >> record: x
  ^ self update: #gauge with: [:g |
      Gauge low: (g low min: x) high: (g high max: x) last: x].

Sensor >> snapshot
  ^ gauge.

| s snap |
s := Sensor new.
1 to: 100 do: [:i | s record: i * 37 \\ 51].
snap := s snapshot.
{ (snap low <= snap last and: [snap last <= snap high]). snap high }
