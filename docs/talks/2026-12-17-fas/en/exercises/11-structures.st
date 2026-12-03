"Exercise 11 — protoCore's structures, seen from Smalltalk.

 An Array and an OrderedCollection keep their contents in a protoCore
 ProtoList (an RRB tree); a String is a rope; strings of up to six bytes
 live inside the word itself. Before running it, write down:
   a) which is more expensive: 100 000 add: or 100 000 addFirst:?
   b) how long does it take to insert ONE element in the middle of 100 000? And 10 000?
   c) how long does it take to build a 10 000-character String with , in a loop?
   d) what do the three comparisons with == print?
 Lines that start with ~ are measurements: they vary from machine to machine."

| n a oc t s |
n := 100000.

"a) Append and prepend."
t := Time millisecondsToRun: [ oc := OrderedCollection new. 1 to: n do: [:i | oc add: i] ].
('~ 100 000 add: ', t printString, ' ms') displayNl.
t := Time millisecondsToRun: [ oc := OrderedCollection new. 1 to: n do: [:i | oc addFirst: i] ].
('~ 100 000 addFirst: ', t printString, ' ms') displayNl.
('first and last after addFirst: ', oc first printString, ' ', oc last printString) displayNl.

"Read and write by index: writing copies one path of the tree."
a := (1 to: n) asArray.
t := Time millisecondsToRun: [ 1 to: n do: [:i | a at: i] ].
('~ 100 000 at: ', t printString, ' ms') displayNl.
t := Time millisecondsToRun: [ 1 to: n do: [:i | a at: i put: 0] ].
('~ 100 000 at:put: ', t printString, ' ms') displayNl.

"b) Insert in the middle. protoCore inserts in O(log n), and since 0.17.3
 add:beforeIndex: is that operation. Up to 0.17.2 the kernel shifted the
 tail element by element: 75 ms per insertion (issue #39)."
t := Time millisecondsToRun: [ oc add: 0 beforeIndex: 50000 ].
('~ one insertion in the middle: ', t printString, ' ms') displayNl.
t := Time millisecondsToRun: [ 1 to: 10000 do: [:i | oc add: i beforeIndex: 50000] ].
('~ 10 000 insertions in the middle: ', t printString, ' ms') displayNl.
('size after inserting: ', oc size printString) displayNl.

"c) Concatenate in a loop: each , builds a rope node, it does not copy."
t := Time millisecondsToRun: [ s := ''. 1 to: 10000 do: [:i | s := s , 'x'] ].
('~ 10 000 concatenations: ', t printString, ' ms') displayNl.
('length: ', s size printString) displayNl.

"d) Up to six bytes, the string is the word: equality is identity."
('''abcdef'' == ''abcdef'': ', ('abcdef' == 'abcdef') printString) displayNl.
('''abcdefg'' == ''abcdefg'': ', ('abcdefg' == 'abcdefg') printString) displayNl.
('#foo == ''foo'': ', (#foo == 'foo') printString) displayNl.
