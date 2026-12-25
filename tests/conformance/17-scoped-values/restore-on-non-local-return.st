"EXPECT: #('bound' 'kept' nil)"
"§8.8: a non-local return out of the block ends the binding"
Object subclass: #Early.
Early >> run: s
  s value: #bound during: [ #(1 2 3) do: [:x | ^ s value ] ].
  ^ #notReached.
| s r kept |
s := ScopedValue new.
s value: #kept during: [ r := Early new run: s. kept := s value ].
{ r. kept. s value }
