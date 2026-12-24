"With one worker: the holder actor binds Scope and, inside a collect: block (so
 the wait cannot suspend), waits on the first helper, whose message therefore
 runs on the same thread inside the holder's wait (waitHelping). That message
 must see none of the holder's bindings; it binds Scope itself and waits, again
 inside a block, on the second helper, whose message runs one level deeper on
 the same thread and must see neither. Each binding is back when its wait
 ends. The holder's handler, established inside its binding, must not see the
 first helper's binding either: the first helper signals a Warning that only
 the holder's on:do: could catch, and its default action answers nil."
Object subclass: #Holder.
Holder >> run: h1 with: h2
  ^ Scope value: #holder during: [
      [ #(1) collect: [:x | { (h1 nest: h2) wait. Scope value } ] ]
        on: Warning do: [:e | e resume: #caughtByHolder ] ].
Object subclass: #Helper.
Helper >> nest: h2
  ^ { Scope value.
      Scope value: #h1 during: [
        #(1) collect: [:x | { (h2 read) wait. Scope value. Warning signal: 'not the holder''s' } ] ].
      Scope value }.
Helper >> read
  ^ Scope value.

Smalltalk at: #Scope put: ScopedValue new.
(Holder new asActor run: Helper new asActor with: Helper new asActor) wait
