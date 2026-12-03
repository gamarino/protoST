"Exercise 8 — Actor semantics, case by case.

 Before running it, write down what each number prints:
   1. which messages to the proxy do NOT return a Future?
   2. two actors waiting for each other;
   3. the same exchange chained with thenDo: instead of wait;
   4. an actor that returns another actor's Future: is it flattened?
   5. an error inside the actor, received by whoever waits;
   6. the state of the actor after that error."

Object subclass: #Pair
  instanceVariableNames: 'other balance'

Pair >> initialize
  balance := 100

Pair >> other: p
  other := p

Pair >> ping
  ^ other pong wait

Pair >> pong
  ^ other value wait

Pair >> value
  ^ 42

Pair >> pingWithoutWaiting
  ^ other value

Pair >> withdraw: n
  balance := balance - n.
  n > 50 ifTrue: [ ^ self error: 'too much' ].
  ^ balance

Pair >> balance
  ^ balance

| a b f |
a := Pair new asActor.
b := Pair new asActor.
(a other: b) wait.
(b other: a) wait.

Transcript showCr: '1. ', a printString, ' / isNil: ', a isNil printString,
  ' / balance: ', a balance class name.
Transcript showCr: '2. ', ([ a ping wait ] on: Error do: [:e | e messageText copyFrom: 1 to: 9 ]).
f := Future new.
b value thenDo: [:v | f resolve: v + 1 ].
Transcript showCr: '3. ', f wait printString.
Transcript showCr: '4. ', a pingWithoutWaiting wait printString.
Transcript showCr: '5. ', ([ (a withdraw: 70) wait ] on: Error do: [:e | e class name, ': ', e messageText ]).
Transcript showCr: '6. balance after the error: ', a balance wait printString.
