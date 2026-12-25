"EXPECT: #(1 1)"
"§8.8: a handler established inside a binding sees that binding"
| s r1 r2 |
s := ScopedValue new.
s value: 1 during: [
    r1 := [ Error signal: 'x' ] on: Error do: [:e | s value ].
    r2 := [ s value: 2 during: [ Error signal: 'y' ] ] on: Error do: [:e | s value ] ].
{ r1. r2 }
