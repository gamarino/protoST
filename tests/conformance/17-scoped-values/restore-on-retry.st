"EXPECT: #(#(nil nil nil) 3 nil)"
"§8.8: retry re-runs the protected block with none of the bindings its earlier attempt made"
| s seen attempts r |
s := ScopedValue new.
seen := OrderedCollection new.
attempts := 0.
r := [ seen add: s value.
       attempts := attempts + 1.
       s value: attempts during: [ attempts < 3 ifTrue: [ Error signal: 'again' ]. attempts ] ]
  on: Error do: [:e | e retry ].
{ seen asArray. r. s value }
