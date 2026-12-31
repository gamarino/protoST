"EXPECT: #('Pt is a value class: make one with x:y:' 'Pt is a value class: make one with x:y:' 'Pt is a value class: make one with x:y:' 'Pt is a value class: make one with x:y:' 'Pt is a value class: make one with x:y:' 1)"
"0.20.1 review focus 2, V5: the reflective sends perform: and
 perform:withArguments: dispatch as a send does, so they find the refusals
 bound on the value class's metaclass; the generated constructor answers a
 value through the same route."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
{ [Pt perform: #new] on: Error do: [:e | e messageText].
  [Pt perform: #basicNew] on: Error do: [:e | e messageText].
  [Pt perform: #newChild] on: Error do: [:e | e messageText].
  [Pt perform: #basicNew withArguments: #()] on: Error do: [:e | e messageText].
  [Pt perform: #new: with: 3] on: Error do: [:e | e messageText].
  (Pt perform: #x:y: with: 1 with: 2) x }
