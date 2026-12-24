"GC pressure: each binding holds a freshly built Array reachable from nothing
 but the binding's own frame, while the block allocates far more than the heap
 ceiling the test sets, so collections run while values are bound (and while
 another binding of the same value is hidden from a handler block). Every read must still answer the
 bound Array with its contents. Runs on the main thread and in an actor."
Object subclass: #Churn.
Churn >> run: n
  | s ok |
  s := ScopedValue new.
  ok := 0.
  1 to: n do: [:i |
    s value: (Array with: i with: i printString with: (Array new: 8)) during: [
      1 to: 40 do: [:j | Array new: 8 ].
      [ s value: #inner during: [ Warning signal: 'hide' ] ] on: Warning do: [:e |
          1 to: 20 do: [:j | Array new: 8 ].
          (s value isArray and: [ (s value at: 1) = i ])
            ifFalse: [ ^ 'a handler did not see the binding of its on:do:' ].
          e resume: nil ].
      ((s value at: 1) = i and: [ (s value at: 2) = i printString ])
        ifTrue: [ ok := ok + 1 ] ] ].
  ^ ok.

{ Churn new run: 1500. (Churn new asActor run: 1500) wait }
