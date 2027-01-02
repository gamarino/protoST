"EXPECT: #(#('Duration' true true true true true true true) #('Duration' true true true true true true true) #('Duration' true true true true true true true) #('Time' true true true true true true true) #('Time' true true true true true true true) #('Date' true true true true true true true) #('Date' true true true true true true true) #('Date' true true true true true true true) #('FileReference' true true true true true true true) #('FileReference' true true true true true true true) #('OSProcessResult' true true true true true true true) #('MessagePackExt' true true true true true true true) #('MessagePackExt' true true true true true true true) #('MessagePackMap' true true true true true true true) #('MessagePackMap' true true true true true true true) #('HTTPRequest' true true true true true true true) 'Duration is a value class: make one with milliseconds:' 'Time is a value class: make one with hours:minutes:seconds:' 'Date is a value class: make one with year:month:day:weekday:' 'FileReference is a value class: make one with path:' 'MessagePackExt: the ext type must be an Integer from -128 to 127' 'Duration: the milliseconds must be an Integer, not 1.5' '/tmp/a')"
"0.20.2 (STATUS S66): the kernel's value types are born immutable: Duration,
 Time, Date, FileReference, OSProcessResult, MessagePackExt and
 MessagePackMap, and the http module's HTTPRequest. Each value comes from a
 real route (the constructors, arithmetic, timeToRun, Date today, the
 FileReference navigation, OSProcess run:, the MessagePack decoder, the
 generated constructor); a reflective write by every route (instVarAt:put:,
 instVarNamed:put:, perform:, the answer of shallowCopy and of deepCopy)
 signals ModificationForbidden and writes nothing; copy and shallowCopy
 answer the receiver; deepCopy answers an equal value; basicNew and new are
 refused; MessagePackExt type:data: keeps its checks; a Duration count is
 an Integer. Each row: class name, isValueClass, copy == receiver, the
 refusals, deepCopy =, and the printString unchanged after all of them."
Import from: 'http'.
| refused probe f ext map hdrs |
refused := [:block | [block value. false] on: ModificationForbidden do: [:e | true]].
probe := [:v | | before field |
  before := v printString.
  field := v class allInstVarNames first.
  { v class name.
    v class isValueClass.
    v copy == v and: [v shallowCopy == v].
    refused value: [v instVarAt: 1 put: 7].
    refused value: [v instVarNamed: field put: 7].
    refused value: [v perform: #instVarAt:put: with: 1 with: 8].
    refused value: [v deepCopy instVarAt: 1 put: 3].
    v deepCopy = v and: [v printString = before] } ].
f := FileReference path: '/tmp/a'.
ext := MessagePack decodeOrdered: (MessagePack encode: (MessagePackExt type: 5 data: #[1 2 3])).
map := MessagePack decodeOrdered: (MessagePack encode: (Dictionary new at: 'k' put: 1; yourself)).
hdrs := Dictionary new at: 'host' put: 'x'; yourself.
{ probe value: (Duration milliseconds: 1500).
  probe value: (Duration seconds: 2) + (Duration milliseconds: 5).
  probe value: [nil] timeToRun.
  probe value: (Time hour: 1 minute: 2 second: 3).
  probe value: Time now.
  probe value: (Date year: 2026 month: 2 day: 28).
  probe value: ((Date year: 2026 month: 2 day: 28) addDays: 1).
  probe value: Date today.
  probe value: f.
  probe value: (f / 'b') parent.
  probe value: (OSProcess shell: 'exit 3').
  probe value: (MessagePackExt type: 5 data: #[1 2 3]).
  probe value: ext.
  probe value: (MessagePackMap withAll: { 'a' -> 1 }).
  probe value: map.
  probe value: (HTTPRequest method: 'GET' path: '/x' query: Dictionary new headers: hdrs body: '' peer: 'p').
  [Duration basicNew] on: Error do: [:e | e messageText].
  [Time new] on: Error do: [:e | e messageText].
  [Date basicNew] on: Error do: [:e | e messageText].
  [FileReference new] on: Error do: [:e | e messageText].
  [MessagePackExt type: 500 data: #[]] on: Error do: [:e | e messageText].
  [Duration milliseconds: 1.5] on: Error do: [:e | e messageText].
  f pathString }
