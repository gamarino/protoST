"EXPECT: early runs:1"
"§7, §8.5: a ^ in the receiver block of an ensure: returns from the home
 method and runs the cleanup exactly once on the way out."
Object subclass: #Exiter instanceVariableNames: 'runs'.
Exiter >> init
  runs := 0.
Exiter >> run
  [^ 'early'] ensure: [runs := runs + 1].
  ^ 'late'.
Exiter >> runs
  ^ runs.
| x r |
x := Exiter new init.
r := x run.
r , ' runs:' , x runs printString.
