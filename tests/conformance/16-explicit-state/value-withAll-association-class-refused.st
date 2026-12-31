"EXPECT: #('withAll: expects field -> value Associations, not Association' 'withAll: expects key -> value Associations, not Association')"
"Explicit-state spec §5.4 (V17) and addendum §7 (VC3), final review of
 0.20.0 (ledger 108): the class object Association is not an Association. A
 value's withAll: and ValueMap withAll: refuse an element that is the class,
 with the text that names what they expect; up to the review the value's
 withAll: said 'has no field nil' and ValueMap withAll: answered a map of
 nil -> nil."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
{ [(Pt x: 1 y: 2) withAll: (Array with: Association)] on: InvalidArgument do: [:e | e messageText].
  [ValueMap withAll: (Array with: Association)] on: InvalidArgument do: [:e | e messageText] }
