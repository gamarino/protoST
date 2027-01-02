"EXPECT: #(#('Timestamp' true true true true true true true) #('Timestamp' true true true true true true true) #('Duration' true true true true true true true) #('Duration' true true true true true true true) #('Duration' true true true true true true true) #('Duration' true true true true true true true) 'Timestamp is a value class: make one with millis:' 'Duration is a value class: make one with millis:' 90 90000)"
"0.20.2 (STATUS S65): the Timestamp and Duration of the time module are born
 immutable. Their constructors and their arithmetic answer values; a
 reflective write by every route (instVarAt:put:, instVarNamed:put:,
 perform:, the answer of shallowCopy and of deepCopy) signals
 ModificationForbidden and writes nothing; deepCopy answers an equal value;
 basicNew is refused. Each row: class name, isValueClass, the refusals,
 deepCopy =, and asMilliseconds unchanged after all of them."
| m refused probe t d |
m := Import from: 'time'.
refused := [:block | [block value. false] on: ModificationForbidden do: [:e | true]].
probe := [:v | | before |
  before := v asMilliseconds.
  { v class name.
    v class isValueClass.
    refused value: [v instVarAt: 1 put: 0].
    refused value: [v instVarNamed: 'millis' put: 0].
    refused value: [v perform: #instVarAt:put: with: 1 with: 0].
    refused value: [v shallowCopy instVarAt: 1 put: 0].
    refused value: [v deepCopy instVarAt: 1 put: 0].
    v deepCopy = v and: [v asMilliseconds = before] } ].
t := m Timestamp fromMilliseconds: 1000.
d := m Duration seconds: 90.
{ probe value: t.
  probe value: t + d.
  probe value: d.
  probe value: (m Duration minutes: 2) - d.
  probe value: (t + d) - t.
  probe value: (m Duration milliseconds: 5) + d.
  [m Timestamp basicNew] on: Error do: [:e | e messageText].
  [m Duration basicNew] on: Error do: [:e | e messageText].
  ((t + d) - t) asSeconds.
  d asMilliseconds }
