"EXPECT: #(true true)"
"Addendum §4.5, §7 VC1, final review of 0.20.0 (B I1): every in-place
 mutator lib/kernel/values.st refuses on a ValueSet is refused by name, with
 the VC1 text that names that selector (and its alternative, when there is
 one), never through an inherited Collection or Set method that happens to
 reach another refusal, and never as a silent no-op; the receiver keeps its
 elements. The selectors are the seven values.st refuses."
| s generic cases bad |
s := ValueSet withAll: #(1 2 3).
generic := ' cannot change it; build a new one with the with… messages'.
cases := {
  { #add:. {4}. 'add: cannot change it; answer a new one with with:' }.
  { #addAll:. {#(4 5)}. 'addAll: cannot change it; answer a new one with withAll:' }.
  { #remove:. {1}. 'remove: cannot change it; answer a new one with without:' }.
  { #remove:ifAbsent:. {1. [nil]}. 'remove:ifAbsent: cannot change it; answer a new one with without:' }.
  { #removeAll. {}. 'removeAll' , generic }.
  { #removeAll:. {#(1)}. 'removeAll:' , generic }.
  { #removeAllSuchThat:. {[:e | true]}. 'removeAllSuchThat:' , generic } }.
bad := cases reject: [:c |
  ([s perform: (c at: 1) withArguments: (c at: 2) asArray. #notRefused]
     on: ModificationForbidden do: [:e | e messageText])
    = ('a ValueSet is a value: ' , (c at: 3))].
{ bad isEmpty. s size = 3 and: [#(1 2 3) allSatisfy: [:e | s includes: e]] }
