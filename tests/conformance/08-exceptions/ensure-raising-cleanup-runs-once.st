"EXPECT: runs:1 caught:boom value:-1"
"§8.5: an ensure: cleanup that raises after the receiver block exits normally
 runs once, and its error reaches the caller's handler. Up to 0.19.0 the
 primitive ran the cleanup inside the C++ try that guards the receiver block,
 so the cleanup's own unwind was taken for an abnormal exit of the receiver
 block and the cleanup ran a second time."
| runs caught v |
runs := 0.
v := [[1] ensure: [runs := runs + 1. Error signal: 'boom']]
  on: Error do: [:e | caught := e messageText. -1].
'runs:' , runs printString , ' caught:' , caught , ' value:' , v printString.
