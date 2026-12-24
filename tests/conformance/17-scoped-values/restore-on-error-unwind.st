"EXPECT: #('outer' 'outer' nil)"
"§8.8: an exception unwinding through value:during: ends the binding; the handler sees the binding of its on:do:"
| s inHandler after |
s := ScopedValue new.
s value: #outer during: [
    [ s value: #inner during: [ Error signal: 'boom' ] ]
        on: Error do: [:e | inHandler := s value ].
    after := s value ].
{ inHandler. after. s value }
