"EXPECT: findString:startingAt: scales linearly"
"String >> findString:startingAt: scans once from the start index: quadrupling the text before the match must not multiply the time by more than 8 (it was quadratic: a copyFrom:to: that decoded the whole receiver at every position). The minimum of three runs is compared, with a 5 ms floor on the small size, so the bound is generous and not timing-flaky."
| mk run best small large |
mk := [:kb | | ws line |
  line := 'abcdefghijklmnopqrstuvwxyz0123456789éñ.' , (String with: Character lf).
  ws := WriteStream on: String new.
  (kb * 1024 // 40) timesRepeat: [ws nextPutAll: line].
  ws nextPutAll: 'XYZ'.
  ws contents].
run := [:s | s findString: 'XYZ' startingAt: 1].
best := [:s | | t |
  t := nil.
  3 timesRepeat: [| r | r := Time millisecondsToRun: [run value: s].
    (t isNil or: [r < t]) ifTrue: [t := r]].
  t].
small := best value: (mk value: 5).
large := best value: (mk value: 20).
large < (8 * (small max: 5))
  ifTrue: ['findString:startingAt: scales linearly']
  ifFalse: ['findString:startingAt: is superlinear: 5 KB ' , small printString , ' ms, 20 KB ' , large printString , ' ms']
