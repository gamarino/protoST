"collection_write.st: writes into collections, the sites where protoST 0.20.0
 added one pointer comparison (a write into a literal Array is refused;
 explicit-state II Task 13): Array at:put:, OrderedCollection add: and
 Dictionary at:put:, each in a method loop of n iterations. Prints one line
 per operation (name, iterations, nanoseconds per iteration), then
 `VERIFIED <checksum>`, checked against the expected value first."
Object subclass: #WriteBench instanceVariableNames: ''.
WriteBench >> arrayAtPut: n | a s | a := Array new: 8. s := 0.
  1 to: n do: [:i | a at: i \\ 8 + 1 put: i]. a do: [:e | s := s + e]. ^ s.
WriteBench >> ocAdd: n | c | c := OrderedCollection new.
  1 to: n do: [:i | c add: i]. ^ c size.
WriteBench >> dictAtPut: n | d | d := Dictionary new.
  1 to: n do: [:i | d at: i \\ 64 put: i]. ^ d size.

| o n total check |
o := WriteBench new.
n := 300000.
total := 0.
check := [:name :sel :expected | | r us |
  us := Time microsecondClockValue.
  r := o perform: sel with: n.
  us := Time microsecondClockValue - us.
  r = expected ifFalse: [Error signal: name , ' answered ' , r printString , ', expected ' , expected printString].
  total := total + r.
  (name , ' ' , n printString , ' ' , (us * 1000 // n) printString , ' ns') displayNl].
"The last eight writes (n-7 .. n) stay in the Array."
check value: 'Array at:put:' value: #arrayAtPut: value: ((n - 7 to: n) inject: 0 into: [:a :b | a + b]).
check value: 'OrderedCollection add:' value: #ocAdd: value: n.
check value: 'Dictionary at:put:' value: #dictAtPut: value: 64.
('VERIFIED ' , total printString) displayNl.
