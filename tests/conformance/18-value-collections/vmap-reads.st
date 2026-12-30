"EXPECT: #('absent' 0 2 ValueSequence ValueSequence #('a' 'b'))"
"Addendum §4.6: at: signals KeyNotFound for an absent key; at:ifAbsent:,
 at:ifPresent:; keys and values answer ValueSequences. (Short Symbols print
 as the equal Strings, STATUS D35.)"
| m |
m := ValueMap withAll: { #a -> 1. #b -> 2 }.
{ [m at: #zz] on: KeyNotFound do: [:e | #absent].
  m at: #zz ifAbsent: [0].
  m at: #b ifPresent: [:v | v].
  m keys class.
  m values class.
  (m keys asArray asSortedCollection) asArray }
