"EXPECT: lines scales linearly"
"String >> lines copies each line once: quadrupling the text must not multiply the time by more than 8 (a linear method gives about 4, the old quadratic one about 20). The minimum of three runs is compared, with a 5 ms floor on the small size, so the bound is generous and not timing-flaky."
| mk best small large |
mk := [:kb | | ws line |
  line := 'abcdefghijklmnopqrstuvwxyz0123456789éñ.' , (String with: Character lf).
  ws := WriteStream on: String new.
  (kb * 1024 // 40) timesRepeat: [ws nextPutAll: line].
  ws contents].
best := [:s | | t |
  t := nil.
  3 timesRepeat: [| r | r := Time millisecondsToRun: [s lines].
    (t isNil or: [r < t]) ifTrue: [t := r]].
  t].
small := best value: (mk value: 10).
large := best value: (mk value: 40).
large < (8 * (small max: 5))
  ifTrue: ['lines scales linearly']
  ifFalse: ['lines is superlinear: 10 KB ' , small printString , ' ms, 40 KB ' , large printString , ' ms']
