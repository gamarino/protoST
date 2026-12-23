"EXPECT: occurrencesOfString: scales linearly"
"String >> occurrencesOfString: is linear: quadrupling the text must not multiply the time by more than 8 (it was quadratic: each search re-read the whole receiver). The minimum of three runs is compared, with a 5 ms floor on the small size, so the bound is generous and not timing-flaky."
| mk run best small large |
mk := [:kb | | ws line |
  line := 'abcdefghijklmnopqrstuvwxyz0123456789éñ.' , (String with: Character lf).
  ws := WriteStream on: String new.
  (kb * 1024 // 40) timesRepeat: [ws nextPutAll: line].
  ws contents].
run := [:s | s occurrencesOfString: 'ñ.'].
best := [:s | | t |
  t := nil.
  3 timesRepeat: [| r | r := Time millisecondsToRun: [run value: s].
    (t isNil or: [r < t]) ifTrue: [t := r]].
  t].
small := best value: (mk value: 5).
large := best value: (mk value: 20).
large < (8 * (small max: 5))
  ifTrue: ['occurrencesOfString: scales linearly']
  ifFalse: ['occurrencesOfString: is superlinear: 5 KB ' , small printString , ' ms, 20 KB ' , large printString , ' ms']
