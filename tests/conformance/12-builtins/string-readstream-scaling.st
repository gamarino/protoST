"EXPECT: ReadStream on: aString scales linearly"
"A ReadStream on a String reads every character in linear time: quadrupling the text must not multiply the time by more than 8 (atEnd sent size, which decoded the whole String, at every next). The minimum of three runs is compared, with a 5 ms floor on the small size, so the bound is generous and not timing-flaky."
| mk run best small large |
mk := [:kb | | ws line |
  line := 'abcdefghijklmnopqrstuvwxyz0123456789éñ.' , (String with: Character lf).
  ws := WriteStream on: String new.
  (kb * 1024 // 40) timesRepeat: [ws nextPutAll: line].
  ws contents].
run := [:s | | rs n | rs := ReadStream on: s. n := 0. [rs atEnd] whileFalse: [rs next. n := n + 1]. n].
best := [:s | | t |
  t := nil.
  3 timesRepeat: [| r | r := Time millisecondsToRun: [run value: s].
    (t isNil or: [r < t]) ifTrue: [t := r]].
  t].
small := best value: (mk value: 5).
large := best value: (mk value: 20).
large < (8 * (small max: 5))
  ifTrue: ['ReadStream on: aString scales linearly']
  ifFalse: ['ReadStream on: aString is superlinear: 5 KB ' , small printString , ' ms, 20 KB ' , large printString , ' ms']
