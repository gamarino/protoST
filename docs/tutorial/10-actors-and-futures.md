# Chapter 10 — Actors and futures

[Tutorial index](../TUTORIAL.md) · Previous: [Chapter 9](09-standard-library.md) · Next: [Chapter 11 — The advanced object model](11-advanced-object-model.md)

---

This is the chapter that makes protoST *protoST*. Everything so far — objects,
messages, blocks, classes, exceptions, collections — is recognisable
Smalltalk-80. The **actor model** is protoST's own contribution: a built-in
concurrency model where any object can become a self-scheduling, thread-safe
unit, and message sends to it run in parallel.

If you are a Smalltalk programmer, this is the first chapter that is *not* the
dialect you know. If you come from Python or JavaScript, this is `async`/`await`
and threads — but reorganised around the object, not around the function.

## 10.1 The problem actors solve

Concurrency is hard because of *shared mutable state*. Two threads touching the
same object's fields at the same time produce races, and the usual cure —
locks — is error-prone, deadlock-prone, and clutters every method.

The actor model removes the problem instead of managing it. An **actor** is an
object with three guarantees:

1. It has **private state** that nothing outside it can touch directly.
2. Messages sent to it go into a **mailbox** and are processed **one at a
   time** — never two at once.
3. Different actors run **in parallel**, on a pool of worker threads.

Because only one message runs on a given actor at a time, that actor's state is
never racing against itself — and you never wrote a lock. Because different
actors run in parallel, you still get real concurrency. The single-message
rule *is* the synchronisation.

protoST builds this into the language. It is not a library you import; it is
two messages — `asActor` and `wait` — and a scheduler.

## 10.2 Promoting an object to an actor

Any object becomes an actor by sending it `asActor`:

```smalltalk
sensor := TempSensor new.
actor := sensor asActor.
```

`asActor` answers an **actor proxy** wrapping the original object. The wrapped
object is unchanged — `asActor` does not mutate it. From now on you send
messages to the *proxy*, and the proxy is where the actor guarantees live.

> **In Python** the closest thing is wrapping an object so its methods run on a
> dedicated thread or in an `asyncio` task — there is no built-in. **In
> JavaScript** a Web Worker is an isolated execution context, but you cannot
> simply "promote an existing object" into one. **In protoST** `asActor` does
> exactly that: take an ordinary object, get back a concurrency-safe proxy of
> it, in one message. The object did not have to be *written* as an actor.

## 10.3 Sending to an actor returns a `Future`

Here is the behaviour that changes everything. A message sent to an actor proxy
does **not** run immediately and does **not** block the caller. It is placed on
the actor's mailbox, and the send returns — *right away* — a **`Future`**: a
placeholder for the answer that does not exist yet.

```smalltalk
"-- actor-send.st --"
Object subclass: #Calc
  instanceVariableNames: ''.

Calc >> double: n
  ^ n * 2.

calc := Calc new asActor.
f := calc double: 21.        "f is a Future — NOT 42, not yet"
f wait displayNl.            "block until the actor finishes; answer 42"
```

```bash
$ ./build/protost actor-send.st
42
```

`calc double: 21` returns instantly with a `Future`. The actor's worker runs
`double:` at some point. `f wait` blocks the caller until the future *settles*,
then answers the resolved value, `42`.

> **In JavaScript** this is close to `async`/`await`: an `async` function call
> returns a `Promise` immediately; `await` waits for it. A protoST `Future`
> plays the role of a JavaScript `Promise`, and `wait` the role of `await`.
> **In Python** it is an `asyncio` coroutine returning an awaitable. The mental
> model transfers, with two differences. In JS/Python *you* decide which
> functions are `async`; in protoST, *every* send to an actor is asynchronous,
> automatically, because the asynchrony belongs to the actor, not to the
> method. And `await` never blocks a thread, while `wait` suspends only at the
> top level of an actor's method (§10.7): at a script's top level it blocks
> the main thread, and inside a block that a primitive evaluates it holds its
> worker (§10.8).

## 10.4 The `Future` protocol

