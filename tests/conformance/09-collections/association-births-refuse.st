"EXPECT: #(true true)"
"Addendum §5.4 (D77): an Association made by Association key:value: and one
 answered by the MessagePack decoder are values: a write signals
 ModificationForbidden (VC5)."
{ [(Association key: 1 value: 2) value: 3. false] on: ModificationForbidden do: [:e | e messageText includesSubstring: 'withValue:'].
  [(MessagePack decodeFirst: (MessagePack encode: 5)) key: 3. false] on: ModificationForbidden do: [:e | e messageText includesSubstring: 'withKey:'] }
