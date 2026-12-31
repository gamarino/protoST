"EXPECT: #(true true true 3)"
"§9.11 (addendum §4.8), final review of 0.20.0 (ledger 96): a ByteArray is
 immutable, so a ValueSequence reads its bytes directly, as Array withAll:
 accepts it: ValueSequence withAll:, the instance-side withAll: (and ,) and
 ValueSet withAll: take one, each byte a SmallInteger. Up to the review they
 refused it ('expects a collection, not #[1 2]')."
{ (ValueSequence withAll: #[1 2 255]) = #{1. 2. 255}.
  (#{0} , #[1 2]) = #{0. 1. 2}.
  (ValueSequence withAll: #[]) isEmpty.
  (ValueSet withAll: #[7 7 8 9]) size }
