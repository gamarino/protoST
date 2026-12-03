"Exercise 6 — Non-local return without reified contexts.

 In protoST frames are not objects: they are integer records over a
 per-thread array of slots. Knowing whether a block's 'home' is still alive
 is resolved with a thread-local registry of live engines.
 Before running it, write down what happens in each case:
   1. ^ inside a block run by the do: primitive
   2. ^ from a block whose method has already returned
   3. ensure: when the protected block exits through ^
   4. ^ from a block sent to ANOTHER actor, while the home method
      is still alive, waiting for the reply."

Object subclass: #Finder

Finder >> firstGreaterThan: n in: coll
  coll do: [:e | e > n ifTrue: [ ^ e ] ].
  ^ nil

Finder >> makeEscape
  ^ [:x | ^ x * 10 ]

Finder >> withCleanup
  [ #(1 2 3) do: [:i | i = 2 ifTrue: [ ^ i ] ] ]
    ensure: [ Transcript showCr: '3. ensure ran' ].
  ^ 0

Finder >> fromAnotherActor
  | other |
  other := Runner new asActor.
  ^ (other run: [ ^ #fromTheBlock ]) wait

Object subclass: #Runner

Runner >> run: aBlock
  ^ aBlock value

| b escape |
b := Finder new.
Transcript showCr: '1. ', (b firstGreaterThan: 3 in: #(1 2 5 7)) printString.
escape := b makeEscape.
Transcript showCr: '2. ', ([ escape value: 4 ] on: Error do: [:e | e class name ]).
Transcript showCr: '3. returned ', b withCleanup printString.
[ b fromAnotherActor ] on: Error do: [:e |
  Transcript showCr: '4. ', e class name.
  "The text changed in 0.8.0: what does yours say, and is it true?"
  Transcript showCr: '~ 4. ', e messageText ].
