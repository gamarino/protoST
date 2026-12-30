"EXPECT: #('cannot assign to the field ''x'' of the value class P3: a value is complete at birth; answer a new one with withX: (line 4)' 7 false)"
"Explicit-state spec §5.5, V12, conformance 12: P3 is a value subclass of a
 value class this program imports, so the compiler cannot see the fields P3
 inherits. A method on P3 that assigns one is refused when it is installed,
 with the compiler's text. The method is in a helper module, so the refusal
 is caught here; it was not installed, and P3 is unchanged."
| m refused |
m := Import from: '_value_late_pt'.
m Pt valueSubclass: #P3 instanceVariableNames: 'z'.
refused := [Import from: '_value_late_assign'. 'installed'] on: Error do: [:e | e messageText].
{ refused. (P3 x: 7 y: 2 z: 3) x. (P3 x: 7 y: 2 z: 3) respondsTo: #moveX: }
