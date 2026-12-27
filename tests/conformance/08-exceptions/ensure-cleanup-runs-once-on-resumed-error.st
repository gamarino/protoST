"EXPECT: runs:1 value:6"
"§8.5: an exception that a handler resumes does not leave the receiver block:
 the block goes on from the signal and exits normally, and the ensure:
 cleanup runs exactly once, after it."
| runs v |
runs := 0.
v := [[(Warning signal: 'w') + 1] ensure: [runs := runs + 1]]
  on: Warning do: [:e | e resume: 5].
'runs:' , runs printString , ' value:' , v printString.
