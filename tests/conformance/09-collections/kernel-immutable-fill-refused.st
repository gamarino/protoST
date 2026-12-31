"EXPECT: #('Association makes only immutable instances: signal and a constant constructor, which fill a new instance, make none' 'Interval makes only immutable instances: signal and a constant constructor, which fill a new instance, make none' 'ValueSequence makes only immutable instances: signal and a constant constructor, which fill a new instance, make none' 'String makes only immutable instances: signal and a constant constructor, which fill a new instance, make none' 'SE' 'K' 1)"
"0.20.1, S64: the allocators that fill a new instance with their own state
 before anyone sees it (the class-side signal and signal: of a class
 composed with Exception, a generated constant constructor) refuse a kernel
 class whose own instances are born immutable or are string cells. Up to
 0.20.1's fix, Association addBehavior: Error, then Association signal: 'x',
 answered a writable Association (likewise Interval and ValueSequence), and
 String a contentless String. A program's subclass of String keeps both
 allocators (STATUS D81): its constant constructor and its signal: make the
 contentless child carrying what they wrote."
Association addBehavior: Error.
Interval addBehavior: Error.
ValueSequence addBehavior: Error.
String addBehavior: Error.
String subclass: #K constantNames: 'a'.
String subclass: #SE uses: {Error}.
| t |
t := [:c | [c signal: 'x'. #made] on: Error do: [:e | e messageText]].
{ t value: Association.
  t value: Interval.
  t value: ValueSequence.
  t value: String.
  [SE signal: 'x'] on: Error do: [:e | e class name].
  (K a: 1) class name.
  (K a: 1) instVarNamed: 'a' }
