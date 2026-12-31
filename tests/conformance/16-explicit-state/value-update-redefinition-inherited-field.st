"EXPECT: #('loaded' 'withW: is a generated update of the value class VKid and cannot be redefined; give your method another name' 'doesNotUnderstand: x:w:y: (receiver class: VKid class)')"
"Explicit-state spec §5.2, V8, final review of 0.20.0 (A M4): a user's
 withW: defined on a value subclass before its superclass gained the field w
 would shadow the generated update of w. The subclass's constructor is out
 of date until the subclass is redeclared, and its redeclaration refuses
 the shadowing method with V8, as for one of its own fields, and leaves the
 subclass as it was (no x:w:y: constructor); up to the review only the
 subclass's own fields were checked, the redeclaration was accepted with the
 user's withW: in place, and a VKid was born with that withW:."
Object valueSubclass: #VBase instanceVariableNames: 'x'.
VBase valueSubclass: #VKid instanceVariableNames: 'y'.
VKid >> withW: v  ^ #userMethod
| load |
load := [:module | [Import from: module. 'loaded'] on: Error do: [:e | e messageText]].
{ load value: '_value_v8_inherited_base2'. load value: '_value_v8_inherited_kid2'.
  [VKid x: 1 w: 2 y: 3. 'born'] on: Error do: [:e | e messageText] }
