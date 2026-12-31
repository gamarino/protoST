"EXPECT: #(2 5 15 1 11 7 #(3 3 3) 3 #(3 3 3) 3 4 #(3 3 3) 2 2 9 1 3 3 1 2 #(6 7 8))"
"Addendum §5.2 (C1), final review of 0.20.0 (B I2): a block's environment is
 sealed only when sealing cannot change what the program computes, so each
 shape below answers what it answered in 0.19.3, where no environment was
 sealed. The shapes are the ones the review probed: an assignment in a
 cascade after the block; blocks made in both arms of ifTrue:ifFalse:, with
 and without a later assignment, and with a receiver that is not a Boolean
 (the arms then run as real blocks); a block made in a whileTrue: condition
 while the body assigns; assignments nested two inlined blocks deep, inside
 and:, inside ifNil:, and as the receiver of an inlined conditional; blocks
 made in to:do:, whileTrue: and timesRepeat: bodies; a temporary of an outer
 real block; an argument; and assignments that all come before the block.
 The expected answer is 0.19.3's (the reference binary of the release)."
Object subclass: #Yes.
Yes >> ifTrue: a ifFalse: b  ^ a value
Object subclass: #Shapes.
Shapes >> casc  | t b oc | t := 1. oc := OrderedCollection new. oc add: (b := [t]); add: (t := 2); yourself. ^ b value
Shapes >> both: f  | t b | t := 1. f ifTrue: [b := [t]] ifFalse: [b := [t + 10]]. t := 5. ^ b value
Shapes >> bothNoAfter: f  | t b | t := 1. f ifTrue: [b := [t]] ifFalse: [b := [t + 10]]. ^ b value
Shapes >> nested: f  | t b | t := 1. b := [t]. f ifTrue: [ 1 > 0 ifTrue: [ t := 7 ] ]. ^ b value
Shapes >> whileLoop  | t bs i | bs := OrderedCollection new. i := 0. [i < 3] whileTrue: [i := i + 1. t := i. bs add: [t]]. ^ (bs collect: [:x | x value]) asArray
Shapes >> whileCond  | t b n | t := 1. n := 0. [b := [t]. n < 2] whileTrue: [n := n + 1. t := t + 1]. ^ b value
Shapes >> loopBefore  | t bs | bs := OrderedCollection new. 1 to: 3 do: [:i | bs add: [t]. t := i]. ^ (bs collect: [:x | x value]) asArray
Shapes >> andOr: f  | t b | t := 1. b := [t]. (f and: [t := 3. true]). ^ b value
Shapes >> inBlockArg  | b | b := [:x | | y | y := x. [y]]. ^ (b value: 4) value
Shapes >> timesRepeat  | t bs | bs := OrderedCollection new. t := 0. 3 timesRepeat: [t := t + 1. bs add: [t]]. ^ (bs collect: [:x | x value]) asArray
Shapes >> ifNil: v  | t b | t := 1. b := [t]. v ifNil: [t := 2]. ^ b value
Shapes >> caseInlineRecv  | t b | t := 1. b := [t]. (t := 2) > 1 ifTrue: [nil]. ^ b value
Shapes >> argAfter: x  | b | b := [x]. ^ b value
Shapes >> loopFirst  | t b | 1 to: 3 do: [:i | t := i]. b := [t]. ^ b value
Shapes >> whileFirst  | t b | t := 0. [t < 3] whileTrue: [t := t + 1]. b := [t]. ^ b value
Shapes >> deoptAssignBefore: f  | t b | f ifTrue: [t := 1] ifFalse: [t := 2]. b := [t]. ^ b value
Shapes >> blockInLoopNoAssign  | t bs | t := 5. bs := OrderedCollection new. 1 to: 3 do: [:i | bs add: [t + i]]. ^ (bs collect: [:x | x value]) asArray
| s |
s := Shapes new.
{ s casc. s both: true. s both: false. s bothNoAfter: true. s bothNoAfter: false.
  s nested: true. s whileLoop. s whileCond. s loopBefore. s andOr: true. s inBlockArg.
  s timesRepeat. s ifNil: nil. s caseInlineRecv. s argAfter: 9.
  s bothNoAfter: Yes new. s loopFirst. s whileFirst. s deoptAssignBefore: Yes new.
  s deoptAssignBefore: false. s blockInLoopNoAssign }
