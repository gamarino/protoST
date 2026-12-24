"EXPECT: #('outer' 'outer')"
"§8.8: a signal inside a handler is caught by an outer handler, which sees the bindings of its own on:do:"
| s saw r |
s := ScopedValue new.
s value: #outer during: [
    r := [ s value: #mid during: [
             [ s value: #inner during: [ Error signal: 'first' ] ]
                on: Error do: [:e | s value: #handler during: [ Error signal: 'second' ] ] ] ]
      on: Error do: [:e | saw := s value ] ].
{ saw. r }
