"EXPECT: #(#(1 3) #(7 nil) #(9 4) #(5 3) #(5 3) #(6 6 3) #(6 6 3) #(2 7) #(6 7 8) #(5 7) 7 #(3 1 4))"
"STATUS S54: the compiler's own frame slots (the sealed environment, the
 box and scope dictionary of a de-optimised conditional, the cascade
 receiver, the inlined to:do: counter and limit, the ifNotNil: argument, an
 inlined block's temporaries, the doYielding: loop state) are outside the
 name table, so a program temporary spelled like one of them is its own
 variable. Each name below is the one the compiler would give the hidden
 slot at that point; before the fix the two shared a slot."
Object subclass: #D.
D >> ifTrue: blk  ^ blk value
Object subclass: #U.
U >> sealedM  | __sealed__ x | __sealed__ := 3. x := 1. ^ { [x] value. __sealed__ }
U >> sealedArg: a  | __sealed__ | ^ { [a] value. __sealed__ }
U >> sealedBlock  ^ [:a | | __sealed__ | __sealed__ := 4. { [a] value. __sealed__ }] value: 9
U >> box: f  | __deopt_box__ y | __deopt_box__ := 3. y := 5. ^ { f ifTrue: [y]. __deopt_box__ }
U >> scope: f  | __deopt_scope__ y | __deopt_scope__ := 3. y := 5. ^ { f ifTrue: [y := y + 1]. y. __deopt_scope__ }
U >> casc  | a __cascade_tmp_3 | __cascade_tmp_3 := 7. a := OrderedCollection new add: 1; add: 2; yourself. ^ { a size. __cascade_tmp_3 }
U >> todo  | s __td_i_4 __td_end_4 | __td_i_4 := 7. __td_end_4 := 8. s := 0. 1 to: 3 do: [:i | s := s + i]. ^ { s. __td_i_4. __td_end_4 }
U >> nn: v  | __nn_3 | __nn_3 := 7. ^ { v ifNotNil: [:w | w + 1]. __nn_3 }
U >> bt  | __bt_3 | __bt_3 := 7. 3 > 2 ifTrue: [ | z | z := 1 ]. ^ __bt_3
U >> dy  | s __dy_coll_4 __dy_i_4 | __dy_coll_4 := 1. __dy_i_4 := 4. s := 0. #(1 2) doYielding: [:e | s := s + e]. ^ { s. __dy_coll_4. __dy_i_4 }
{ U new sealedM. U new sealedArg: 7. U new sealedBlock. U new box: true. U new box: D new.
  U new scope: true. U new scope: D new. U new casc. U new todo. U new nn: 4. U new bt. U new dy }
