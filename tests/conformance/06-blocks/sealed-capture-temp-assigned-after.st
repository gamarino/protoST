"EXPECT: #(2 2 2)"
"Addendum §5.2 (C1): a temporary assigned after a block captured it stays a
 mutable binding, so the block sees the later value (today's semantics,
 unchanged). In a method, in a block, and at top level."
Object subclass: #C.
C >> m  | t b | t := 1. b := [t]. t := 2. ^ b value
| r t b |
r := [ | t b | t := 1. b := [t]. t := 2. b value ] value.
t := 1. b := [t]. t := 2.
{ C new m. r. b value }
