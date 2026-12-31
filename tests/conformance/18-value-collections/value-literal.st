"EXPECT: #(true true true 'a')"
"Addendum §5.6 (C5, D78): the literal #{ e1. e2 } evaluates its expressions
 like a brace and answers a ValueSequence of their values; #{ } is the empty
 sequence; an element may be any expression, an association included."
| x | x := 3. { #{ x. x + 1 } class == ValueSequence. #{ x. x + 1 } = (ValueSequence with: 3 with: 4). #{ } isEmpty. (#{ 'a' -> 1 } first) key }
