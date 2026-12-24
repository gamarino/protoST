"EXPECT: #(nil 'prot' 'h' 'kept' nil)"
"§8.8: retryUsing: runs its block with none of the bindings the earlier attempt made; a resume: from inside a binding of the handler block abandons that binding, and the protected block continues with its own"
| s r1 r2 resumed after |
s := ScopedValue new.
r1 := [ s value: #first during: [ Error signal: 'x' ] ] on: Error do: [:e | e retryUsing: [ s value ] ].
r2 := s value: #kept during: [
    [ s value: #prot during: [ Warning signal: 'w'. s value ] ]
        on: Warning do: [:e | s value: #inHandler during: [ e resume: 1 ]. #notReached ] ].
after := s value: #kept during: [
    resumed := [ Warning signal: 'w' ] on: Warning do: [:e | s value: #h during: [ e resume: s value ] ].
    s value ].
{ r1. r2. resumed. after. s value }
