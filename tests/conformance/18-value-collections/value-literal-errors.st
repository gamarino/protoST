"EXPECT: true"
"Addendum §5.6, §7 VC1: the ValueSequence a #{...} literal answers refuses a
 write with ModificationForbidden, naming the alternative withAt:put:."
[#{ 1 } at: 1 put: 2] on: ModificationForbidden do: [:e | e messageText includesSubstring: 'withAt:put:']