A `Future` is `pending` until the actor finishes its message, then either
`resolved` with a value or `rejected` with an exception. You interact with it
through:

| Message | Effect |
|---------|--------|
| `wait` | block until settled; answer the value, or re-signal the rejection (§10.9) |
| `thenDo:` | register a block to run with the value once resolved |
| `catch:` | register a block to run with the cause once rejected |
| `resolve:` | settle the future with a value (for a manually-created future) |
| `rejectWith:` | settle the future with a rejection cause |
| `Future whenAll: futures`, `f1 & f2` | a future of the Array of all the values |
| `Future whenAny: futures`, `f1 \| f2` | a future of the first value to arrive |

`wait` is the synchronous workhorse. `thenDo:` is the *callback* form — it
registers code to run later, without blocking:

```smalltalk
"-- then-do.st --"
Object subclass: #Calc
  instanceVariableNames: ''.

Calc >> square: n
  ^ n * n.

calc := Calc new asActor.
f := calc square: 9.
captured := nil.
f thenDo: [ :v | captured := v ].
f wait.
captured displayNl.
```

```bash
$ ./build/protost then-do.st
81
```

`thenDo:` registers the block; when the future resolves with `81`, the block
runs and stores it. (The `wait` here is only to make the script wait for the
actor before reading `captured` — `thenDo:` itself does not block.)

You can also build a `Future` directly with `Future new` and settle it yourself
with `resolve:` — useful when you need a promise that something *other* than an
actor will fulfil:

```bash
$ ./build/protost -e '| f | f := Future new. f resolve: 99. f wait'
99
```

## 10.5 The payoff: real parallelism

The single most important consequence of "every actor send returns a future
immediately" is that you can **fire many sends and let them run at once**. You
do not wait for each before starting the next — you start them all, *then*
collect the results.

```smalltalk
"-- parallel.st --"
Object subclass: #Sensor
  instanceVariableNames: ''.

Sensor >> read
  Object sleep: 100.        "simulate 100ms of I/O latency"
  ^ 7.

a := Sensor new asActor.
b := Sensor new asActor.
c := Sensor new asActor.

"Fire all three reads — each returns a Future instantly."
fa := a read.
fb := b read.
fc := c read.

"Now collect — the three reads ran concurrently on different workers."
((fa wait) + (fb wait) + (fc wait)) displayNl.
```

```bash
$ time ./build/protost parallel.st
21

real	0m0,130s
```

Three sensor reads, each taking 100ms, complete in about 130ms — *not* 300ms.
The three actors ran their `read` methods at the same time, on different
worker threads. The proof: force the runtime to a single worker and the same
script takes about 330ms:

```bash
$ time PROTOST_WORKERS=1 ./build/protost parallel.st
21

real	0m0,330s
```

