"EXPECT: #(1 nil 2 7 2 -1 true nil 5 9)"
"A method that only answers self, an argument, an instance variable, nil or a
 Boolean runs without a frame. Its selector is still looked up on every send:
 the same send sites see each method that replaces it."
Object subclass: #QM instanceVariableNames: 'a'.
QM >> a: x
  a := x
QM >> get
  ^ a
QM >> arg: x with: y
  ^ y
QM >> empty
QM >> yes
  ^ true
QM >> none
  ^ nil
Object subclass: #QMProbe instanceVariableNames: ''.
QMProbe >> get: q
  ^ q get
QMProbe >> arg: q
  ^ q arg: 1 with: 2
| q p r |
q := QM new.
p := QMProbe new.
r := OrderedCollection new.
r add: 1.
r add: (p get: q).
r add: (p arg: q).
q a: 7.
r add: (p get: q).
r add: (p arg: q).
r add: (q empty == q ifTrue: [-1] ifFalse: [0]).
r add: q yes.
r add: q none.
QM >> get
  ^ a - 2
QM >> arg: x with: y
  | t |
  t := x * 9.
  ^ t
r add: (p get: q).
r add: (p arg: q).
r asArray
