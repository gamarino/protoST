"EXPECT: #('mid' 'mid' 'mid' nil)"
"§8.8: ensure: and ifCurtailed: blocks run during an unwind with the bindings of the point where they were written"
| s ensureSaw curtailSaw normalSaw |
s := ScopedValue new.
[ s value: #mid during: [
    [ [ s value: #inner during: [ Error signal: 'x' ] ] ifCurtailed: [ curtailSaw := s value ] ]
        ensure: [ ensureSaw := s value ] ] ]
  on: Error do: [:e | nil ].
s value: #mid during: [ [ s value: #inner during: [ 1 ] ] ensure: [ normalSaw := s value ] ].
{ ensureSaw. curtailSaw. normalSaw. s value }
