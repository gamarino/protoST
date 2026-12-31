"EXPECT: #(ValueSequence #(2 3) ValueSequence 6 ValueSequence 2)"
"Addendum §4.6: the derived protocol walks the receiver's snapshot, and
 collect:, select:, reject: and , answer a ValueSequence."
| s |
s := ValueSequence withAll: #(1 2 3).
{ (s collect: [:e | e * 2]) class.
  (s select: [:e | e > 1]) asArray.
  (s reject: [:e | e > 1]) class.
  s inject: 0 into: [:a :e | a + e].
  (s , #(4)) class.
  s detect: [:e | e > 1] }
