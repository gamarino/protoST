"EXPECT: runs:1 after:1 value:1"
"§8.5: an exception signalled in an ensure: cleanup and resumed by a handler
 outside lets the cleanup go on to its end; it runs exactly once."
| runs after v |
runs := 0. after := 0.
v := [[1] ensure: [runs := runs + 1. Warning signal: 'w'. after := after + 1]]
  on: Warning do: [:e | e resume: nil].
'runs:' , runs printString , ' after:' , after printString , ' value:' , v printString.
