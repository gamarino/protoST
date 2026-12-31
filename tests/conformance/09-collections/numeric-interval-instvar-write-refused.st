"EXPECT: #(true true true 1 0.25 #() #(0.0 0.25 0.5 0.75 1.0) true nil 9)"
"0.20.1, maintainer decision 3b: a NumericInterval is immutable, so
 instVarNamed:put:, which wrote it up to 0.20.0, is refused with
 ModificationForbidden, as on an integer Interval since 0.20.0 (the accepted
 exception to addendum §5.5, STATUS). instVarNamed: still reads, and nothing
 was written. NumericInterval basicNew is immutable as well (without bounds),
 so the setter setFrom:to:by: cannot fill it. An instance of a program's
 subclass stays mutable."
NumericInterval subclass: #OwnRange instanceVariableNames: ''.
| refusal e f o b |
refusal := [:i :name | [i instVarNamed: name put: 9. nil] on: ModificationForbidden do: [:x | x messageText]].
e := 1 to: 0.
f := 0.0 to: 1.0 by: 0.25.
o := OwnRange from: 1 to: 5 by: 1.
o instVarNamed: 'stop' put: 9.
b := NumericInterval basicNew.
{ (refusal value: e value: 'start') = 'instVarNamed:put: cannot write the instance variable ''start'' of a NumericInterval: the receiver is immutable; nothing was written'.
  (refusal value: e value: 'zork') = 'instVarNamed:put: cannot write the instance variable ''zork'' of a NumericInterval: the receiver is immutable; nothing was written'.
  (refusal value: f value: 'step') = 'instVarNamed:put: cannot write the instance variable ''step'' of a NumericInterval: the receiver is immutable; nothing was written'.
  e instVarNamed: 'start'.
  f instVarNamed: 'step'.
  e asArray.
  f asArray.
  ([b setFrom: 1 to: 2 by: 1. nil] on: ModificationForbidden do: [:x | x messageText])
    = 'cannot assign to the instance variable ''start'' of a NumericInterval: the receiver is immutable; nothing was written'.
  b instVarNamed: 'start'.
  o size }