Same program, same result, about 2.5× the wall-clock time — because with one
worker the three reads are forced to run one after another. (Times measured
on one 12-thread Linux notebook, 2026-12-12, with protoCore 3.7.0; the
startup cost of the runtime is included, so yours will differ in the digits,
not in the ratio's direction.) The reads overlap on separate worker threads,
and you did not write a single thread, lock, or `async` keyword to get it.

What this demo shows is *overlap*: a sleeping read occupies a worker without
using a core, so it would overlap on a one-core machine too. It does not
measure multi-core speedup. For CPU-bound work, the same fan-out runs on
several cores at once; the measured figures (and their limits) are in the
[*Performance* section of the README](../../README.md#performance)
(CPU-bound actors run about 2× faster on the default pool than on one
worker there, not 8×).

> **In JavaScript** the parallel pattern is `await Promise.all([a, b, c])` —
> start all the promises, then await them together. **In protoST** the pattern
> is "send to all the actors first (`fa := a read. fb := b read. …`), wait on
> all the futures after". Same shape: *fan out, then join*. The mistake to
> avoid is the same in both languages — `(a read) wait` immediately, then
> `(b read) wait` — which serialises what could be parallel.

## 10.6 `self` inside an actor, and the synchronisation boundary

When a method runs *on behalf of* an actor, `self` is the **wrapped base
object**, not the proxy. So a self-send inside an actor method — `self
helper` — is an ordinary synchronous dispatch: it does *not* re-enqueue on the
mailbox. The actor boundary is crossed only by sending a message to the
*proxy*.

This matters for three rules you must honour:

1. **One actor per wrapped object.** The serialisation belongs to the proxy
   and its mailbox. Wrapping the same object in two proxies and driving both
   re-introduces the races `asActor` was meant to remove.
2. **A pre-`asActor` reference bypasses the mailbox.** If you keep the
   original object reference and send to *it* (not the proxy) after
   promotion, that send runs on your thread, unsynchronised against the
   actor's worker.
3. **Actors talk only through proxies.** One actor never reaches inside another
   actor's wrapped object — cross-actor communication is exclusively
   message sends to the proxy.

Follow these and the actor model's safety holds. Break them and you are back to
shared-state concurrency.

> The actor proxy forwards every message asynchronously **except** the few
> that are about the reference itself, which it answers at once: identity and
> equality (`==`, `=`, `hash`, so an actor can be found in a collection), nil
> tests (`isNil`, `ifNil:` …), `isActor`, and printing — `printString` answers
> `'a Thing (actor)'` without running the object's own `printOn:` on another
> thread. To get the object's own printable form, ask the actor for it with a
> message of yours (a method that answers `self printString`) and `wait`.

## 10.7 Cooperative yield — scaling past the thread count

There is one more piece, and it is what lets protoST run *thousands* of actors
on a handful of threads.

When an actor's running method sends `wait` to a *pending* future — for
instance, an actor that has delegated work to another actor and now needs the
answer — the actor **suspends cooperatively**. Its worker thread is *released*
to run other actors. When the awaited future settles, the suspended actor
resumes (on some worker) and its method continues from the `wait` point with
the resolved value.

The consequence: a `wait` inside an actor does *not* tie up a worker thread.
So you can have ten thousand actors, each waiting on others, on a pool of
eight threads — the waiting actors cost nothing while they wait. This is how
the digital-twin pattern scales: a fleet of interdependent twins is a fleet of
mostly-waiting actors, and mostly-waiting actors are nearly free.

**The rule that comes with it: an actor that waits handles no other message.**
While an actor's method is parked on `wait`, its mailbox is not processed —
that is what keeps "one message at a time" true, so the actor's instance
variables never need a lock. It also means two actors must never `wait` on
each other. If actor A waits for a reply from B, and B, to produce it, waits
for a reply from A, neither can proceed: A's mailbox holds B's request, and A
is not reading it. protoST detects such a cycle when the `wait` that would
close it is reached and signals an `Error` instead of hanging:

```smalltalk
"-- deadlock.st --"
Object subclass: #Peer instanceVariableNames: 'other'.
Peer >> other: aPeer  other := aPeer.
Peer >> ping  ^ other pong wait.
Peer >> pong  ^ other ping wait.

a := Peer new asActor.
b := Peer new asActor.
(a other: b) wait.
(b other: a) wait.
([ a ping wait ] on: Error do: [ :e | e messageText copyFrom: 1 to: 9 ]) displayNl.
```

```bash
$ ./build/protost deadlock.st
deadlock:
```

The full text goes on to explain the rule. The check follows the futures that
actors answer: a cycle that goes through a `Future new` you resolve by hand is
not detected, and then the program waits for ever (STATUS.md D39). The cure is
not to wait for a
reply that may need you: inside an actor, register what should happen with the
reply — `aFuture thenDo: [ :v | … ]`, `catch:`, or `Future whenAll:` for
several — and return from the method, so the actor keeps reading its mailbox
and can serve the request the other actor sends it. `wait` stays the right
tool at the top level of a script, and inside an actor that waits only on
actors which never call back into it.

> **In Python** this is the `asyncio` event loop — an `await` yields control so
> the loop can run other tasks. **In JavaScript** it is the same single-loop
> cooperative scheduling. **In protoST** the cooperative yield happens on a
> `wait` inside actor code, and crucially it is *multi-threaded* underneath:
> protoST gets `asyncio`-style scaling (cheap waiting) *and* real multi-core
> parallelism (the worker pool) at once. Note one boundary: a `wait` from the
> *main* thread — a script's top level, the REPL — instead blocks that OS
> thread. The main thread is a synchronous client of the actor world.

## 10.8 Iterating over actors — `doYielding:`

The fan-out pattern in §10.5 works because it is *manually unrolled*: you
write each send and each `wait` by name. That is fine for two or three
known actors, but suppose you have an `OrderedCollection` of N actors —
sensors, twins, drivers — and you want each to handle a request and then
collect the answers. The natural Smalltalk shape is `do:`:

```smalltalk
sensors do: [ :s | results add: (s read) wait ].
```

This works inside an actor method, with one difference from a `wait`
written directly in the method: `do:` is a primitive that evaluates the
block from C++, and an actor cannot be suspended in the middle of a
primitive (its position in the iteration would be lost). So a `wait`
inside a block that a primitive evaluates — `do:`, `collect:`,
`inject:into:`, `ensure:`, `on:do:` and the like — keeps its worker
thread busy until the reply arrives; the worker runs other actors'
messages while it waits, and the result is the same as anywhere else.
(Before 0.4.0 such a `wait` silently ended the loop after one element.)

When you would rather free the worker while waiting, the
compiler-recognised selector **`doYielding:`** iterates in bytecode, so a
`wait` inside it suspends the actor cooperatively:

```smalltalk
"-- worked example: a Driver actor that fan-outs to its sensors --"
Object subclass: #Driver instanceVariableNames: 'sensors'.

Driver >> setSensors: ss  sensors := ss.  ^ self.

Driver >> readAll
  | results |
  results := OrderedCollection new.
  sensors doYielding: [ :s | results add: (s read) wait ].
  ^ results.
```

`doYielding:` is the compiler's bytecode-loop desugar of `do:` — same
iteration semantics, but the loop body lives in bytecode (using `at:` +
`value:`) inside the engine's normal dispatch, so the block can yield
cooperatively without losing place in the iteration.

The shape applies on both legs of a fan-out / fan-in:

```smalltalk
Driver >> readAllParallel
  | requests results |
  requests := OrderedCollection new.
  results  := OrderedCollection new.
  "Fan-out — no wait, no yield, regular `do:` would also work here, but
   `doYielding:` is consistent."
  sensors doYielding: [ :s | requests add: (s read) ].
  "Fan-in — `wait` may yield per element. doYielding: keeps the loop alive."
  requests doYielding: [ :r | results add: r wait ].
  ^ results.
```

**One limit worth knowing**:

**`doYielding:` only works on `SequenceableCollection`s** (Array,
OrderedCollection, Interval, String) — collections that answer
`at:` and `size`. Set, Dictionary and Bag still use the regular
polymorphic `do:`, where a `wait` inside the block blocks the worker as
described above.

**Integer loops yield too.** `1 to: N do: [:i | body]` with a literal
one-argument block is compiler-inlined into a bytecode loop in the
calling frame — the same mechanism that makes `doYielding:` yieldable —
so a `wait` *inside* its body suspends the actor cooperatively:

```smalltalk
1 to: rounds do: [ :i |
    results add: (workers at: i) ping wait ].
```

The benchmark `benchmarks/actors/multi_producer.st` shows the full
multi-driver fan-out / fan-in pattern.

**The nested-wait limit.** A worker holds at most 16 waits nested in
blocks that primitives evaluate; past that the pool adds a worker, up to
256. A program that needs more nested waits than that cannot proceed:
the runtime signals `deadlock: too many nested waits` when it can prove
nothing will end a wait, and otherwise the program waits for ever
(STATUS.md D56). Keep waits at the top level of actor methods, or in
`doYielding:` and integer loops, and the limit does not apply.

> **In JavaScript** the analogue is `for (const s of sensors)
> { results.push(await s.read()) }` — the `for...of` works correctly
> with `await` because JavaScript loops are themselves bytecode in V8,
> not a primitive that calls back into the engine. `doYielding:` is
> the equivalent: the iteration is bytecode, so `wait` cooperates.

## 10.9 Errors in an actor

An exception unhandled inside an actor method does not crash the program. It
propagates to the actor's worker loop, which **rejects that message's future**
with the exception. The actor stays alive and goes on to its next message.

A `wait` on a rejected future re-signals the actor's exception in the waiter,
with its class and its text, so you catch it with an ordinary handler
([Chapter 7](07-exceptions.md)):

```smalltalk
"-- actor-error.st --"
Error subclass: #SensorFault.

Object subclass: #Risky
  instanceVariableNames: ''.

Risky >> attempt
  ^ SensorFault signal: 'the actor failed'.

actor := Risky new asActor.
f := actor attempt.
([ f wait ] on: SensorFault do: [ :e | 'handled: ' , e messageText ]) displayNl.
```

```bash
$ ./build/protost actor-error.st
handled: the actor failed
```

The actor's `attempt` signals a `SensorFault`; that rejects `f`; `f wait`
signals the same `SensorFault` again in the main program, where the
`on: SensorFault do:` handler catches it (`on: Error do:` would too). A future
you reject yourself with a value that is not an exception
(`f rejectWith: 'cause'`) is re-signalled as an `Error` with the text
`Future rejected: cause`. One caveat worth knowing: a partial mutation an
actor method performed *before* it raised is **not** rolled back — protoST
has no transactional default.

## 10.10 Atoms — lock-free shared cells

An actor serialises *logic* over a piece of state: one message at a time. That
is exactly what you want for a stateful entity — a pump, an account. But
sometimes many actors need to update **one shared value** — a global counter, a
registry, a shared world graph — and there is no logic to serialise, just an
update. Routing every update through a single "owner" actor works, but that
actor becomes a bottleneck: every other actor queues behind it.

For that, protoST gives you a third tool, next to immutable values and actors:
the **`Atom`** — a shared mutable cell updated *lock-free*, by an optimistic
compare-and-swap. (If you know Clojure: an actor is its `agent`, an `Atom` is
its `atom`.)

<!-- snippet-group: atom -->
```smalltalk
total := Atom on: 0.        "a shared cell, starting at 0"
total value.                "=> 0"
```

You update it with **`swap:`** — you hand it a block that maps the current
value to the next one:

<!-- snippet-group: atom -->
```smalltalk
total swap: [ :n | n + 1 ].
total value.                "=> 1"
```

The interesting part is what `swap:` does under contention. It reads the
current value, applies your block, and *compare-and-swaps* the result back —
"store this, but only if nobody changed the cell since I read it." If another
actor won the race, the swap **fails, re-reads the now-current value, and runs
your block again**. No update is ever lost, and no lock is ever taken. Your
block may therefore run more than once, so it must be a pure function of its
argument — no side effects.

Here four actors hammer one shared `Atom` in parallel:

```smalltalk
"-- atom-counter.st --"
total := Atom on: 0.

Object subclass: #Meter.
Meter >> bump: anAtom
  1 to: 250 do: [ :i | anAtom swap: [ :n | n + 1 ] ].
  ^ self.

m1 := Meter new asActor.  m2 := Meter new asActor.
m3 := Meter new asActor.  m4 := Meter new asActor.

f1 := m1 bump: total.  f2 := m2 bump: total.
f3 := m3 bump: total.  f4 := m4 bump: total.
f1 wait.  f2 wait.  f3 wait.  f4 wait.

total value displayNl.
```

```bash
$ ./build/protost atom-counter.st
1000
```

Exactly `4 × 250` — not a single increment lost, on up to four workers at
once, with no lock.

If you want to drive the retry yourself — your own validation, your own
back-off — use the raw compare-and-swap, **`value:ifCurrent:`**. It installs
the new value only if the cell still holds the one you expected, and answers
`true`/`false`:

```smalltalk
[ old := total value.
  new := old + 1.
  total value: new ifCurrent: old ] whileFalse.
```

That loop *is* what `swap:` does for you. `whileFalse:` re-runs the block while
the CAS keeps failing; each retry re-reads `total value` — the *updated* value
— and rebuilds from there. This is **optimistic concurrency**: assume no
conflict, do the work, and only retry if the commit is rejected.

The same CAS is available on any object's instance variable, without
wrapping it in an `Atom`. Declare the variable **atomic**, and the object
*is* the cell (LANGUAGE.md §4.13):

```smalltalk
"-- shared-account.st --"
Object subclass: #Account atomicNames: 'balance'.

Account >> initialize
  self compareAndSet: #balance from: nil to: 0.

Account >> deposit: amount
  ^ self update: #balance with: [ :old | old + amount ].

Account >> balance
  ^ balance.

Object subclass: #Teller.
Teller >> pay: anAccount
  1 to: 250 do: [ :i | anAccount deposit: 1 ].
  ^ self.

account := Account new.
t1 := Teller new asActor.  t2 := Teller new asActor.
t3 := Teller new asActor.  t4 := Teller new asActor.

f1 := t1 pay: account.  f2 := t2 pay: account.
f3 := t3 pay: account.  f4 := t4 pay: account.
f1 wait.  f2 wait.  f3 wait.  f4 wait.

account balance displayNl.
```

```bash
$ ./build/protost shared-account.st
1000
```

- **`update: #balance with: aBlock`** is `swap:` on the variable: it reads
  it, runs the block, compare-and-swaps the result in, and re-runs the block
  from a fresh read when another thread won. It answers the value installed.
- **`compareAndSet: #balance from: old to: new`** is the raw form, as
  `value:ifCurrent:` is for an `Atom`: it answers `true` or `false`, and you
  drive the retry.
- `balance := ...` is a **compile error** for an atomic variable, so no
  method can bypass the CAS by accident. `initialize` gives the first value
  with `compareAndSet: #balance from: nil to: 0`.
- The four tellers share the account *directly*, not through an actor: an
  atomic variable stays consistent whatever thread writes it.

`setInstVar:from:to:`, the name this CAS had before 0.17.0, is deprecated
since 0.17.0 and still present in 0.18.0 as an alias of
`compareAndSet:from:to:`. It prints a deprecation warning once per process,
and its removal is planned for a later release. Constants and
write-once variables, the other two modifiers, are in
[Chapter 5](05-classes-and-methods.md), §5.9.

**The block must be pure, and that includes its handlers.** The block of
`update:with:` (and of `swap:`) may run several times, so it must not have
side effects. Above all it must not **wait**: a `wait` or `waitWithin:`
while an `update:with:` block runs signals an `Error` (`wait inside an
update:with: block: the block must be pure and may run several times`). A
wait there would park the worker, which then runs other actors' messages on
top of it (§10.8); those could update the same variable, and the block would
fail its CAS, run again and wait again, for ever. An exception handler for
something signalled inside the block runs *on top of* the block, so the
block is still running and the same rule holds there:

```smalltalk
Object subclass: #Gauge atomicNames: 'level'.
Gauge >> initialize  self compareAndSet: #level from: nil to: 0.

| gauge ready |
gauge := Gauge new.
ready := Future new resolve: 1; yourself.
[ gauge update: #level with: [ :old |
    [ 1 / 0 ] on: ZeroDivide do: [ :e | ready wait ] ] ]
  on: Error
  do: [ :e | e messageText ].   "=> 'wait inside an update:with: block: the block must be pure and may run several times'"
gauge instVarNamed: 'level'.    "=> 0  -- the update was abandoned"
```

Compute what the block needs *before* calling `update:with:`, and let the
block only build the new value from the old one.

> **Why this is safe without ABA guards.** A CAS over raw memory has the
> classic *ABA problem*: a value can change A → B → A and a naive CAS cannot
> tell. protoST's CAS compares **immutable snapshots by pointer identity** — if
> the pointer is unchanged, the value genuinely *is* the one you read, because
> it could not have been mutated in place. The hazard simply does not arise.

## 10.11 Priority bands

By default every actor lands in the scheduler's Medium queue. For
control-plane messages that must drain ahead of bulk traffic, and for
hygiene work that should yield to anything else, protoST exposes two
extra constructors:

```smalltalk
control := dispatcher asHighPriorityActor.   "drained first"
data    := sensor      asActor.              "default; medium"
telem   := log         asLowPriorityActor.   "drained last"
```

There are three lock-free ready queues — High, Medium, Low — and
workers always pick from the highest non-empty queue. So:

```smalltalk
"In low → medium → high enqueue order:"
1 to: 5 do: [:i | telem record: i].          "5 sends to Low"
1 to: 5 do: [:i | data  ingest: i].          "5 sends to Medium"
1 to: 5 do: [:i | control reset].            "5 sends to High"

(control state) wait printNl.                "High finishes first"
```

A few things to know:

- **Priority is a property of the actor**, not of an individual send. You
  pick the band when you create the actor; every message routed through
  that actor inherits the band.
- **The single-method invariant is unchanged in every band.** Priority
  only affects which actor a worker picks up next; the body of a
  message still sees a coherent state because no two messages of the
  same actor run concurrently.
- **Within an actor, mailbox order is preserved** exactly as before. The
  five `control reset` sends above process in arrival order.
- **No starvation guard.** A flood of `asHighPriorityActor` actors will
  monopolise the workers; Medium and Low will not run. Use High
  sparingly — the contract is "this is more important than everything
  else", and the scheduler trusts you.
- **No fairness among actors either.** A worker runs, in one turn, every
  message of the actor it picked, including those the actor sends itself
  meanwhile; an actor that keeps sending itself messages keeps its worker
  for as long as it does (STATUS.md D59).
- **Pre-priority code keeps working.** Actors created with the plain
  `asActor` continue to land in Medium, exactly where they used to.
  The band is stored on the actor as the `__priority__` attribute; its
  absence is read as Medium.

`asHighPriorityActor` is the right choice for: graceful-shutdown
broadcasts, configuration reloads, "drain your mailbox now" signals,
and anything that should jump the queue ahead of normal work.
`asLowPriorityActor` is the right choice for: telemetry flushes, log
rotation, GC hints, lazy compaction — work that genuinely should yield
to data-plane traffic.

## 10.12 Deadlines: `after:`, `within:` and `waitWithin:`

A `Future` that never settles makes `wait` wait for ever. Since 0.9.0 a program
can bound the wait. The deadlines are measured in milliseconds on a monotonic
clock, so they do not move when the system clock is set.

| Message | Effect |
|---------|--------|
| `Future after: ms` | a new `Future`, resolved with `nil` once `ms` milliseconds have passed |
| `aFuture within: ms` | a new `Future` that settles as `aFuture` does if that happens within `ms` milliseconds, and is otherwise rejected with a `TimeoutError` |
| `aFuture waitWithin: ms` | `(aFuture within: ms) wait`: the value, or a `TimeoutError` signalled to the caller |

`TimeoutError` is a subclass of `Error`, so `on:do:` catches it like any other
error ([Chapter 7](07-exceptions.md)), and `ms` must be a non-negative integer.

```smalltalk
"-- deadlines.st --"
| gate answer timeout |
(Future after: 20) wait printNl.
gate := Future new.
answer := [gate waitWithin: 30] on: TimeoutError do: [:e | e messageText].
answer printNl.
timeout := (Future new) within: 30.
[timeout wait] on: Error do: [:e | e class printNl].
gate resolve: 42.
(gate waitWithin: 1000) printNl.
```

```bash
$ ./build/protost deadlines.st
nil
'the Future did not settle within 30 ms'
TimeoutError
42
```

Three properties matter:

- **`within:` does not cancel anything.** The original future keeps running, and
  if it settles after the deadline, that result is ignored by the future
  `within:` answered (a future settles only once), while the original still
  settles for its own waiters and callbacks.
- **A deadline fires on a worker.** The runtime keeps the pending deadlines in
  one timer thread that never runs your code; when a deadline passes it hands the
  settling to the worker pool, so the callbacks of `thenDo:` and `catch:` run
  on a worker like any other callback. A deadline therefore needs a free
  worker: if every worker is blocked in a long I/O call, it waits for one.
- **Pending timers do not keep the program alive.** When the program ends, the
  timers still pending are dropped, and their futures never settle.

Inside an actor's method, a `waitWithin:` written at the method's top level
yields like `wait` does (§10.7): the actor gives its worker back and resumes
when the future settles or the deadline passes. A `waitWithin:` inside a block
cannot suspend the actor, and catching its `TimeoutError` with `on:do:` puts
it inside one, as in the example below: there the wait **blocks the worker**
for up to the deadline (the worker helps run other actors meanwhile, as `wait`
does in a block), so many such waits at once tie up the pool:

```smalltalk
"-- deadline-actor.st --"
Object subclass: #Waiter instanceVariableNames: ''.

Waiter >> await: aFuture
  ^ [aFuture waitWithin: 40] on: TimeoutError do: [:e | 'late'].

| gate waiter answers |
gate := Future new.
waiter := Waiter new asActor.
answers := (1 to: 3) collect: [:i | waiter await: (i = 2 ifTrue: [gate resolve: i. gate] ifFalse: [Future new])].
answers := answers collect: [:each | each wait].
answers printNl.
```

```bash
$ ./build/protost deadline-actor.st
#('late' 2 'late')
```

An actor that waits handles no other message meanwhile, so the three
`await:` calls above run one after the other; the first and the last give up after
40 ms, the second finds its future settled. Each of those waits blocked a
worker. To let the actor itself yield, keep the wait out of any block: answer
`aFuture within: 40` and let the caller handle the `TimeoutError`, or react to
it with `catch:` instead of `on:do:`. The same holds for any block-nested wait
(`waitWithin:` inside the block of an `ensure:`, for example).

## 10.13 Summary

- An **actor** is an object with private state, a one-message-at-a-time
  mailbox, and parallel scheduling. The single-message rule is the
  synchronisation — you never write locks.
- `anObject asActor` promotes any object to an actor proxy (Medium
  priority). `asHighPriorityActor` and `asLowPriorityActor` create
  actors in the High and Low scheduler bands respectively — drained
  in strict priority order, same single-method invariant in each.
- A message to a proxy returns a **`Future`** *immediately*; the actor runs the
  message later. `wait` blocks for the value (or re-signals the actor's
  exception, with its class); `thenDo:` / `catch:` register callbacks.
- **Fan out, then join**: fire many actor sends (collecting futures), then
  `wait` on the futures — that is what lets the actors' work overlap, on
  several cores when it is CPU-bound.
- Inside an actor method, `self` is the wrapped object; a self-send is ordinary
  synchronous dispatch. Cross the actor boundary only via the proxy.
- A `wait` at the top level of an actor's method (or in `doYielding:` or an
  inlined `to:do:` loop) yields cooperatively, freeing its worker — so
  thousands of mostly-waiting actors run on a small thread pool. A `wait`
  inside a block that a primitive evaluates (`do:`, `collect:`, `on:do:`,
  `ensure:`) holds its worker instead, at most 16 nested per worker (D56).
- An actor that waits handles no other message, so actors must not wait on
  each other; such a cycle signals a "deadlock" `Error`. Chain with `thenDo:`
  instead.
- An exception inside an actor rejects that message's future; the actor lives
  on.
- A wait can have a deadline: `Future after: ms` resolves with `nil` later,
  `aFuture within: ms` is rejected with a `TimeoutError` if `aFuture` does not
  settle in time, and `aFuture waitWithin: ms` waits for either. `within:`
  cancels nothing, and pending timers do not keep the program alive.
- An **`Atom`** is a shared cell updated lock-free: `swap:` runs a pure block
  in a compare-and-swap retry loop; `value:ifCurrent:` is the raw CAS for your
  own retry policy. Use it when many actors update one shared value and an
  owner actor would be a bottleneck.

---

Next: [Chapter 11 — The advanced object model](11-advanced-object-model.md)
