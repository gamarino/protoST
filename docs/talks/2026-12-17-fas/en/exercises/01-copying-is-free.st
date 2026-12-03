"Exercise 1 — Identity, state and value.

 A protoST Array is a mutable object (an identity) that points to an
 immutable snapshot (a value: a protoCore persistent list).
 Before running it, write down:
   a) how long does it take to copy an Array of one million elements?
   b) how long do 100 000 at:put: take on the copy?
   c) what does the alias line print?
   d) what happens with the String?
 Lines that start with ~ are measurements: they vary from machine to machine."

| big copy alias t1 t2 |
big := (1 to: 1000000) asArray.
t1 := Time millisecondsToRun: [ copy := big copy ].
t2 := Time millisecondsToRun: [ 1 to: 100000 do: [:i | copy at: i put: 0 ] ].
('~ copy of 1M elements: ', t1 printString, ' ms') displayNl.
('~ 100 000 at:put: on the copy: ', t2 printString, ' ms') displayNl.
('original untouched: ', ((big at: 1) = 1) printString) displayNl.
('copy modified: ', ((copy at: 1) = 0) printString) displayNl.

"An alias is the same identity: it sees the change."
alias := big.
big at: 1 put: 42.
('the alias sees the change: ', (alias at: 1) printString) displayNl.

"A String has no mutable identity behind it: it is the value itself."
[ 'abc' copy at: 1 put: $x ]
  on: Error
  do: [:e | ('String: ', e class name) displayNl ].
('a', 'bc') displayNl.
