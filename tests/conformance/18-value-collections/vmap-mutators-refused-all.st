"EXPECT: #(true true)"
"Addendum §4.5, §7 VC1, final review of 0.20.0 (B I1): every in-place
 mutator lib/kernel/values.st refuses on a ValueMap is refused by name, with
 the VC1 text that names that selector (and its alternative, when there is
 one), never through an inherited Collection or Dictionary method that
 happens to reach another refusal, and never as a silent no-op; the receiver
 keeps its entries. The selectors are the eleven values.st refuses."
| m generic cases bad |
m := (ValueMap new withAt: #a put: 1) withAt: #b put: 2.
generic := ' cannot change it; build a new one with the with… messages'.
cases := {
  { #at:put:. {#a. 9}. 'at:put: cannot change it; answer a new one with withAt:put:' }.
  { #removeKey:. {#a}. 'removeKey: cannot change it; answer a new one with withoutKey:' }.
  { #removeKey:ifAbsent:. {#a. [nil]}. 'removeKey:ifAbsent: cannot change it; answer a new one with withoutKey:' }.
  { #add:. {#c -> 3}. 'add: cannot change it; answer a new one with withAt:put:' }.
  { #addAll:. {{#c -> 3}}. 'addAll: cannot change it; answer a new one with withAll:' }.
  { #at:ifAbsentPut:. {#c. [3]}. 'at:ifAbsentPut:' , generic }.
  { #remove:. {1}. 'remove:' , generic }.
  { #remove:ifAbsent:. {1. [nil]}. 'remove:ifAbsent:' , generic }.
  { #removeAll. {}. 'removeAll' , generic }.
  { #removeAll:. {{1}}. 'removeAll:' , generic }.
  { #removeAllSuchThat:. {[:v | true]}. 'removeAllSuchThat:' , generic } }.
bad := cases reject: [:c |
  ([m perform: (c at: 1) withArguments: (c at: 2) asArray. #notRefused]
     on: ModificationForbidden do: [:e | e messageText])
    = ('a ValueMap is a value: ' , (c at: 3))].
{ bad isEmpty. m size = 2 and: [(m at: #a) = 1 and: [(m at: #b) = 2]] }
