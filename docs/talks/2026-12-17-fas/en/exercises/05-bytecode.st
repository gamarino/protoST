"Exercise 5 — Reading the bytecode.

 Before running  protost --disasm 05-bytecode.st  (or reading
 docs/vm-examples/*.txt if your protost has no --disasm), predict for
 each method:
   a) which variables live in the captured dictionary
      (MAKE_CAPTURED / PUSH_CAPTURED) and which in the frame (PUSH_LOCAL)?
   b) which blocks are inlined (no PUSH_BLOCK appears) and which are not?
   c) where do BIN_INT_ADD, BIN_INT_MUL, IVAR_GROUP and
      JUMP_IF_NOT_BOOL appear? What runs if the receiver of an inlined
      ifTrue:ifFalse: is not a Boolean (look for DEOPT_ENTER)?
   d) in #counters: do the three blocks share one variable or does each
      one have its own?"

Object subclass: #Sample
  instanceVariableNames: 'x y z'

Sample >> sumUpTo: n
  | s |
  s := 0.
  1 to: n do: [:i | s := s + i ].
  ^ s

Sample >> sumWithBlock: n
  | s |
  s := 0.
  (1 to: n) do: [:i | s := s + i ].
  ^ s

Sample >> x: ax y: ay
  x := ax.
  y := ay.
  z := 0

Sample >> sign: n
  ^ n > 0 ifTrue: [ 1 ] ifFalse: [ n < 0 ifTrue: [ -1 ] ifFalse: [ 0 ] ]

Sample >> counters
  ^ (1 to: 3) collect: [:i | | c | c := i * 10. [ c := c + 1 ] ]

| m blocks |
m := Sample new.
(m sumUpTo: 10) printNl.
(m sumWithBlock: 10) printNl.
(m x: 1 y: 2) printNl.
(m sign: -5) printNl.
blocks := m counters.
blocks first value.
blocks first value.
(blocks collect: [:b | b value ]) printNl.
