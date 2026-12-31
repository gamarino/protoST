"EXPECT: 2"
"Explicit-state spec §5.1 (the message form, Proposed there), conformance
 34: a top-level valueSubclass: send with a literal class name declares a
 value class the compiler knows, so its initialize is compiled before birth,
 although the superclass is an expression."
| m |
m := Import from: '_value_kid_base'.
(m Base) valueSubclass: #Kid instanceVariableNames: 'a'.

Kid >> initialize
  a := a + 1

(Kid a: 1) a
