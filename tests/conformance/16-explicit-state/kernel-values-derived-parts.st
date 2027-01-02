"EXPECT: #(7 1 5 3 true false 'refused' 'refused' true 'ValueMap ValueMap x true' true 'refused')"
"0.20.2 (review of S66, minors 2 and 3): a Date's weekday is derived from
 the date by its pre-birth initialize, not a settable field, so no generated
 update can make a Date whose weekday contradicts it: withDay: derives it
 again and there is no withWeekday: (nor a year:month:day:weekday:
 constructor). 2027-01-02 is a Saturday (7), 1970-01-01 a Thursday (5),
 2000-02-29 a Tuesday (3); Date today agrees with the system's weekday. An
 HTTPRequest made by the server holds its headers and its query as ValueMaps,
 so its generated = and hash read values only, and two requests built from
 equal parts are equal."
Import from: 'http'.
| d dnu server base got r1 r2 |
dnu := [:block | [block value. 'answered'] on: MessageNotUnderstood do: [:e | 'refused']].
d := Date year: 2027 month: 1 day: 2.
server := HTTPServer on: 0 handler: [:req |
  got := req.
  req headers class name , ' ' , req query class name , ' ' , (req query at: 'a') , ' '
    , (req headerAt: 'Host') notNil printString].
server startInBackground.
base := 'http://127.0.0.1:' , server port printString.
r1 := HTTPClient get: base , '/p?a=x'.
server stop.
r2 := HTTPRequest method: got method path: got path query: got query headers: got headers
  body: got body peer: got peer.
{ d dayOfWeek.
  (d withDay: 3) dayOfWeek.
  (Date year: 1970 month: 1 day: 1) dayOfWeek.
  (Date year: 2000 month: 2 day: 29) dayOfWeek.
  Date today dayOfWeek = (nil __localTimeFields at: 7).
  d respondsTo: #withWeekday:.
  dnu value: [d withWeekday: 1].
  dnu value: [Date year: 2027 month: 1 day: 2 weekday: 7].
  (d withDay: 3) = (Date year: 2027 month: 1 day: 3).
  r1 body.
  r2 = got and: [r2 hash = got hash].
  [got headers at: 'x' put: 1. 'written'] on: Error do: [:e | 'refused'] }
