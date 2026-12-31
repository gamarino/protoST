"EXPECT: #(#(11 12 13) #(11 12 13) #(11 12 13))"
"Addendum §5.2 (C1), rule 2: a temporary whose every assignment precedes the
 first block that captures it is sealed with its final value, and every block
 of the activation sees it. The inner block also captures the outer block's
 argument i, so each activation of the outer block seals its own
 environment. In a method, in a block, and at top level."
Object subclass: #C.
C >> m  | s blocks | s := 10. blocks := (1 to: 3) collect: [:i | [s + i]]. ^ (blocks collect: [:b | b value]) asArray
| r s blocks |
r := [ | s blocks | s := 10. blocks := (1 to: 3) collect: [:i | [s + i]]. (blocks collect: [:b | b value]) asArray ] value.
s := 10. blocks := (1 to: 3) collect: [:i | [s + i]].
{ C new m. r. (blocks collect: [:b | b value]) asArray }
