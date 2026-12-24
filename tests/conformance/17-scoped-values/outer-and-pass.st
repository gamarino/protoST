"EXPECT: #('a' 'b' 7 'a' 'c')"
"§8.8: outer and pass run the enclosing handler with the bindings of its own on:do:; the inner handler sees its own again after outer"
| s outerSaw innerAfterOuter v passSaw r |
s := ScopedValue new.
s value: #a during: [
    [ s value: #b during: [
        [ s value: #x during: [ Warning signal: 'w' ] ]
            on: Warning do: [:e |
                v := e outer.
                innerAfterOuter := s value ] ] ]
      on: Warning do: [:e | outerSaw := s value. e resume: 7 ] ].
s value: #a during: [
    [ s value: #c during: [
        r := [ s value: #y during: [ (Warning signal: 'w') ] ]
               on: Warning do: [:e | e pass ].
        r := s value ] ]
      on: Warning do: [:e | passSaw := s value. e resume: 1 ] ].
{ outerSaw. innerAfterOuter. v. passSaw. r }
