"EXPECT: runs:1 handled:first,second value:second"
"§8.5: an ensure: cleanup that raises while an Error unwinds the receiver
 block runs once. The handler outside takes the first Error and returns;
 the cleanup runs on the way out and raises a second Error, which replaces
 the first unwind and reaches the same handler, whose value the on:do:
 answers."
| runs handled v |
runs := 0.
handled := OrderedCollection new.
v := [[Error signal: 'first'. 1]
        ensure: [runs := runs + 1. Error signal: 'second']]
  on: Error do: [:e | handled add: e messageText. e messageText].
'runs:' , runs printString , ' handled:' , (handled at: 1) , ',' , (handled at: 2)
  , ' value:' , v.
