"EXPECT: #(nil nil 'mine' nil #('mine' nil))"
"§8.8: a message sent to an actor runs with none of the sender's bindings, a message the actor sends itself included"
Object subclass: #Probe.
Probe >> read
  ^ (Smalltalk at: #Scope) value.
Probe >> sendSelf: proxy into: aFuture
  ^ (Smalltalk at: #Scope) value: #mine during: [ proxy deliverInto: aFuture. self read ].
Probe >> deliverInto: aFuture
  aFuture resolve: self read.
Probe >> ask: other
  ^ (Smalltalk at: #Scope) value: #mine during: [ { self read. other read wait } ].
Smalltalk at: #Scope put: ScopedValue new.
| p f r1 r2 r3 r4 |
p := Probe new asActor.
f := Future new.
r1 := Scope value: #main during: [ p read wait ].
r2 := (p sendSelf: p into: f) wait.
r3 := f wait.
r4 := Scope value: #main during: [ (p ask: Probe new asActor) wait ].
{ r1. Scope value. r2. r3. r4 }
