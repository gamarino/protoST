"EXPECT: 0"
"ENV: PROTOCORE_HEAP_LIMIT_CELLS=100000"
"§8.5: ensure: answers the value of its receiver block after the cleanup block
 has run, and that value stays alive while the cleanup runs. The cleanup here
 allocates far more than the heap limit set above, so several collections run
 while the protected block's value is held only by the ensure: primitive. Up
 to 0.19.0 that primitive kept the value in a C++ local, not in a GC root: a
 collection freed it, and the program either counted lost values or crashed
 sending a message to a recycled cell (20 runs out of 20 failed)."
| w bad |
bad := 0.
1 to: 20 do: [:i |
  w := [Array new: 5] ensure: [1 to: 100000 do: [:k | Array new: 3]].
  ([(w isKindOf: Array) and: [w size = 5]] on: Error do: [:e | false])
    ifFalse: [bad := bad + 1]].
bad.
