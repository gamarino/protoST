"EXPECT: true"
"Addendum §5.3 (C2, D76): a literal array nested in a literal is read-only too."
[(#(1 #(2 3)) at: 2) at: 1 put: 0. false] on: ModificationForbidden do: [:e | true]
