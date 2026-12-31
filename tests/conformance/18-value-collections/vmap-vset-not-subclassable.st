"EXPECT: #('ValueMap cannot be subclassed; hold one in a field of a value class instead' 'ValueSet cannot be subclassed; hold one in a field of a value class instead' 'ValueMap cannot be subclassed; hold one in a field of a value class instead' 'ValueSet cannot be subclassed; hold one in a field of a value class instead')"
"Addendum §4.9, §7 VC2, §8.1: ValueMap and ValueSet cannot be subclassed,
 with either declaration form, and their names are reserved."
{ [ValueMap subclass: #Registry] on: Error do: [:e | e messageText].
  [ValueSet valueSubclass: #Tags instanceVariableNames: 'n'] on: Error do: [:e | e messageText].
  [Object subclass: #ValueMap] on: Error do: [:e | e messageText].
  [Object subclass: #ValueSet] on: Error do: [:e | e messageText] }
