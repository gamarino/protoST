"EXPECT: #(#('UUID' true true true true true true true true true true) #('UUID' true true true true true true true true true true) #('UUID' true true true true true true true true true true) 'UUID is a value class: make one with bytes:' true)"
"0.20.2 (STATUS S65, finding R3-1): a UUID is born immutable. fromString:,
 fromBytes: and new answer a value; a reflective write by every route
 (instVarAt:put:, instVarNamed:put:, perform:, the answer of shallowCopy and
 of deepCopy) signals ModificationForbidden and writes nothing; deepCopy
 answers an equal value; basicNew is refused, while new keeps answering a
 fresh version-4 UUID. Each row: class name, isValueClass, the refusals,
 deepCopy =, and the printString unchanged after all of them."
| m U refused probe |
m := Import from: 'uuid'.
U := m UUID.
refused := [:block | [block value. false] on: ModificationForbidden do: [:e | true]].
probe := [:v | | before |
  before := v printString.
  { v class name.
    v class isValueClass.
    refused value: [v instVarAt: 1 put: (ByteArray new: 16)].
    refused value: [v instVarAt: 2 put: 0].
    refused value: [v instVarNamed: 'bytes' put: (ByteArray new: 16)].
    refused value: [v perform: #instVarAt:put: with: 1 with: nil].
    v copy == v and: [v shallowCopy == v].
    refused value: [v shallowCopy instVarAt: 1 put: nil].
    refused value: [v deepCopy instVarAt: 1 put: nil].
    v deepCopy = v and: [v deepCopy ~~ v].
    v printString = before } ].
{ probe value: (U fromString: '12345678-1234-5678-1234-567812345678').
  probe value: (U fromBytes: (ByteArray new: 16)).
  probe value: U new.
  [U basicNew] on: Error do: [:e | e messageText].
  ((U new bytes at: 7) bitAnd: 16rF0) = 16r40 }
