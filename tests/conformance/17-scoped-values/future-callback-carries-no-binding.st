"EXPECT: #(nil nil 'settler')"
"§8.8: a thenDo: callback run by the code that settles the Future sees none of the settler's bindings"
| s f g r afterSettle |
s := ScopedValue new.
f := Future new.
g := Future new.
f thenDo: [:v | g resolve: s value ].
s value: #settler during: [ f resolve: 1. afterSettle := s value ].
r := g wait.
{ r. s value. afterSettle }
