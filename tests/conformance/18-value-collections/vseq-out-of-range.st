"EXPECT: #('oob' 'oob' 'oob' 'oob')"
"Addendum §4.5: an index out of range signals SubscriptOutOfBounds, as
 Array at: does, and so does withoutFirst on an empty sequence. (#oob, a
 symbol of 6 bytes or fewer, prints as the equal String: STATUS D35.)"
| s |
s := ValueSequence withAll: #(1 2 3).
{ [s withAt: 4 put: 0] on: SubscriptOutOfBounds do: [:e | #oob].
  [s withoutAt: 0] on: SubscriptOutOfBounds do: [:e | #oob].
  [s withAt: 5 insert: 0] on: SubscriptOutOfBounds do: [:e | #oob].
  [ValueSequence new withoutFirst] on: SubscriptOutOfBounds do: [:e | #oob] }
