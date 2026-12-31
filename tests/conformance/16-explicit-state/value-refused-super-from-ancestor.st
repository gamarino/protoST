"EXPECT: #('Pt is a value class: make one with x:y:' 'Pt is a value class: make one with x:y:' 'Pt is a value class: make one with x:y:' 'Pt is a value class: make one with x:y:' 'Pt is a value class: make one with x:y:' true)"
"0.20.1 review focus 2, V5: a super send in a class-side method defined ABOVE
 the value class (on its ordinary superclass's metaclass, and on Object
 class) starts its lookup above the value class's metaclass, so it skips
 the refusals bound there and reaches the generic basicNew / new / newChild
 primitives with the value class as receiver. Every one still makes no
 instance. The ordinary superclass keeps its plain allocator."
Object subclass: #Base.
Base class >> make
  ^ super basicNew
Base class >> makeNew
  ^ super new
Base class >> makeChild
  ^ super newChild
Object class >> vcProbeMake
  ^ super basicNew
Base valueSubclass: #Pt instanceVariableNames: 'x y'.
Object class >> vcProbeMakeNew
  ^ super new
{ [Pt make] on: Error do: [:e | e messageText].
  [Pt makeNew] on: Error do: [:e | e messageText].
  [Pt makeChild] on: Error do: [:e | e messageText].
  [Pt vcProbeMake] on: Error do: [:e | e messageText].
  [Pt vcProbeMakeNew] on: Error do: [:e | e messageText].
  Base make class == Base }
