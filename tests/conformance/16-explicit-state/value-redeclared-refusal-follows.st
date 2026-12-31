"EXPECT: #('Pt is already declared as a value class; a class keeps the kind it was declared with' 'Pt is a value class: make one with x:y:' 'Pt is a value class: make one with x:y:z:' 'Pt is a value class: make one with x:y:z:' 3 'Q is already declared as a mutable class; a class keeps the kind it was declared with' true true false)"
"0.20.1 review focus 3 (addendum A11, V20): the refusal follows the class's
 current declaration. A value class redeclared as a mutable one is refused
 and keeps refusing every instantiation route; redeclared as a value class
 with another field, it refuses with its new constructor, also through a
 class-side super send. A mutable class that has made instances (its
 instance template is cached) and is then redeclared as a value class is
 refused, and keeps its plain allocator."
Object subclass: #Base.
Base class >> make
  ^ super basicNew
Base valueSubclass: #Pt instanceVariableNames: 'x y'.
Object subclass: #Q.
Q class >> make
  ^ super basicNew
| r q |
r := OrderedCollection new.
r add: ([Base subclass: #Pt instanceVariableNames: 'x y'. 'redeclared'] on: Error do: [:e | e messageText]).
r add: ([Pt make] on: Error do: [:e | e messageText]).
Base valueSubclass: #Pt instanceVariableNames: 'x y z'.
r add: ([Pt make] on: Error do: [:e | e messageText]).
r add: ([Pt basicNew] on: Error do: [:e | e messageText]).
r add: (Pt x: 1 y: 2 z: 3) z.
q := Q basicNew.
r add: ([Object valueSubclass: #Q. 'redeclared'] on: Error do: [:e | e messageText]).
r add: Q make class == Q.
r add: Q basicNew class == Q.
r add: Q isValueClass.
r asArray
