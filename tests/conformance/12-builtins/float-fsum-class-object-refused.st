"EXPECT: #('fsum: the argument does not answer size and at: as a sequence' 'fsum: the argument does not answer size and at: as a sequence' 'fsumOfProducts:with: the argument does not answer size and at: as a sequence')"
"STATUS S53: a collection class object is not a sequence, and Float fsum:
 refuses it instead of summing it as empty."
{ [Float fsum: Array] on: Error do: [:e | e messageText].
  [Float fsum: OrderedCollection] on: Error do: [:e | e messageText].
  [Float fsumOfProducts: Array with: Array] on: Error do: [:e | e messageText] }
