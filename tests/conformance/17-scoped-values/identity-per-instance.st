"EXPECT: #('a' nil 'b' 'a')"
"§8.8: each ScopedValue is its own binding; a subclass instance is a ScopedValue"
ScopedValue subclass: #Tag.
| a b r |
a := ScopedValue new.
b := Tag new.
a value: #a during: [
    r := { a value. b value }.
    b value: #b during: [ r := r , { b value. a value } ] ].
r
