"EXPECT: #(nil 'fromHandler' nil)"
"§8.8: return: from a handler ends the bindings made inside the protected block"
| s inHandler r |
s := ScopedValue new.
r := [ s value: #inner during: [ Warning signal: 'w'. #notReached ] ]
  on: Warning do: [:e | inHandler := s value. e return: #fromHandler ].
{ inHandler. r. s value }
