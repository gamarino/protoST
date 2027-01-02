"EXPECT: #('DateTime: the instant form (zone America/Argentina/Buenos_Aires) has fold 0, not 1' 'DateTime: the instant form (zone America/Argentina/Buenos_Aires) has fold 0, not 1' 'DateTime: the instant form (zone America/Argentina/Buenos_Aires) has fold 0, not 1' 0 '2026-11-10 12:00:00Z[America/Argentina/Buenos_Aires]' false '2026-11-10 03:00:00Z[America/Argentina/Buenos_Aires]' '2026-11-10 15:00:00' '12:00:00[Europe/Paris]' '2026-11-10 12:00:00-03:00' '2 days, 1:00:00')"
"0.20.2 (STATUS S65, D82, LANGUAGE.md 4.14.9): the generated updates of the
 calendar values.
 - An instant form (a DateTime in a ZoneName) has fold 0, as on 0.20.1, where
   no route could build another: withFold: 1 on one, the generated
   constructor with a ZoneName and fold 1, and withZone: of a fold-1 wall
   clock to a ZoneName are refused; its fold stays 0.
 - A generated update replaces the stored field and converts nothing:
   12:00 at -03:00 withZone: a ZoneName is the instant 12:00Z in that zone,
   another instant (not = to the original); withHour: of the instant form
   sets the UTC hour; withZone: nil keeps the UTC fields as a naive wall
   clock; TimeOfDay withZone: keeps the wall clock. To move an instant to
   another zone, build it from the instant: utcOrdinalMicroseconds:zone:
   gives the wall clock at the offset.
 - TimeSpan's updates are normalised as a construction is."
| m z off i w fold1 |
m := Import from: 'calendar'.
z := m ZoneName key: 'America/Argentina/Buenos_Aires'.
off := m ZoneOffset microseconds: -10800000000.
i := m DateTime utcFields: #(2026 11 10 15 0 0 0) zoneName: z.
w := m DateTime year: 2026 month: 11 day: 10 hour: 12 minute: 0 second: 0 microsecond: 0 fold: 0 zone: off.
fold1 := m DateTime year: 2026 month: 11 day: 10 hour: 12 minute: 0 second: 0 microsecond: 0 fold: 1 zone: off.
{ [i withFold: 1] on: Error do: [:e | e messageText].
  [m DateTime zone: z year: 2026 month: 11 day: 10 hour: 15 minute: 0 second: 0 microsecond: 0 fold: 1]
    on: Error do: [:e | e messageText].
  [fold1 withZone: z] on: Error do: [:e | e messageText].
  i fold.
  (w withZone: z) printString.
  (w withZone: z) = w.
  (i withHour: 3) printString.
  (i withZone: nil) printString.
  ((m TimeOfDay hour: 12 minute: 0 second: 0) withZone: (m ZoneName key: 'Europe/Paris')) printString.
  (m DateTime utcOrdinalMicroseconds: i utcOrdinalMicroseconds zone: off) printString.
  ((m TimeSpan days: 1 seconds: 5 microseconds: 0) withSeconds: 90000) printString }
