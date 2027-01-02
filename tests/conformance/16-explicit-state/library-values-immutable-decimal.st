"EXPECT: #(#('Decimal' true true true true true true true true true true true) #('Decimal' true true true true true true true true true true true) #('Decimal' true true true true true true true true true true true) #('Decimal' true true true true true true true true true true true) #('Decimal' true true true true true true true true true true true) 'Decimal is a value class: make one with sign:coefficient:exponent:kind:' 'Decimal is a value class: make one with sign:coefficient:exponent:kind:')"
"0.20.2 (STATUS S65, finding R3-1): a Decimal is born immutable. Every
 constructor and the parser answer a value; a reflective write by every route
 (instVarAt:put:, instVarNamed:put:, perform: of either, the answer of
 shallowCopy and of deepCopy) signals ModificationForbidden and writes
 nothing; deepCopy answers an equal value; basicNew and new are refused.
 Each row: class name, isValueClass, then the refusals, deepCopy =, and the
 printString unchanged after all of them."
| m D refused probe |
m := Import from: 'decimal'.
D := m Decimal.
refused := [:block | [block value. false] on: ModificationForbidden do: [:e | true]].
probe := [:v | | before |
  before := v printString.
  { v class name.
    v class isValueClass.
    refused value: [v instVarAt: 1 put: 1].
    refused value: [v instVarAt: 3 put: 7].
    refused value: [v instVarNamed: 'coefficient' put: 5000].
    refused value: [v perform: #instVarAt:put: with: 2 with: 9].
    refused value: [v perform: #instVarNamed:put: with: 'kind' with: #nan].
    v copy == v and: [v shallowCopy == v].
    refused value: [v shallowCopy instVarAt: 2 put: 9].
    refused value: [v deepCopy instVarAt: 2 put: 9].
    (v deepCopy sameRepresentationAs: v) and: [v deepCopy ~~ v or: [v isNaN]].
    v printString = before } ].
{ probe value: (D fromString: '500.5').
  probe value: (D sign: 1 coefficient: 120 exponent: -2).
  probe value: (D infinity: 0).
  probe value: (D nan: 7 signaling: true sign: 1).
  probe value: (D fromString: '-1E+3').
  [D basicNew] on: Error do: [:e | e messageText].
  [D new] on: Error do: [:e | e messageText] }
