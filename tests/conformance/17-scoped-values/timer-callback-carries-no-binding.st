"EXPECT: #(#timerSetter nil nil)"
"§8.8: a thenDo: callback on a timer's Future runs, when the timer settles it, with none of the bindings of the code that registered it"
| s g t r |
s := ScopedValue new.
g := Future new.
t := s value: #timerSetter during: [ (Future after: 10) thenDo: [:v | g resolve: s value ]. s value ].
r := g wait.
{ t. r. s value }
