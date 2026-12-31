"EXPECT: #(true true true true #(1 2))"
"Addendum §7 (VC5, D77): the full refusal texts of key:, value: and key:value:
 on an Association made by ->, the same text for one answered by
 associations, and a bound Association is unchanged after a refused write."
| a texts d |
texts := { #key: -> [(1 -> 2) key: 9]. #value: -> [(1 -> 2) value: 9]. #key:value: -> [(1 -> 2) key: 9 value: 9] }
  collect: [:each | [each value value. nil] on: ModificationForbidden do: [:e | e messageText]].
d := Dictionary new. d at: 1 put: 2.
a := 1 -> 2.
[a value: 9] on: ModificationForbidden do: [:e | ].
[a key: 9] on: ModificationForbidden do: [:e | ].
{ (texts at: 1) = 'an Association is a value: key: cannot change it; answer a new one with withKey:'.
  (texts at: 2) = 'an Association is a value: value: cannot change it; answer a new one with withValue:'.
  (texts at: 3) = 'an Association is a value: key:value: cannot change it; answer a new one with ->'.
  ([d associations first value: 9. nil] on: ModificationForbidden do: [:e | e messageText]) = (texts at: 2).
  { a key. a value } }
