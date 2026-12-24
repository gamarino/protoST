"A wait made directly inside value:during: in an actor method, then a send to
 another actor and a wait on it: the binding must still be there after both
 waits. A wait inside the block of value:during: runs in a nested engine, so it
 helps instead of suspending the actor (a frame snapshot would not restore the
 binding). Guards that invariant: if value:during: were ever compiled inline,
 the wait would suspend and the binding would be lost after the resume."
Object subclass: #W.
W >> slow
  ^ (Future after: 20) wait; yourself.
W >> run: other
  ^ Scope value: #held during: [ | a |
      a := (Future after: 20) wait.
      other slow wait.
      { a. Scope value } ].
Smalltalk at: #Scope put: ScopedValue new.
{ (W new asActor run: W new asActor) wait. Scope value }
