"EXPECT: size and copyFrom:to: do not grow with the receiver"
"String >> size and copyFrom:to: do not decode the whole receiver: 3000 of each on a 32 KB String must take less than 4 times what they take on a 2 KB one (they were linear in the receiver, a ratio of about 16). The minimum of three runs is compared, with a 5 ms floor on the small size, so the bound is generous and not timing-flaky."
| mk run best small large |
mk := [:kb | | ws line |
  line := 'abcdefghijklmnopqrstuvwxyz0123456789éñ.' , (String with: Character lf).
  ws := WriteStream on: String new.
  (kb * 1024 // 40) timesRepeat: [ws nextPutAll: line].
  ws contents].
run := [:s | 1 to: 3000 do: [:i | | k | k := i \\ 2000 + 1. s size. s copyFrom: k to: k + 39]].
best := [:s | | t |
  t := nil.
  3 timesRepeat: [| r | r := Time millisecondsToRun: [run value: s].
    (t isNil or: [r < t]) ifTrue: [t := r]].
  t].
small := best value: (mk value: 2).
large := best value: (mk value: 32).
large < (4 * (small max: 5))
  ifTrue: ['size and copyFrom:to: do not grow with the receiver']
  ifFalse: ['size and copyFrom:to: grow with the receiver: 2 KB ' , small printString , ' ms, 32 KB ' , large printString , ' ms']
