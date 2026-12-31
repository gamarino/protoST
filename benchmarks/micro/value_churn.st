"value_churn.st <mode> <rounds> <per>: the value churn flatness benchmark
 (explicit-state II addendum §6.2 criterion 3; the shape of the F1 report's
 rt5.st).

 Each round runs <per> churn operations of the mode, every result dropped,
 then times 10 x 200 000 `Array new: 4` with Time millisecondClockValue and
 prints `ROUND <r> <writes so far> <ms per 200000>`. Modes:
   put     (Array new: 2) at: 1 put: k        rt5's mutable churn, the baseline
   seq     (ValueSequence new: 2) withAt: 1 put: k
   value   Pair a: k b: k                     a two-field value class
   withx   p withA: k                         p one live Pair
   map     ValueMap new withAt: k put: k

 The mutable birth and handle counts are read around each round's churn
 phase only, never around the timed phase (which alone makes 2 000 000
 mutable births per round), and __mutableHandleCount is never called inside
 a timed phase. At the end the program prints
   BIRTHS <before> <after>    after = before + the births of all churn phases
   HANDLES <before> <after>   after = before + the handle-count rises of all churn phases
                              (-1 -1 when any handle count answered -1, an incomplete scan)
   VERIFIED <n>               n counted by the churn loops themselves (rounds * per)

 The `put` mode also runs on a build older than 0.20.0 (no value classes, no
 counters), which is how the baseline is reproduced on the 0.19.3 reference;
 there the program prints `BIRTHS unavailable` and `HANDLES unavailable`."
| mode rounds per writes births handles b0 h0 hb ha bb incomplete counters p t0 ms |
mode := Smalltalk arguments first.
rounds := (Smalltalk arguments at: 2) asNumber.
per := (Smalltalk arguments at: 3) asNumber.
(#('put' 'seq' 'value' 'withx' 'map') includes: mode)
  ifFalse: [Error signal: 'value_churn: unknown mode ' , mode printString].
counters := [Smalltalk __mutableBirthCount. true] on: Error do: [:e | false].
mode = 'put' ifFalse: [
  counters ifFalse: [Error signal: 'value_churn: this build has no mutable counters'].
  Object valueSubclass: #Pair instanceVariableNames: 'a b'.
  p := Pair a: 0 b: 0].
writes := 0. births := 0. handles := 0. incomplete := false.
counters ifTrue: [
  b0 := Smalltalk __mutableBirthCount.
  h0 := Smalltalk __mutableHandleCount.
  h0 < 0 ifTrue: [incomplete := true]].
1 to: rounds do: [:r |
  counters ifTrue: [
    hb := Smalltalk __mutableHandleCount.
    bb := Smalltalk __mutableBirthCount].
  mode = 'put' ifTrue: [1 to: per do: [:k | (Array new: 2) at: 1 put: k. writes := writes + 1]].
  mode = 'seq' ifTrue: [1 to: per do: [:k | (ValueSequence new: 2) withAt: 1 put: k. writes := writes + 1]].
  mode = 'value' ifTrue: [1 to: per do: [:k | Pair a: k b: k. writes := writes + 1]].
  mode = 'withx' ifTrue: [1 to: per do: [:k | p withA: k. writes := writes + 1]].
  mode = 'map' ifTrue: [1 to: per do: [:k | ValueMap new withAt: k put: k. writes := writes + 1]].
  counters ifTrue: [
    births := births + (Smalltalk __mutableBirthCount - bb).
    ha := Smalltalk __mutableHandleCount.
    (hb < 0 or: [ha < 0]) ifTrue: [incomplete := true].
    handles := handles + (ha - hb)].
  t0 := Time millisecondClockValue.
  1 to: 10 do: [:q | 1 to: 200000 do: [:k | Array new: 4]].
  ms := Time millisecondClockValue - t0.
  ('ROUND ' , r printString , ' ' , writes printString , ' ' , (ms / 10) asFloat printString) displayNl].
counters
  ifTrue: [
    ('BIRTHS ' , b0 printString , ' ' , (b0 + births) printString) displayNl.
    incomplete
      ifTrue: ['HANDLES -1 -1' displayNl]
      ifFalse: [('HANDLES ' , h0 printString , ' ' , (h0 + handles) printString) displayNl]]
  ifFalse: ['BIRTHS unavailable' displayNl. 'HANDLES unavailable' displayNl].
('VERIFIED ' , writes printString) displayNl.
