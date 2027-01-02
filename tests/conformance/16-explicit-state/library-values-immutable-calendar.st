"EXPECT: #(#('CalendarDate' true true true true true true true true) #('CalendarDate' true true true true true true true true) #('TimeOfDay' true true true true true true true true) #('TimeOfDay' true true true true true true true true) #('DateTime' true true true true true true true true) #('DateTime' true true true true true true true true) #('DateTime' true true true true true true true true) #('DateTime' true true true true true true true true) #('TimeSpan' true true true true true true true true) #('TimeSpan' true true true true true true true true) #('ZoneOffset' true true true true true true true true) #('ZoneOffset' true true true true true true true true) #('ZoneName' true true true true true true true true) 'CalendarDate is a value class: make one with year:month:day:' 'TimeSpan is a value class: make one with days:seconds:microseconds:')"
"0.20.2 (STATUS S65, finding R3-1): the calendar values (CalendarDate,
 TimeOfDay, DateTime, TimeSpan, ZoneOffset, ZoneName) are born immutable.
 Every constructor, the calendar arithmetic and nowUTC answer a value; a
 reflective write by every route (instVarAt:put:, instVarNamed:put:,
 perform:, the answer of shallowCopy and of deepCopy) signals
 ModificationForbidden and writes nothing; deepCopy answers an equal value;
 basicNew is refused. Each row: class name, isValueClass, the refusals,
 deepCopy =, and the printString unchanged after all of them."
| m refused probe off |
m := Import from: 'calendar'.
refused := [:block | [block value. false] on: ModificationForbidden do: [:e | true]].
probe := [:v | | before |
  before := v printString.
  { v class name.
    v class isValueClass.
    refused value: [v instVarAt: 1 put: 1].
    refused value: [v instVarNamed: (v class allInstVarNames last) put: 1].
    refused value: [v perform: #instVarAt:put: with: 1 with: 2].
    v copy == v and: [v shallowCopy == v].
    refused value: [v shallowCopy instVarAt: 1 put: 3].
    refused value: [v deepCopy instVarAt: 1 put: 3].
    v deepCopy = v and: [v deepCopy ~~ v and: [v printString = before]] } ].
off := m ZoneOffset microseconds: -10800000000.
{ probe value: (m CalendarDate year: 2026 month: 11 day: 10).
  probe value: (m CalendarDate fromOrdinal: 739930).
  probe value: (m TimeOfDay hour: 12 minute: 30 second: 5).
  probe value: (m TimeOfDay hour: 1 minute: 2 second: 3 microsecond: 4 fold: 1 zone: off).
  probe value: (m DateTime year: 2026 month: 11 day: 10 hour: 12 minute: 0 second: 0
    microsecond: 0 fold: 0 zone: off).
  probe value: (m DateTime utcFields: #(2026 11 10 15 0 0 0) zoneName: (m ZoneName key: 'America/Argentina/Buenos_Aires')).
  probe value: (m DateTime fromUnixMicroseconds: 1794322800000000 zone: off).
  probe value: m DateTime nowUTC.
  probe value: (m TimeSpan days: 0 seconds: -1 microseconds: 0).
  probe value: (m TimeSpan microseconds: 86400000001).
  probe value: off.
  probe value: m ZoneOffset utc.
  probe value: (m ZoneName key: 'UTC').
  [m CalendarDate basicNew] on: Error do: [:e | e messageText].
  [m TimeSpan new] on: Error do: [:e | e messageText] }
