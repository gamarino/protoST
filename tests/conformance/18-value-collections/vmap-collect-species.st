"EXPECT: ValueSequence"
"Addendum §4.6: collect: over a ValueMap visits its values and answers a
 ValueSequence (as a Dictionary's derived results lose the keys)."
| m |
m := ValueMap withAll: { #a -> 1. #b -> 2 }.
(m collect: [:v | v * 10]) class
