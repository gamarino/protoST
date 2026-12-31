"EXPECT: #('ro' true 'ro' '(5 to: 50 by: 5)' 'NumericInterval' 'ro' '(1 to: 20 by: 4)' 'zero' 'NumericInterval' 'ro' true '(1 to: 10 by: 4)' true)"
"0.20.1, S59: a kernel NumericInterval is born immutable, and no copy route
 makes a writable one. Three routes skip NumericInterval >> shallowCopy and
 reach Object's copies: a super send from an extension method of
 NumericInterval, the private copy-with-values primitive sent directly, and
 Object >> deepCopy reached by a super send from a Collection extension
 method. In 0.20.0 each answered a NumericInterval whose instVarNamed:put:
 succeeded. Now Object's shallowCopy answers the receiver itself, and the
 copy-with-values primitive (Object's deepCopy included) answers another
 immutable NumericInterval built as from:to:by: builds it: nil keeps the
 receiver's bound, and a zero step is refused. The receiver is unchanged."
NumericInterval >> rawCopy
  ^ super shallowCopy
Collection >> rawDeep
  ^ super deepCopy
| r w a b k d |
r := 1 to: 10 by: 4.
w := [:o | [o instVarNamed: 'start' put: 99. #written] on: ModificationForbidden do: [:e | #ro]].
a := r rawCopy.
b := r __copyWithInstVarValues: #(5 50 5).
k := r __copyWithInstVarValues: #(nil 20 nil).
d := r rawDeep.
{ w value: r.
  a == r. w value: a.
  b printString. b class name. w value: b.
  k printString.
  [r __copyWithInstVarValues: #(nil nil 0). #made] on: Error do: [:e | #zero].
  d class name. w value: d. d = r.
  r printString. r size = 3 }
