"Mutable births per call of each closures.st operation on 0.20.0 (Task 18
 fix round 1): the same class and methods as benchmarks/micro/closures.st,
 10 000 calls each, counted with Smalltalk __mutableBirthCount."
Object subclass: #ClosureBench instanceVariableNames: 'data acc'.
ClosureBench >> setUp  data := (1 to: 16) asArray.
ClosureBench >> detectArg: x  ^ data detect: [:e | e = x] ifNone: [0].
ClosureBench >> injectArg: x  ^ data inject: 0 into: [:sum :e | sum + (e * x)].
ClosureBench >> doArg: x  acc := 0. data do: [:e | acc := acc + (e + x)]. ^ acc.
ClosureBench >> doTemp: x | t | t := 0. data do: [:e | t := t + (e + x)]. ^ t.
ClosureBench >> run: sel times: n | s | s := 0.
  1 to: n do: [:i | s := s + (self perform: sel with: i \\ 16 + 1)]. ^ s.
| o b0 |
o := ClosureBench new setUp; yourself.
#(#detectArg: #injectArg: #doArg: #doTemp:) do: [:sel |
  b0 := Smalltalk __mutableBirthCount.
  o run: sel times: 10000.
  (sel , ' births per 10000 calls: ' , (Smalltalk __mutableBirthCount - b0) printString) displayNl].
