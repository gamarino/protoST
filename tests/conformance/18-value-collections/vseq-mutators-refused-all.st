"EXPECT: true"
"Addendum §4.5, §7 VC1: every in-place mutator a kernel collection defines is
 refused on a ValueSequence, never a silent no-op, and the receiver is
 unchanged."
| s cases results |
s := ValueSequence withAll: #(3 1 2).
cases := {
  #addFirst: -> {0}. #addLast: -> {0}. #removeFirst -> {}. #removeLast -> {}.
  #remove: -> {1}. #addAll: -> {#(4 5)}. #removeAll: -> {#(1)}.
  #sort -> {}. #sort: -> {[:a :b | a <= b]} }.
results := cases collect: [:c |
  [s perform: c key withArguments: c value asArray. #notRefused]
    on: ModificationForbidden do: [:e | #mf]].
(results allSatisfy: [:r | r = #mf]) and: [s asArray = #(3 1 2)]
