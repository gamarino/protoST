"Exercise 10 — How far does it scale, and why no further?

 The same computation (counting primes up to 120 000) on one thread and split
 across 12 actors. Run it several times changing the pool size:
   PROTOST_WORKERS=1 protost 10-scaling.st
   PROTOST_WORKERS=2 protost 10-scaling.st
   PROTOST_WORKERS=4 protost 10-scaling.st
   protost 10-scaling.st            (default: the cores, up to 8)
 Write down the speedup of each run. Before measuring, predict:
   a) is the curve linear up to the number of physical cores?
   b) what changes if the computation allocates memory at every step?
      (compare with exercise 4: there, four actors allocating
      take quite a lot more than a quarter of the four-thread time.)"

Object subclass: #Sieve

Sieve >> isPrime: n
  | d |
  n < 2 ifTrue: [ ^ false ].
  d := 2.
  [ d * d <= n ] whileTrue: [
    (n \\ d) = 0 ifTrue: [ ^ false ].
    d := d + 1 ].
  ^ true

Sieve >> countFrom: a to: b
  | c |
  c := 0.
  a to: b do: [:n | (self isPrime: n) ifTrue: [ c := c + 1 ] ].
  ^ c

| limit parts t1 t2 r1 r2 step fs |
limit := 120000.
parts := 12.
t1 := Time millisecondsToRun: [ r1 := Sieve new countFrom: 1 to: limit ].
step := limit // parts.
t2 := Time millisecondsToRun: [
  fs := (0 to: parts - 1) collect: [:i |
    Sieve new asActor countFrom: i * step + 1 to: (i + 1) * step ].
  r2 := (Future whenAll: fs) wait inject: 0 into: [:x :y | x + y ] ].
Transcript showCr: 'primes: ', r1 printString, ' and ', r2 printString.
Transcript showCr: 'they match: ', (r1 = r2) printString.
Transcript showCr: '~ one thread: ', t1 printString, ' ms; ', parts printString, ' actors: ', t2 printString, ' ms'.
Transcript showCr: '~ speedup: ', (t1 * 10 // (t2 max: 1) / 10.0) printString, 'x'.
