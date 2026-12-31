"EXPECT: #('withAll: expects key -> value Associations, not 3' 'withAll: expects key -> value Associations, not 3')"
"Addendum §7 VC3: an element that is not an Association, or an argument that
 is not a collection, is refused with InvalidArgument."
{ [ValueMap withAll: { 3 }] on: InvalidArgument do: [:e | e messageText].
  [ValueMap new withAll: 3] on: InvalidArgument do: [:e | e messageText] }
