"EXPECT: #('DateTime' true '01:02:03' true true 'Timestamp' 'Time' 'Duration' '0:00:01:30.000' true 'Duration' 90)"
"0.20.2 (STATUS S67): importing the time module keeps the kernel's Time and
 Duration protocol. The module's Time and Duration are bound to the globals,
 as before, but they are value subclasses of the kernel's, so a program, and
 the calendar module, that read the global Time after the import still find
 utcMicroseconds, hour:minute:second: and the monotonic clocks (DateTime
 nowUTC signalled doesNotUnderstand: utcMicroseconds on 0.20.1), and the
 global Duration keeps the kernel's printString. The module's own protocol
 is unchanged: m Time now answers a Timestamp, and a Timestamp difference a
 Duration."
| c m t |
c := Import from: 'calendar'.
m := Import from: 'time'.
t := m Time now.
{ c DateTime nowUTC class name.
  Time utcMicroseconds > 1767225600000000.
  (Time hour: 1 minute: 2 second: 3) printString.
  Time millisecondClockValue isInteger.
  m Time == Time.
  t class name.
  m Time superclass name.
  m Duration superclass name.
  (m Duration seconds: 90) printString.
  [nil] timeToRun asMilliseconds >= 0.
  ((t + (m Duration seconds: 90)) - t) class name.
  ((t + (m Duration seconds: 90)) - t) asSeconds }
