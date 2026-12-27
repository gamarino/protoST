"EXPECT: runs:1 value:42"
"§8.5: when the receiver block exits normally, the ensure: cleanup runs exactly
 once and ensure: answers the receiver block's value."
| runs v |
runs := 0.
v := [42] ensure: [runs := runs + 1].
'runs:' , runs printString , ' value:' , v printString.
