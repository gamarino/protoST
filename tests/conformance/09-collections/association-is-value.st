"EXPECT: #(true true true)"
"Addendum §5.4, §7 (VC5, D77): an Association is a value. value: on one made
 by -> names withValue:, key:value: names ->, and an Association made by
 Association new refuses key: as well."
{ [(1 -> 2) value: 3. false] on: ModificationForbidden do: [:e | e messageText includesSubstring: 'withValue:'].
  [(1 -> 2) key: 3 value: 4. false] on: ModificationForbidden do: [:e | e messageText includesSubstring: 'answer a new one with ->'].
  [Association new key: 1. false] on: ModificationForbidden do: [:e | e messageText includesSubstring: 'withKey:'] }
