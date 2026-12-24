"EXPECT: #('outer' 'handler' 'inner' 'outer' nil)"
"§8.8: a handler block sees the bindings of its on:do:, and its own; resume: returns to the signal with the protected block's bindings"
| s inHandler ownInHandler afterResume resumed |
s := ScopedValue new.
s value: #outer during: [
    [ s value: #inner during: [
          resumed := Warning signal: 'w'.
          afterResume := s value ] ]
      on: Warning do: [:e |
          inHandler := s value.
          s value: #handler during: [ ownInHandler := s value ].
          e resume: s value ] ].
{ inHandler. ownInHandler. afterResume. resumed. s value }
