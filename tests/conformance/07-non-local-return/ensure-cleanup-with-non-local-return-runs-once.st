"EXPECT: fromCleanup runs:1"
"§7, §8.5: a ^ in an ensure: cleanup, after the receiver block exits
 normally, returns from the home method; the cleanup runs exactly once. Up to
 0.19.0 the cleanup's non-local return was taken for an abnormal exit of the
 receiver block and the cleanup ran a second time."
Object subclass: #Exiter instanceVariableNames: 'runs'.
Exiter >> init
  runs := 0.
Exiter >> run
  [1] ensure: [runs := runs + 1. ^ 'fromCleanup'].
  ^ 'late'.
Exiter >> runs
  ^ runs.
| x r |
x := Exiter new init.
r := x run.
r , ' runs:' , x runs printString.
