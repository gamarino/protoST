"EXPECT: #('VX is a value class: make one with x:' 'VX is a value class: make one with x:' 'VX is a value class: make one with x:' 'VZ is a value class: make one with x:' 'VZ is a value class: make one with x:' 'VZ is a value class: make one with x:' 1)"
"0.20.1 review focus 2, V5 (S57): a value class composed with Exception
 behaviour, by uses: or by addBehavior:, understands Exception's class-side
 signal and signal:, which allocate through the generic allocator, not
 through a send of basicNew. In 0.20.0 they made a mutable, writable value.
 Each refuses now, and the generated constructor still answers a value."
Object valueSubclass: #VX instanceVariableNames: 'x' uses: {Exception}.
Object valueSubclass: #VZ instanceVariableNames: 'x'.
VZ addBehavior: Error.
| t |
t := [:blk | blk on: Error do: [:e | e messageText]].
{ t value: [VX signal]. t value: [VX signal: 'a']. t value: [VX new signal: 'c'].
  t value: [VZ signal]. t value: [VZ signal: 'b']. t value: [VZ new signal: 'd'].
  (VX x: 1) x }
