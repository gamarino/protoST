"EXPECT: #('VA is a value class: make one with z:' 'VA is a value class: make one with z:' 'VA is a value class: make one with z:' 'VA is a value class: make one with z:' 5)"
"0.20.1 review focus 2, V5: Association has its own class-side basicNew and
 new primitives, which fall through to the generic allocator for a user
 subclass. A value subclass of Association is refused by both, sent
 directly and through a class-side super send that skips the refusals bound
 on its metaclass."
Association valueSubclass: #VA instanceVariableNames: 'z'.
VA class >> make
  ^ super basicNew
VA class >> makeNew
  ^ super new
{ [VA basicNew] on: Error do: [:e | e messageText].
  [VA new] on: Error do: [:e | e messageText].
  [VA make] on: Error do: [:e | e messageText].
  [VA makeNew] on: Error do: [:e | e messageText].
  (VA z: 5) z }
