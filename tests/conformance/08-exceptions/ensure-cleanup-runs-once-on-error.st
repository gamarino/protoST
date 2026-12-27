"EXPECT: runs:1 value:-1"
"§8.5: when an Error abandons the receiver block and a handler outside the
 ensure: returns, the cleanup runs exactly once."
| runs v |
runs := 0.
v := [[Error signal: 'x'. 1] ensure: [runs := runs + 1]]
  on: Error do: [:e | -1].
'runs:' , runs printString , ' value:' , v printString.
