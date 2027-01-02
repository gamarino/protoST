"EXPECT: #(true true true true true true true true true true true true 1 1 'Timestamp' 'Time' 90000 'Duration: the milliseconds must be an Integer, not 1000.5')"
"0.20.2 (STATUS S67, review I1): importing the time module binds the globals
 Time and Duration to the module's value subclasses (D64), but the kernel's
 = and hash do not read those globals: they compare through the receiver's
 own class chain (Object >> _isSameValueKind:). So a kernel Duration or Time
 made before the import equals one made after it, in both directions, a Time
 equals itself, = agrees with hash, and a Set holds one of each. On 0.20.1
 and before this fix, kd = kd2 and kt = kt answered false after the import
 and md = kd was false while kd = md was true. Also pinned: the module's
 Time now answers a Timestamp while the kernel's Time is its superclass, and
 a Duration accepts any number whose millisecond count is an exact Integer
 (minutes: 1.5) and refuses the others with the Integer text."
| kd kd2 kt m md mt |
kd := Duration milliseconds: 1500.
kd2 := Duration milliseconds: 1500.
kt := Time hour: 1 minute: 2 second: 3.
m := Import from: 'time'.
md := Duration milliseconds: 1500.
mt := Time hour: 1 minute: 2 second: 3.
{ kd = kd2. kd = md. md = kd. kd hash = md hash.
  kt = kt. kt = mt. mt = kt. kt hash = mt hash.
  (Date year: 2027 month: 1 day: 2) = (Date year: 2027 month: 1 day: 2).
  (kd + md) = (Duration seconds: 3).
  md = (m Duration seconds: 3/2).
  (kd = (Duration milliseconds: 1501)) not.
  (Set new add: kd; add: md; add: kd2; yourself) size.
  (Set new add: kt; add: mt; yourself) size.
  Time now class name.
  Time superclass name.
  (m Duration minutes: 1.5) asMilliseconds.
  [Duration seconds: 1.0005] on: Error do: [:e | e messageText] }
