"EXPECT: 0"
"ENV: PROTOCORE_HEAP_LIMIT_CELLS=100000"
"§9: sort: orders the elements the receiver held when it was sent, even when
 the sort block stores into the receiver and allocates while it runs. The
 block here empties the receiver on every comparison and then allocates past
 the heap limit set above, so collections run while the elements being
 sorted are held only by the sort: primitive. Up to 0.19.0 that primitive
 kept them in a C++ array, not in a GC root: a collection freed them, and the
 comparisons read recycled cells (an error or a crash)."
| a bad |
bad := 0.
1 to: 10 do: [:i |
  a := Array new: 3.
  a at: 1 put: (Array with: 3); at: 2 put: (Array with: 1); at: 3 put: (Array with: 2).
  ([a sort: [:x :y | | r |
       r := (x at: 1) <= (y at: 1).
       a at: 1 put: nil; at: 2 put: nil; at: 3 put: nil.
       1 to: 30000 do: [:k | Array new: 3].
       r].
    (a collect: [:e | e first]) = #(1 2 3)] on: Error do: [:e | false])
      ifFalse: [bad := bad + 1]].
bad.
