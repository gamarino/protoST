"EXPECT: #(true nil true nil #(1 2 3 4 5))"
"Addendum §5.5 (C4), accepted exception to 'no visible change' (STATUS): an
 Interval with native bounds is immutable, so instVarNamed:put:, which wrote
 any name on it up to 0.19.3, is refused. instVarNamed: still reads."
| i refusal |
refusal := [:name | [i instVarNamed: name put: 9. nil] on: ModificationForbidden do: [:e | e messageText]].
i := 1 to: 5.
{ (refusal value: 'zork') = 'instVarNamed:put: cannot write the instance variable ''zork'' of an Interval: the receiver is immutable; nothing was written'.
  i instVarNamed: 'zork'.
  (refusal value: 'start') = 'instVarNamed:put: cannot write the instance variable ''start'' of an Interval: the receiver is immutable; nothing was written'.
  i instVarNamed: 'start'.
  i asArray }
