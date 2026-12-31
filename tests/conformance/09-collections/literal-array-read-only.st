"EXPECT: #(true true true true)"
"Addendum §5.3 (C2, D76): a literal array is read-only. at:put:, sort:,
 replaceFrom:to:with: and sort signal ModificationForbidden with the VC4
 text, which says the literal is read-only; nothing is written."
{ [#(1 2 3) at: 1 put: 9. false]
      on: ModificationForbidden do: [:e | e messageText includesSubstring: 'is read-only'].
  [#(3 1 2) sort: [:a :b | a <= b]. false]
      on: ModificationForbidden do: [:e | e messageText includesSubstring: 'is read-only'].
  [#(1 2 3) replaceFrom: 1 to: 2 with: #(7 8). false]
      on: ModificationForbidden do: [:e | e messageText includesSubstring: 'is read-only'].
  [#(3 1 2) sort. false]
      on: ModificationForbidden do: [:e | e messageText includesSubstring: 'is read-only'] }
