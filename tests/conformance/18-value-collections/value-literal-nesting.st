"EXPECT: #(true true true true #(1 2) #[1 2] '#{ not a literal }' 6)"
"Addendum §5.6 (C5): #{ nests, holds literal arrays, byte arrays and braces
 as elements (a brace element stays a mutable Array), and the characters #{
 inside a string or a comment are not a literal. #{ x } inside a literal
 array is not an element: a literal array holds compile-time literals only."
| v b |
"a comment holding #{ 1 } is still a comment"
v := #{ #{ 1 }. #(1 2). #[1 2]. { 3 } }.
b := v at: 4.
b at: 1 put: 6.
{ (v first) class == ValueSequence. v first = #{ 1 }. (v at: 2) class == Array. v size = 4. v at: 2. v at: 3. '#{ not a literal }'. b first }
