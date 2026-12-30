"EXPECT: #(true true true true true true true true #(1 2 3))"
"Only a sequence is a replacement. A Set, a Dictionary, a Bag, a ValueMap, a
 ValueSet and a String signal InvalidArgument, whose text ends with 'send it
 asArray first', in replaceFrom:to:with: and copyReplaceFrom:to:with:; nothing
 is written."
| a d run |
a := {1. 2. 3}.
d := Dictionary new.
d at: 1 put: 7; at: 2 put: 8.
run := [:replacement |
  ([a replaceFrom: 1 to: 2 with: replacement. false]
      on: InvalidArgument do: [:e | e messageText endsWith: 'send it asArray first'])
    and: [[a copyReplaceFrom: 1 to: 2 with: replacement. false]
      on: InvalidArgument do: [:e | e messageText endsWith: 'send it asArray first']]].
{ run value: (Set withAll: #(7 8)).
  run value: d.
  run value: (Bag withAll: #(7 8)).
  run value: (ValueMap new withAt: 1 put: 7).
  run value: (ValueSet withAll: #(7 8)).
  run value: 'ab'.
  run value: #[7 8].
  [a replaceFrom: 1 to: 2 with: (Set withAll: #(7 8)) startingAt: 1. false]
    on: InvalidArgument do: [:e | true].
  a }
