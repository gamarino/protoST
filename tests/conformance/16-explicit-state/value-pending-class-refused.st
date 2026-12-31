"EXPECT: #('Zed is being declared as a value class: it makes no instance until its declaration completes' 'Zed is being declared as a value class: it makes no instance until its declaration completes' 'Zed is being declared as a value class: it makes no instance until its declaration completes' 'Zed is being declared as a value class: it makes no instance until its declaration completes' 'Zed is being declared as a value class: it is no superclass or mixin until its declaration completes' 'Zed is being declared as a value class: it is no superclass or mixin until its declaration completes' 'Zed is being declared as a value class: it is no superclass or mixin until its declaration completes' true 3 'Zed is a value class: make one with z:')"
"0.20.1 review focus 2 and 3, V5 and V3 (S58): the class the compiler-emitted
 __valueSubclassNamed: answers is pending until __declareValueClass: declares
 it in place. In 0.20.0 an instance made of it before the declaration
 survived as a mutable instance of the value class, and a subclass made of it
 was a mutable class under a value class. A pending class now makes no
 instance (basicNew, new, newChild, a class-side super basicNew) and is no
 superclass or mixin of either kind; once declared, it is an ordinary value
 class."
Object subclass: #Base.
Base class >> make
  ^ super basicNew
| m t r |
t := [:blk | blk on: Error do: [:e | e messageText]].
m := Base __valueSubclassNamed: #Zed.
r := OrderedCollection new.
r add: (t value: [m basicNew]).
r add: (t value: [m new]).
r add: (t value: [m newChild]).
r add: (t value: [m make]).
r add: (t value: [m subclass: #Sub instanceVariableNames: 'w']).
r add: (t value: [m valueSubclass: #Sub2 instanceVariableNames: 'w']).
r add: (t value: [Object subclass: #Sub3 instanceVariableNames: '' uses: {m}]).
m __declareValueClass: Base fields: 'z' derived: nil.
r add: m isValueClass.
r add: (m z: 3) z.
r add: (t value: [m make]).
r asArray
