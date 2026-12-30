"EXPECT: #(1 'Pt is a value class: make one with x:y:' true true false true 42)"
"Addendum A8, plan Task 4 (review focus 2): the frame-free new of protoST
 0.19.3 never builds a value. (a) Pt new, sent from one warm send site in a
 method, is refused every time with the V5 text. (b) A value class whose only
 field is derived is made with new, its generated constructor (A3): new
 answers a value, a distinct immutable object each time, born with the
 derived field its initialize set (plan Task 5)."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
Object valueSubclass: #Area instanceVariableNames: '' derivedNames: 'a'.
Area >> initialize
  a := 42

Object subclass: #Maker.
Maker >> make
  ^ Pt new
Maker >> area
  ^ Area new
| m texts v |
m := Maker new.
texts := (1 to: 20) collect: [:i | [m make] on: Error do: [:e | e messageText]].
1 to: 20 do: [:i | v := m area].
{ texts asSet size. texts first. v class == Area. Area isValueClass. m area == m area.
  ([v instVarNamed: 'a' put: 1. #written] on: ModificationForbidden do: [:e | #mf]) == #mf.
  v a }
