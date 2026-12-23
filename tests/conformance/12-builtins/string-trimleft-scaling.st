"EXPECT: trimLeft scales linearly"
"String >> trimLeft (and trimSeparators, trimmed) is linear in the leading separators: quadrupling them must not multiply the time by more than 8 (size was evaluated, decoding the whole receiver, at every one). The minimum of three runs is compared, with a 5 ms floor on the small size, so the bound is generous and not timing-flaky."
| mk run best small large |
mk := [:kb | | ws line |
  line := '                                       ' , (String with: Character tab).
  ws := WriteStream on: String new.
  (kb * 1024 // 40) timesRepeat: [ws nextPutAll: line].
  ws nextPutAll: 'ñx '.
  ws contents].
run := [:s | s trimLeft].
best := [:s | | t |
  t := nil.
  3 timesRepeat: [| r | r := Time millisecondsToRun: [run value: s].
    (t isNil or: [r < t]) ifTrue: [t := r]].
  t].
small := best value: (mk value: 10).
large := best value: (mk value: 40).
large < (8 * (small max: 5))
  ifTrue: ['trimLeft scales linearly']
  ifFalse: ['trimLeft is superlinear: 10 KB ' , small printString , ' ms, 40 KB ' , large printString , ' ms']
