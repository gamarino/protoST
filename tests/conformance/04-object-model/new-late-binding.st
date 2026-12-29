"EXPECT: #(nil 1 2 3 'mine' 5 'super')"
"The standard constructor creates the instance and runs initialize in one step
 when nothing is overridden. basicNew and initialize are looked up on every
 `new`, so one send site sees each definition as it is added."
Object subclass: #NB instanceVariableNames: 'v'.
NB >> v
  ^ v
NB >> v: x
  v := x
NB subclass: #NBSub instanceVariableNames: ''.
Object subclass: #NBMaker instanceVariableNames: ''.
NBMaker >> make: c
  ^ c new
| m r |
m := NBMaker new.
r := OrderedCollection new.
r add: (m make: NBSub) v.
NB >> initialize
  v := 1
r add: (m make: NBSub) v.
NBSub >> initialize
  super initialize.
  v := v + 1
r add: (m make: NBSub) v.
NBSub >> initialize
  ^ 'the value of initialize is not the value of new' size + (v := 3)
r add: (m make: NBSub) v.
NBSub class >> basicNew
  | i |
  i := super basicNew.
  ^ NBWrap on: i
Object subclass: #NBWrap instanceVariableNames: 'i'.
NBWrap class >> on: x
  ^ self basicNew i: x
NBWrap >> i: x
  i := x
NBWrap >> v
  ^ 'mine'
r add: (m make: NBSub) v.
NBSub class >> basicNew
  ^ super basicNew v: 4; yourself
NBSub >> initialize
  v := v + 1
r add: (m make: NBSub) v.
NBSub class >> new
  ^ super new v: 'super'; yourself
r add: (m make: NBSub) v.
r asArray
