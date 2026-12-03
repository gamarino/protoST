"Exercise 3 — What does an instance that already existed see when the class changes?

 In protoCore an object's parent chain is fixed when it is built.
 Before running it, fill in the table with true/false:

                         old instance      new instance
   method added before
   addBehavior:
   mixin from addBehavior:
   method added after
   addBehavior:
   instance variable
   added by redeclaring"

Object subclass: #Dot
  instanceVariableNames: 'x'

Dot >> x
  ^ x

Object subclass: #Describable

Describable >> describe
  ^ 'I am ', self printString

| oldInst newInst |
oldInst := Dot new.

Dot >> double
  ^ 2

('old understands #double: ', (oldInst respondsTo: #double) printString) displayNl.

Dot addBehavior: Describable.
newInst := Dot new.
('new understands #describe: ', (newInst respondsTo: #describe) printString) displayNl.
('old understands #describe: ', (oldInst respondsTo: #describe) printString) displayNl.
('old isKindOf: Dot: ', (oldInst isKindOf: Dot) printString) displayNl.

Dot >> triple
  ^ 3

('new understands #triple: ', (newInst respondsTo: #triple) printString) displayNl.
('old understands #triple: ', (oldInst respondsTo: #triple) printString) displayNl.

"Redeclare a class (with no addBehavior: in between) with another instance
 variable, as a file-in of a newer version would."
Object subclass: #Cell
  instanceVariableNames: 'a'

Cell >> a: v
  a := v

| c |
c := Cell new a: 1; yourself.

Object subclass: #Cell
  instanceVariableNames: 'a b'

Cell >> b
  ^ b

"In 0.7.0, if the next line started with '(', the parser took it as the
 argument of a call-form send b(...) inside the method (fixed in 0.8.0)."
Transcript showCr: 'the old cell understands #b: ', (c respondsTo: #b) printString.
Transcript showCr: 'and its b is: ', c b printString.
Transcript showCr: 'same class: ', (c class == Cell) printString.
