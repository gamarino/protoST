"EXPECT: #(2 2 2)"
"Addendum §5.2 (C1), pre-flight ruling C11: one environment is shared by every
 block of an activation, so a name assigned after the first capturing block
 keeps the whole scope mutable even when that block does not read it: [b]
 sees 2. In a method, in a block, and at top level."
Object subclass: #C.
C >> m  | a b x | a := 1. x := [a]. b := 2. ^ [b] value
| r a b x |
r := [ | a b x | a := 1. x := [a]. b := 2. [b] value ] value.
a := 1. x := [a]. b := 2.
{ C new m. r. [b] value }
