"-- time.st: the Time standard-library module --

Provides wall-clock access and a small timestamp / duration object model.
A thin idiomatic protoST face over two C++ clock primitives:

  __currentMillis    — epoch milliseconds (system clock, wall time).
  __monotonicMillis  — milliseconds from a monotonic steady clock.

Both primitives are bootstrapped onto Object, so this module is pure protoST
on top of them — no per-module primitive loading.

SCOPE
  This module is deliberately minimal: wall-clock access plus basic
  timestamp / duration arithmetic. There are NO timezones and NO calendar
  (no year/month/day decomposition). A Timestamp is an opaque instant; a
  Duration is an opaque span. They compose, compare and subtract.

USAGE
  m := Import from: 'time'.
  t := m Time now.                  => a Timestamp for the current instant
  t asMilliseconds.                 => epoch milliseconds (a positive integer)
  d := m Duration seconds: 90.
  d asSeconds.                      => 90
  later := t + d.                   => a Timestamp 90 s after t
  (later - t) asSeconds.            => 90
  m Time millisecondsToRun: [ ... ] => elapsed monotonic milliseconds"

"=== Time ==================================================================="

"The module's Time is a value subclass of the kernel's Time (STATUS S67): it
 owns the class-side entry points now, which answers a Timestamp here, and
 millisecondsToRun:, and inherits every other class-side message of the
 kernel's (utcMicroseconds, hour:minute:second:, the clocks), so code that
 reads the global Time after the import, DateTime nowUTC included, keeps
 working. It is never instantiated by this module.

 Importing the module binds the globals Time and Duration to the module's
 subclasses, as every module binds the classes it declares (D64). Code that
 reads the global after the import therefore gets the module's protocol:
 Time now answers a Timestamp, not a kernel Time of day (the kernel's is
 still reachable as Time superclass now). The kernel's = and hash do not
 read the globals (Object >> _isSameValueKind:), so a Time or a Duration
 made before the import equals the one made after it, both ways."
Time valueSubclass: #Time.

"A Timestamp for the current instant, taken from the system (wall) clock."
Time class >> now
  ^ Timestamp fromMilliseconds: self __currentMillis.

"Evaluate aBlock and answer the elapsed wall time in milliseconds, measured
 with the monotonic clock so an NTP step cannot corrupt the result. The
 answer is a non-negative integer (the monotonic clock never runs backwards)."
Time class >> millisecondsToRun: aBlock
  | start |
  start := self __monotonicMillis.
  aBlock value.
  ^ self __monotonicMillis - start.

"=== Timestamp =============================================================="

"Timestamp wraps a single instant as an integer count of epoch milliseconds.
 It is a value class (LANGUAGE.md 4.14, STATUS S65): born complete from its
 generated constructor millis:, never written after birth; arithmetic
 answers fresh Timestamp / Duration values."
Object valueSubclass: #Timestamp
  instanceVariableNames: 'millis'.

"The generated constructor is millis:; the count is an Integer."
Timestamp >> initialize
  millis isInteger ifFalse: [
    ^ Error signal: 'Timestamp: the milliseconds must be an Integer, not ' , millis printString ].

"Class-side constructor: a Timestamp at the given epoch-millisecond count."
Timestamp class >> fromMilliseconds: anInteger
  ^ self millis: anInteger.

"The instant as epoch milliseconds — the raw integer."
Timestamp >> asMilliseconds
  ^ millis.

"The instant as whole epoch seconds (truncated)."
Timestamp >> asSeconds
  ^ millis // 1000.

"True when the receiver is the same instant as aTimestamp."
Timestamp >> = aTimestamp
  ^ millis = aTimestamp asMilliseconds.

"True when the receiver is strictly earlier than aTimestamp."
Timestamp >> < aTimestamp
  ^ millis < aTimestamp asMilliseconds.

"True when the receiver is no later than aTimestamp."
Timestamp >> <= aTimestamp
  ^ millis <= aTimestamp asMilliseconds.

"True when the receiver is strictly later than aTimestamp."
Timestamp >> > aTimestamp
  ^ millis > aTimestamp asMilliseconds.

"True when the receiver is no earlier than aTimestamp."
Timestamp >> >= aTimestamp
  ^ millis >= aTimestamp asMilliseconds.

"The difference between two Timestamps — a Duration. A later receiver minus
 an earlier argument yields a positive Duration."
Timestamp >> - aTimestamp
  ^ Duration milliseconds: millis - aTimestamp asMilliseconds.

"This instant advanced by aDuration — a fresh Timestamp."
Timestamp >> + aDuration
  ^ Timestamp fromMilliseconds: millis + aDuration asMilliseconds.

"=== Duration ==============================================================="

"The module's Duration is a value subclass of the kernel's Duration (STATUS
 S67), which holds the span as an integer count of milliseconds
 (milliseconds:, seconds:, asMilliseconds, asSeconds, +, -, <, =, hash,
 printOn:) and refuses a count that is not an Integer. It adds minutes: and
 the other orderings; arithmetic answers fresh Duration values."
Duration valueSubclass: #Duration.

"Class-side constructor: a Duration of the given number of minutes. The
 millisecond count must be an exact Integer (the kernel's rule): minutes: 1.5
 is 90000 milliseconds."
Duration class >> minutes: aNumber
  ^ self milliseconds: aNumber * 60000.

"True when the receiver is no longer than aDuration."
Duration >> <= aDuration
  ^ self asMilliseconds <= aDuration asMilliseconds.

"True when the receiver is strictly longer than aDuration."
Duration >> > aDuration
  ^ self asMilliseconds > aDuration asMilliseconds.

"True when the receiver is no shorter than aDuration."
Duration >> >= aDuration
  ^ self asMilliseconds >= aDuration asMilliseconds.
