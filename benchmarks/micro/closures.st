"closures.st: closure-heavy code over captured arguments (explicit-state II
 Part C, C1: a block that captures only arguments, self or temporaries
 assigned once before it gets a sealed, immutable environment in 0.20.0; in
 0.19.3 each activation that declares a captured name makes a mutable
 environment). Each method runs one of detect:ifNone:, inject:into: and do:
 over a 16-element Array held in an instance variable (not a literal) with a
 block that captures the method's argument; the control assigns a temporary
 inside its block, which stays a mutable environment on both builds.
 Prints one line per operation (name, calls, nanoseconds per call), then
 `VERIFIED <checksum>`, the sum of every call's answer, checked against the
 expected value first."
Object subclass: #ClosureBench instanceVariableNames: 'data acc'.
ClosureBench >> setUp  data := (1 to: 16) asArray.
ClosureBench >> detectArg: x  ^ data detect: [:e | e = x] ifNone: [0].
ClosureBench >> injectArg: x  ^ data inject: 0 into: [:sum :e | sum + (e * x)].
ClosureBench >> doArg: x  acc := 0. data do: [:e | acc := acc + (e + x)]. ^ acc.
ClosureBench >> doTemp: x | t | t := 0. data do: [:e | t := t + (e + x)]. ^ t.
ClosureBench >> run: sel times: n | s | s := 0.
  1 to: n do: [:i | s := s + (self perform: sel with: i \\ 16 + 1)]. ^ s.

| o n total check |
o := ClosureBench new setUp; yourself.
n := 200000.
total := 0.
check := [:name :sel :expected | | r us |
  us := Time microsecondClockValue.
  r := o run: sel times: n.
  us := Time microsecondClockValue - us.
  r = expected ifFalse: [Error signal: name , ' answered ' , r printString , ', expected ' , expected printString].
  total := total + r.
  (name , ' ' , n printString , ' ' , (us * 1000 // n) printString , ' ns') displayNl].
"x cycles 1..16; detect answers x; inject answers 136 x; do: answers 136 + 16 x."
check value: 'detect:ifNone: (captures an argument)' value: #detectArg: value: (n // 16) * 136.
check value: 'inject:into: (captures an argument)' value: #injectArg: value: (n // 16) * 136 * 136.
check value: 'do: (captures an argument, writes an ivar)' value: #doArg: value: (n // 16) * (16 * 136 + (16 * 136)).
check value: 'do: (control: assigns a captured temporary)' value: #doTemp: value: (n // 16) * (16 * 136 + (16 * 136)).
('VERIFIED ' , total printString) displayNl.
