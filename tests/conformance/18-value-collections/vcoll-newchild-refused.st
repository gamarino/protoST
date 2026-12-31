"EXPECT: #(true true true true)"
"Addendum §4.9 and §7 (VC2), final review of 0.20.0 (A M1): newChild on a
 kernel value collection class is refused with the VC2 text, as subclassing
 one is; up to the review it answered a mutable child of the kernel class, a
 ValueSequence with no value in it. Object newChild still answers a child."
| refusal |
refusal := [:block | [block value. nil] on: Error do: [:e | e messageText]].
{ (refusal value: [ValueSequence newChild])
    = 'ValueSequence cannot be subclassed; hold one in a field of a value class instead'.
  (refusal value: [ValueMap newChild])
    = 'ValueMap cannot be subclassed; hold one in a field of a value class instead'.
  (refusal value: [ValueSet newChild])
    = 'ValueSet cannot be subclassed; hold one in a field of a value class instead'.
  (refusal value: [Object newChild]) isNil }
