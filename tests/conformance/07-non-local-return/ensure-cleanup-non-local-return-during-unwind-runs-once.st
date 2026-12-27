"EXPECT: fromCleanup runs:1"
"§7, §8.5: a ^ in an ensure: cleanup that runs while an Error unwinds the
 receiver block returns from the home method; the cleanup runs once, and the
 handler's unwind is abandoned."
Object subclass: #Exiter instanceVariableNames: 'runs'.
Exiter >> init
  runs := 0.
Exiter >> run
  ^ [[Error signal: 'x'. 'late']
        ensure: [runs := runs + 1. ^ 'fromCleanup']]
      on: Error do: [:e | 'handled'].
Exiter >> runs
  ^ runs.
| x r |
x := Exiter new init.
r := x run.
r , ' runs:' , x runs printString.
