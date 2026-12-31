"EXPECT: 1->2 true true false false true 3->4 true"
"Association key:value: on both sides; = compares key and value; hash agrees with =.
 withKey: and withValue: answer a new Association (D77: an Association is a value)."
a := Association key: 1 value: 2.
b := 1 -> 2.
c := 1 -> 3.
t1 := a printString , ' ' , (a = b) printString , ' ' , (a hash = b hash) printString , ' ' , (a = c) printString , ' ' , (a = 1) printString.
s := Set new.
s add: (1 -> 2); add: (1 -> 2).
t2 := (s size = 1) printString , ' ' , (((5 -> 6) withKey: 3) withValue: 4) printString , ' ' , ((#(1 2) -> 'x') = (#(1 2) -> 'x')) printString.
t1 , ' ' , t2.
