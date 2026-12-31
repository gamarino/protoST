"EXPECT: doesNotUnderstand: setInstVar:from:to: (receiver class: Object)"
"Explicit-state spec §13.1, addendum A14, conformance 86 (replaces 85):
 setInstVar:from:to:, deprecated since 0.17.0, is removed in 0.20.0, the
 release that brings values. A send is MessageNotUnderstood; its text is
 the runtime's doesNotUnderstand: form."
[Object new setInstVar: #a from: nil to: 1] on: MessageNotUnderstood do: [:e | e messageText]
