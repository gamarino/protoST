"Exercise 2 — No write is ever torn, but an increment can be lost.

 Eight actors increment the same counter. There are four versions:
   1. the counter is a plain object, shared by reference;
   2. the counter is an actor;
   3. the total is an Atom (compare-and-swap with retry);
   4. the counter is a plain object with an atomic instance variable
      (protoST 0.17.0): update:with: is the same retry, on the attribute.
 Before running it, write down for each version: what is the result? Is it
 always the same? Can the counter end up in a 'torn' state (neither the old
 value nor the new one)?"

Object subclass: #Counter
  instanceVariableNames: 'n'

Counter >> initialize
  n := 0

Counter >> incr
  n := n + 1

Counter >> n
  ^ n

Object subclass: #Worker

Worker >> hit: aCounter times: k
  1 to: k do: [:i | aCounter incr ].
  ^ k

Worker >> addTo: anAtom times: k
  1 to: k do: [:i | anAtom swap: [:v | v + 1 ] ].
  ^ k

Object subclass: #AtomicCounter
  instanceVariableNames: ''
  atomicNames: 'n'

AtomicCounter >> initialize
  self compareAndSet: #n from: nil to: 0

AtomicCounter >> incr
  ^ self update: #n with: [:v | v + 1 ]

AtomicCounter >> n
  ^ n

Worker >> hitAtomic: aCounter times: k
  1 to: k do: [:i | aCounter incr ].
  ^ k

| plain actor atom fs atomic |
plain := Counter new.
fs := (1 to: 8) collect: [:i | Worker new asActor hit: plain times: 100000 ].
(Future whenAll: fs) wait.
('~ 1. shared object: ', plain n printString, ' of 800000') displayNl.
('~ 1. were increments lost? ', (plain n < 800000) printString) displayNl.

actor := Counter new asActor.
fs := (1 to: 8) collect: [:i | Worker new asActor hit: actor times: 10000 ].
(Future whenAll: fs) wait.
('2. actor: ', actor n wait printString, ' of 80000') displayNl.

atom := Atom on: 0.
fs := (1 to: 8) collect: [:i | Worker new asActor addTo: atom times: 10000 ].
(Future whenAll: fs) wait.
('3. Atom: ', atom value printString, ' of 80000') displayNl.

atomic := AtomicCounter new.
fs := (1 to: 8) collect: [:i | Worker new asActor hitAtomic: atomic times: 10000 ].
(Future whenAll: fs) wait.
('4. atomic variable: ', atomic n printString, ' of 80000') displayNl.
