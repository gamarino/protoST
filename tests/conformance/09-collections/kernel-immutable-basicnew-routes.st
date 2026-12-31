"EXPECT: #(#('ro' 'ro' 'ro' 'ro' 'ro' 'ro') #('ro' 'ro' 'ro' 'ro' 'ro' 'ro') #(true true true true true true) #(true true true true true true) #(true true true true true true) 'ro' #(#written #written #written) #(#written #written #written) #(#written #written #written) #(true true true))"
"0.20.1, S61 (maintainer's option a, 2026-12-31): basicNew of the six kernel
 classes whose own instances are born immutable (Association, Interval,
 NumericInterval, ValueSequence, ValueMap, ValueSet) answers their immutable
 empty form by every route: sent to the class, and through a class-side
 extension method's super send, which skips the class's own basicNew and
 reaches the generic allocator. Up to 0.20.1's S61 fix the super send made a
 mutable instance whose instVarNamed:put: succeeded. The route makes no
 mutable: a thousand super sends count no more births than the measurement
 slack. A program's subclass of Association, Interval or NumericInterval
 stays an ordinary mutable class, by both routes. newChild is not changed
 (STATUS D81: a class declaration sends it to the superclass, so deriving
 a child of a kernel class gives an ordinary object); the value collections
 refuse it (VC2, vcoll-newchild-refused.st)."
Association class >> rawNew
  ^ super basicNew
Interval class >> rawNew
  ^ super basicNew
NumericInterval class >> rawNew
  ^ super basicNew
ValueSequence class >> rawNew
  ^ super basicNew
ValueMap class >> rawNew
  ^ super basicNew
ValueSet class >> rawNew
  ^ super basicNew
Association subclass: #MyA.
Interval subclass: #MyI instanceVariableNames: 'tag'.
NumericInterval subclass: #MyN instanceVariableNames: 'tag'.
| w state classes count |
w := [:o :k | [o instVarNamed: k put: 99. #written] on: ModificationForbidden do: [:e | #ro]].
count := [:block | | b0 | b0 := Smalltalk __mutableBirthCount. block value. Smalltalk __mutableBirthCount - b0].
classes := {Association. Interval. NumericInterval. ValueSequence. ValueMap. ValueSet}.
{ classes collect: [:c | w value: c basicNew value: 'zork'].
  classes collect: [:c | w value: c rawNew value: 'zork'].
  classes collect: [:c | c rawNew class == c].
  { Association rawNew = (nil -> nil).
    Interval rawNew isEmpty.
    (#('start' 'stop' 'step') collect: [:k | NumericInterval rawNew instVarNamed: k]) = #(nil nil nil).
    ValueSequence rawNew = ValueSequence new.
    ValueMap rawNew = ValueMap new.
    ValueSet rawNew = ValueSet new }.
  classes collect: [:c | (count value: [1 to: 1000 do: [:i | c rawNew]]) <= 16].
  [Association rawNew key: 1 value: 2. #written] on: ModificationForbidden do: [:e | #ro].
  {MyA. MyI. MyN} collect: [:c | w value: c rawNew value: 'tag'].
  {MyA. MyI. MyN} collect: [:c | w value: c basicNew value: 'tag'].
  {Association. Interval. NumericInterval} collect: [:c | w value: c newChild value: 'zork'].
  {MyA rawNew class == MyA. MyI basicNew class == MyI. MyN rawNew class == MyN} }
