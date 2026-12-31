"EXPECT: #(6 4)"
"Explicit-state spec §5.3 (maintainer, 2026-11-23, Q1), conformance 7: the
 pre-birth initializers are chained automatically, root first. Kid's
 initialize sees the x that Base's initialize normalised; Kid2 has no
 initialize, and Base's still runs for it."
Object valueSubclass: #Base
  instanceVariableNames: 'x'.

Base >> initialize
  x := x abs.

Base valueSubclass: #Kid
  instanceVariableNames: ''
  derivedNames: 'twice'.

Kid >> initialize
  twice := x * 2.

Base valueSubclass: #Kid2
  instanceVariableNames: ''.

{ (Kid x: -3) twice. (Kid2 x: -4) x }
