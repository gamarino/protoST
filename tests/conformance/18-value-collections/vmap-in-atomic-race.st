"EXPECT: 8000"
"Explicit-state II, T8: a ValueMap in one atomic variable, updated by many
 actors. 8 actors each send 1,000 update: #index with: [:m | m withAt: key
 put: key] with keys distinct per actor. A compare-and-set that loses re-runs
 the pure block on the newer map, so no entry is lost: the final map holds
 exactly 8,000 entries, each key mapped to itself. Every actor reports the
 updates it made, and the program checks that total too."
Object subclass: #Registry atomicNames: 'index'.

Registry >> initialize
  self compareAndSet: #index from: nil to: ValueMap new.

Registry >> register: key
  ^ self update: #index with: [:m | m withAt: key put: key].

Registry >> index
  ^ index.

Object subclass: #Registrar instanceVariableNames: ''.
Registrar >> register: n from: base into: aRegistry
  | made |
  made := 0.
  1 to: n do: [:i | aRegistry register: base + i. made := made + 1].
  ^ made

| reg futures made m |
reg := Registry new.
futures := (0 to: 7) collect: [:a | Registrar new asActor register: 1000 from: a * 1000 into: reg].
made := 0.
futures do: [:f | made := made + f wait].
m := reg index.
(made = 8000 and: [(1 to: 8000) allSatisfy: [:k | (m at: k ifAbsent: [nil]) = k]])
  ifTrue: [m size]
  ifFalse: [{made. m size} printString]
