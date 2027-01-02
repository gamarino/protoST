# Chapter 14 — For the Smalltalk programmer

[Tutorial index](../TUTORIAL.md) · Previous: [Chapter 13](13-worked-example.md) · Next: [Chapter 15 — Input and output](15-input-and-output.md)

---

This chapter is written for one reader: someone who already knows
Smalltalk-80. The other chapters teach the language; this one
catalogues the ways protoST is **not** the dialect you know: what is added,
what is missing, what is changed, and what is currently broken. Every entry
was checked against the 0.17.5 build. The catalogue covers the items of
[`docs/STATUS.md`](../STATUS.md) a Smalltalk programmer meets and the probes
behind this chapter; it is not a proof that nothing else differs.

The headline departures are the **actor model**, **futures**, and **cooperative
yield** — protoST's reason to exist. After those come the **object-model
extensions** (`uses:`, `addBehavior:`), the **module / venv** system, and a
catalogue of smaller intentional deviations and known limitations. Where this
chapter and the live tracker disagree, [`docs/STATUS.md`](../STATUS.md) wins —
it is verified against the build with every change.

## 14.1 The big addition: actors and futures

This is the feature protoST is *for*, and it is not in any Smalltalk-80.

**Any object becomes an actor with `asActor`.** `anObject asActor` answers an
actor proxy. A message sent to the proxy is enqueued on a mailbox, processed
one-at-a-time by a worker thread, and the send returns a `Future`
*immediately* — it does not block. Different actors run in parallel on a worker
pool. The single-message-at-a-time rule serialises access to the wrapped
object's state, so you write no locks. The exception is a message about the
reference itself, which the proxy answers at once without queueing it:
identity and equality (`==`, `~~`, `=`, `~=`, `hash`, `identityHash`,
`yourself`), the nil tests (`isNil`, `notNil`, `ifNil:` and its variants),
`isActor`, and printing (`printString`, `printOn:`, `displayString`,
`printNl`, `displayNl`), which shows `a Counter (actor)` without running the
object's own `printOn:`. Every other message, `class` included, answers a
`Future`.

**`Future` is a first-class promise.** `wait` blocks for the value (re-raising
a rejection), `thenDo:` / `catch:` register callbacks, `Future new` plus
`resolve:` / `rejectWith:` gives you a manually-settled promise.

**Cooperative yield.** A `wait` on a pending future *inside an actor method*
suspends that actor cooperatively and releases its worker thread; the actor
resumes when the future settles. This is what lets thousands of interdependent
actors run on a small thread pool. (A `wait` inside a block that a primitive
evaluates — `do:`, `collect:`, `ensure:`, … — keeps the worker instead,
running other actors meanwhile; the results are the same.) A `wait` from the *main* thread (a script
top level, the REPL) instead blocks that OS thread — the main thread is a
synchronous client of the actor world.

[Chapter 10](10-actors-and-futures.md) is the full treatment. If you have used
Erlang/Elixir processes, or Akka, the model will be familiar; the protoST
twist is that the actor is a *transparent proxy over an ordinary object* — the
object need not be written as an actor, and inside an actor method `self` is
the plain wrapped object, so a self-send is ordinary synchronous dispatch.

There is no analogue of this in Smalltalk-80's `Process` / `Semaphore` world —
protoST's actors are a higher-level model layered on protoCore's GIL-free
native threads, not green threads cooperating through semaphores.

## 14.2 The object-model extensions

protoST's kernel, protoCore, is prototype-based and supports **multiple
parents**. protoST exposes that through two features that standard Smalltalk
does not have.

**`uses:` — multiple inheritance and mixins.** A class declaration may carry a
`uses:` clause naming additional parent classes:

```smalltalk
Object subclass: #Money
  instanceVariableNames: 'cents'
  uses: { Comparable. Printable }.
```

A mixin is not a distinct entity — it is an ordinary class listed in `uses:`.
Method resolution across parents is depth-first, left-to-right: primary
superclass subtree first, then each `uses:` mixin in listed order; the diamond
case resolves to the first match; `super` follows the same order.
`subclass:uses:` and `subclass:instanceVariableNames:uses:` are also ordinary
messages on any class object, so the primary superclass may be an expression.

**`addBehavior:` — runtime behaviour composition.** `aClass addBehavior:
aMixin` composes a mixin into a class *at runtime*, no recompilation.
`addParent:` is a lower-level alias. There is no `removeBehavior:`.

[Chapter 11](11-advanced-object-model.md) covers both. Two things a Smalltalker
should note. The object model *presents* as classes (`subclass:`, `>>`,
`super`) but *is* prototype-chain delegation underneath; the metaclass is
thinner than Pharo's (see §14.4). And `uses:` is not Pharo's traits. A Pharo trait is a
composition mechanism: a class composes traits with a trait expression; a
method that two composed traits both define is marked as a conflict (calling
it signals an error) until the class resolves it; and the expression can
alias a method under another name (`@`) or exclude it (`-`). protoST's `uses:` adds the listed classes as further
parents of the class: a message is looked up in them in the order given
above, the first definition found wins, and there is no conflict report,
aliasing or exclusion.

## 14.3 Modules and virtual environments

Standard Smalltalk lives in an *image* — a persistent world of objects you grow
and snapshot. protoST has **no image**. It is strictly file-based:

- A `.st` **file is a module**. Loading it runs its top-level forms; the module
  object exposes the classes the file declares (except names that begin with
  `_`). Top-level variables of the module are not exposed.
- **`Import from: 'name'`** loads a module (cached) and answers it; you read
  its classes with unary sends (`m Counter`).
- A Python-style **venv** (`protost venv create` / `activate` / `info`)
  isolates a project's modules.

[Chapter 9](09-standard-library.md) and [Chapter 12](12-tooling.md) cover
these. The consequence for a Smalltalker: there is no `ChangeSet`, no
`fileOut`, no world snapshot, no live-image workflow. You edit `.st` files in a
text editor and run them — the model is "a language with source files", like
Python or a compiled language, not "a living image". The file-out *syntax*
(`ClassName >> selector`) is familiar; the *persistence model* is not.

## 14.4 Deviations from Smalltalk-80

Every entry below was checked against the 0.17.5 build. Each says what differs,
why, and what to write instead. The ids (`D2`, `D33`, …) are those of
[`docs/STATUS.md`](../STATUS.md), the live tracker.

### Programs are files, not an image

protoST runs plain `.st` files (§14.3). There is no image, no browser, no
`ChangeSet`, no `become:` and no persistence of the object world between runs.
Classes are declared with `Superclass subclass: #Name instanceVariableNames:
'…' classVariableNames: '…'` and methods with `Name >> selector` followed by
the body (`Name class >> selector` for the class side).

### Layout ends a method body — D33

Without chunk separators, the layout is the separator. Outside parentheses,
brackets and braces, the body of a method ends, whether or not the last
statement has a period, at the first of:

- a blank line;
- the next method declaration (`Name >>`, `Name class >>`);
- an unindented line (a token at column 1) after the body's first statement.

So indent method bodies (as a browser would), write them without blank lines
between statements, and start top-level statements at column 1. The details:

- These rules apply where a statement is complete. A statement that still
  needs its next part (after a binary operator, a keyword, `:=` or `^`)
  continues across blank lines and unindented lines, as in Pharo:
  `^ 3 +`, a blank line, then `4` answers 7. A statement that is already
  complete is *not* continued: `^ 3`, a blank line, then an indented
  `+ 4` or `factorial`, is a compile error rather than `^ 3 + 4`. So is an
  indented statement after a blank line; the message says the blank line
  ended the method.
- Inside parentheses, brackets and braces, blank lines and indentation do
  not matter: a block may contain blank lines and its `]` may be at
  column 1.
- Statements indented under a `^` stay in the method, as unreachable code
  (as in Pharo); an unindented `^` right after a method body is a compile
  error.
- A whole method may be written on one line, followed by top-level code:
  `C >> m ^ 1. C new m.` defines `m` and answers 1.

### A script is its top-level forms — D12

A script has no entry point: its top-level forms run in order, and it shows
only what it prints (`printNl`, `displayNl`, `Transcript`).
`protost --print-last file.st` also prints the value of the last statement
(its `displayString`) after the program, the way a workspace's *print it*
would; `-e` and the REPL always show the value of what they evaluate.
Top-level `| a b |` temporaries are accepted, as in a workspace.

### Strings are immutable — D34

`'abc' copy at: 1 put: $x` signals `ModificationForbidden`. A protoST String
is a protoCore `ProtoString` itself: a rope, a value with no in-place update
(protoCore's `setAt` on it answers a new string). An `Array` or an
`OrderedCollection` is different: it is a mutable object that holds an
immutable structure, so `at:put:` and `add:` change it by installing a new
structure. A String has no such holder, so `at:put:` has nothing to change.
Build strings with `WriteStream on: String new` (or `String new
writeStream`), `,`, `copyReplaceAll:with:`, `copyReplacing:with:` or
`String new: 5 withAll: $x`.

### Short symbols are strings — D35

A Symbol of 6 bytes or fewer is represented exactly like the equal String,
so nothing can tell the two apart: `#foo == 'foo'` is `true`, `#foo class`
is `String`, `#foo isSymbol` and `#foo isKindOf: Symbol` are `false`, and
`#at: printString` is `'at:'`. Symbols of 7 bytes or more are distinct
objects of class `Symbol` (`#foobarbaz isSymbol` is `true`).

Equality also differs from Pharo. In Pharo `Symbol>>=` is identity, so
`#foo = 'foo'` is `false` while `'foo' = #foo` is `true`. protoST answers
`true` both ways, for short and long symbols alike. Hashing and dictionary
keys follow protoST's `=`.

### Bytes, binary files and deadlines — D41 to D48

Since 0.9.0 binary data is a `ByteArray` (`#[1 2 255]`), and it is not Pharo's:
it is **immutable** (`at:put:` signals `ModificationForbidden`, as for a
String, D34), it is a direct subclass of `Object` rather than of
`ArrayedCollection`, `collect:` answers an `Array`, and there is **no
`asString`**: Pharo's would decode as Latin-1, so you write `utf8Decoded` and
`utf8Encoded` and say which encoding you mean. `WriteStream on: ByteArray new`
builds a new array on every `contents` instead of writing into the one you
pass, and its `nextPutAll:` takes a `ByteArray` only (`ByteArray withAll:
#(1 2 3)` converts an Array; D41, D42). The selectors for numbers in bytes keep Pharo's names where
Pharo has them (`unsignedShortAt:bigEndian:`) and refuse a value that does not
fit instead of truncating it (D43). Digests (`crc32`, `sha256`, `blake2b:`) and
`base64Encoded` are one-shot and take their names from Python (D44).

`BinaryFile` is not Pharo's `File`: it has **no position**, every read and
write names its offset, and nothing closes it but you (D46). `MessagePack`
encodes a Symbol as a str, so `#foo` comes back as `'foo'` (D47). `Future
within:` and `waitWithin:` are protoST's own (D48). Chapter 15 (§15.11) and
chapter 10 (§10.12) show them at work.

### Decimals — D49

The `decimal` module's `Decimal` is not Pharo's `ScaledDecimal`: there is no
`1.20s2` literal and no scale, and it has **no arithmetic**. It is Python's
decimal value (sign, coefficient, exponent, Infinity and NaN), made to store
and compare a decimal exactly: `fromString:`, `printString`, `asExactFraction`
and exact comparison with any number (chapter 9, §9.8; LANGUAGE.md §12.13). For
arithmetic, take `asExactFraction` and compute with the `Fraction`.

### Calendar values — D50

The `calendar` module's `CalendarDate`, `TimeOfDay`, `DateTime`, `TimeSpan`,
`ZoneOffset` and `ZoneName` are not Pharo's `Date`, `DateAndTime`, `Timespan`
and `TimeZone`; they are Python's `datetime` values, counting microseconds,
and the kernel's `Date`, `Time` and `Duration` keep their meaning beside them.
There is no IANA database: a `ZoneName` keeps its key, and a wall clock in it
signals `TimeZoneUnavailable` (chapter 9, §9.9; LANGUAGE.md §12.14).

### A few names and printed forms — D36

`aClass name` answers a String. Large integers have one class, `LargeInteger`
(Pharo splits it by sign). `Date today printString` is ISO 8601
(`2026-09-29`). `[…] timeToRun` answers a `Duration`, which protoST prints
as days, hours, minutes and seconds with milliseconds: `(Duration
milliseconds: 1500) printString` is `'0:00:00:01.500'`.

### The metaclass is thin — D52

`3 class class` is `SmallInteger class` and class-side methods, class
variables and class-instance variables (`Foo class instanceVariableNames:
'default'`) all work. `Behavior`, `Class` and `Metaclass` exist as named
classes: `Foo class class == Metaclass`, `Class superclass == Behavior`, and
the class protocol (`instVarNames`, `selectors`, `canUnderstand:`,
`subclasses`, …, §14.6) is defined on `Behavior`. What is missing is
`ClassDescription` and method objects (`lookupSelector:` answers the class
that holds the method, not a CompiledMethod), so the hierarchy is thinner
than Pharo's. As in Pharo, a send to a class looks up its metaclass chain
only, so a class never answers its own instance-side methods (D52).

### Classes and syntax not present

These Smalltalk-80 / Pharo names are not defined in 0.17.5 (a reference to
one is an `undefined global` error), and these syntax forms are not
accepted:

- **Processes:** `Process`, `Processor`, `Semaphore`, `Mutex`,
  `SharedQueue`, `Delay`, and `[ … ] fork` (`doesNotUnderstand: fork`).
  Concurrency is actors and futures (§14.1).
- **Collections:** `IdentityDictionary` and `IdentitySet`. `ByteArray` and its
  literal `#[1 2 3]` exist since 0.9.0 (see "Bytes, binary files and deadlines" above).
- **Numbers:** `ScaledDecimal` and its literal `1.5s2` (read as `1.5 s2`, a
  `doesNotUnderstand:`).
- **Abstract classes:** `Magnitude`, `ArrayedCollection`, `Stream`,
  `PositionableStream`, `ReadWriteStream`. `ReadStream` and `WriteStream`
  exist and are subclasses of `Object`; `3 class superclass superclass` is
  `Number`.
- **`ClassDescription`:** not defined. `Behavior`, `Class` and `Metaclass`
  are classes you can name (see "The metaclass is thin" above).
- **Booleans:** `True` and `False`; `true class` and `false class` are both
  `Boolean`.

### `thisContext` is reserved — D17

It is reserved: using it is a compile error. Use the error traces
(`at Class>>selector (file:line)`) and the debugger ([Chapter 12](12-tooling.md)).

### An actor that waits is not re-entrant — D37

While an actor's method is parked on `wait`, that actor processes no other
message, so two actors that `wait` on each other could never proceed; the
`wait` that would close such a cycle signals an `Error` ("deadlock: …")
instead of hanging. This is the price
of the guarantee that makes actors simple: one message at a time, so an
actor's state is plain instance variables with no locks. Inside actors, chain
with `thenDo:` / `catch:` or `Future whenAll:` / `whenAny:` rather than waiting
on an actor that may call back. ([Chapter 10](10-actors-and-futures.md).)

### Recursion depth is bounded — D38

A method recursion stops at about 19,000 activations, and a recursion that
goes through native iteration (`do:`, `collect:`, …) at about 1,000 levels,
with a catchable `Error` ("stack depth exceeded"); `ensure:` blocks still run.
A handler block nests an engine as well: a handler that can no longer start
at the limit receives that `Error` after the stack has unwound to its `on:do:`.

### Smaller differences — D39

- `String` is not a subclass of `Collection` (`'ab' isKindOf: Collection` is
  false); the collection protocol it answers is defined on `String` itself,
  so a method added to `Collection` does not reach strings.
- Symbols dispatch to `String`: a method added to `Symbol` is never found;
  define it on `String`. Such a method cannot tell a symbol of 6 bytes or
  fewer from the equal string (`isSymbol` is `false` for it, D35); only
  longer symbols answer `isSymbol` with `true`.
- `collect:` / `select:` on a user subclass of `OrderedCollection` answer an
  `OrderedCollection`, not the subclass.
- The deadlock check follows the futures actors answer; a cycle that goes
  through a `Future new` resolved by hand is not detected.

### Scoped values are not `DynamicVariable` — D73

`ScopedValue` keeps `DynamicVariable`'s `value` and `value:during:`, but a
scoped value is an instance with a default given at creation
(`ScopedValue default: false`), not a class with a `default` method, and a
handler block sees the bindings of its `on:do:`, not those of the signal
point. Nothing is inherited by an actor message or a Future callback
(LANGUAGE.md §8.8, §7.6a of this tutorial).

### Explicit state — D60 to D64, D72

protoST's own addition (0.17.0): `constantNames:`, `writeOnceNames:` and
`atomicNames:` declare instance variables the runtime keeps constant, written
once, or changed only by compare-and-swap (D60; [Chapter 5](05-classes-and-methods.md)
§5.9, LANGUAGE.md §4.13). Pharo has none of them. What a Smalltalker meets:

- A constant is assigned only in `initialize` (elsewhere it is a compile
  error) and must be set when construction ends, or `new` signals
  `the constant 'owner' of an Account is not set at the end of construction (new)`.
  A class with constants answers a generated constructor over them
  (`Account number: 7 owner: 'ana'`).
- Reading a constant before it is set signals `UnsetConstantError`, not nil;
  `instVarIsSet: #name` asks without reading (D62).
- A `wait` inside an `update:with:` block signals an `Error`: the block must
  be pure (D61).
- `setInstVar:from:to:`, the pre-0.17.0 name of `compareAndSet:from:to:`,
  deprecated since 0.17.0, is removed in 0.20.0: a send is
  `MessageNotUnderstood` (D63, closed).
- A kernel or library constructor other than `new` (`SortedCollection
  sortBlock:`, `WriteStream on:`, `Random seed:`, …) does not send
  `initialize`, as in Pharo; so a subclass with constants built through one
  of them fails the end-of-construction check (`… not set at the end of
  construction (sortBlock:)`). Write a class-side constructor that goes
  through the generated one:
  `Ranking class >> sortBlock: b title: t  ^ (self title: t) setSortBlock: b`
  (D72).
- `Point` is a value class *(0.20.2, D84)*: Pharo's `setX:y:` is gone. Make
  a new point instead, `3 @ 4` or `p withX: 7`; a point with more fields is
  a value subclass, `Point valueSubclass: #Pin instanceVariableNames:
  'label'`, built with `Pin x: 1 y: 2 label: 'home'`. A `Fraction` is born
  immutable too, and `setNumerator:denominator:` is gone; a `Date`'s weekday
  is derived from the date.

### Explicit state II: values — D74 to D78

protoST 0.20.0 adds objects that never change, and makes a few kernel
objects values that Pharo keeps mutable
([Chapter 11](11-advanced-object-model.md) §11.5,
[Chapter 8](08-collections.md) §8.10, LANGUAGE.md §4.14 and §9.11):

- `Object valueSubclass: #Bounds instanceVariableNames: 'low high'`
  declares a **value class** (D74): instances come only from the generated
  constructor `Bounds low:high:`, `initialize` runs *before* birth on the
  fields as temporaries (no `self`), updates are `withLow:` and `withAll:`,
  and every write signals `ModificationForbidden`. There is no
  `beReadOnlyObject`-style freeze.
- `ValueSequence`, `ValueMap` and `ValueSet` (D75) are immutable
  collections with `with:` / `withAt:put:` updates; their mutators are
  refused. They are protoST's own classes, not Pharo's.
- **Literal arrays are read-only** (D76), as in Pharo and unlike the Blue
  Book: `#(1 2 3) at: 1 put: 9` signals `ModificationForbidden`; use `copy`.
- **An `Association` is a value** (D77): `->` and every kernel
  `Association` refuse `key:`, `value:` and `key:value:`; use `withKey:`,
  `withValue:` or a new `->`. protoST's `Dictionary` never held its
  associations, so this changes no dictionary.
- `#{ e1. e2 }` (D78) is a brace that answers a `ValueSequence`. It is not
  GNU Smalltalk's `#{Name}` binding literal, which protoST does not have.

### Conditionals on a non-Boolean — D53

`3 ifTrue: [1] ifFalse: [2]` sends `ifTrue:ifFalse:` to `3` for real and gets
`doesNotUnderstand:` (Pharo 9's behaviour), while a non-Boolean loop condition
(`[3] whileTrue: []`) signals `NonBooleanReceiver` (Pharo 10's).

### Float literals — D51

A float literal is the correctly rounded `Float`, subnormals included
(`5e-324` is a literal, `1e-400` is `0.0`); only a literal that overflows
(`1.0e309`) is a compile error.

### Scheduling and nested waits — D56, D59

A worker runs, in one turn, every message of the actor it picked, including
those the actor sends itself meanwhile, so an actor that keeps sending itself
messages keeps its worker (D59). A `wait` nested in a block that a primitive
evaluates holds its worker; past 16 such waits on a worker the pool grows, up
to 256 workers. Beyond that, the runtime signals `deadlock: too many nested
waits` only when it can prove nothing can end a wait; otherwise the program
waits for ever (D56; [Chapter 10](10-actors-and-futures.md) §10.8).

### Narrower items — D57, D58, D64, D67 to D70

A plain instance variable that is unset reads a same-named class-instance
variable (D67); kernel error classes other than `UnsetConstantError` can be
rebound with `Smalltalk at:put:` (D64); the remaining items (D57, D58,
D68 to D70) concern multi-threaded publication in late-installed methods,
platform `pow` rounding, stale generated constructors and the debugger. See
[`docs/STATUS.md`](../STATUS.md) for each.

### Arity limits

A keyword message may have any number of parts. Blocks are called with `value`
… `value:value:value:value:` or, for any arity, `valueWithArguments:`.

### One `STRuntime` at a time per process — D2

Only one protoST runtime may be alive at a time in a process; runtimes
constructed one after another are supported since 0.10.0. The `protost` CLI
always constructs exactly one, so this matters only when you embed protoST.

### `addBehavior:` affects future instances only — D21

`aClass addBehavior: aMixin` rebuilds the class with the mixin as a further
parent and rebinds the class name to the rebuilt class, so the name and the
instances created after the call see the mixin. Instances that existed before
the call keep the old class entirely (protoCore fixes an object's parent
chain at construction): they do not get the mixin's methods, they do not see
methods installed or redefined with `>>` after the call, and they are not
`isKindOf:` the rebuilt class, although they still print its name. Before an
`addBehavior:`, methods installed with `>>` do reach existing instances.
Call `addBehavior:` during setup, before creating instances.
([Chapter 11](11-advanced-object-model.md).)

### Known open bugs — D65, D66

These are bugs, not deviations: [`docs/STATUS.md`](../STATUS.md) lists
them under *Open bugs*: behaviour protoST does not intend.

- `superclass` answers the first named parent, which is a mixin after `uses:`
  or `addBehavior:`: `Object subclass: #K uses: {Mx}`, then `K superclass` is
  `Mx`. Method lookup is not affected (D65).
- `Both class allInstVarNames`, for a class using two mixins that each declare
  a class-instance variable, lists only the first mixin's (D66).

## 14.5 What was different before 0.4.0 and no longer is

If you read older protoST material, these are now as in Pharo:

- `new` sends `initialize`; `basicNew` is the raw allocator. Built-in
  collection classes do the same for your subclasses (`OrderedCollection
  subclass: #Stack`, then `Stack new` is a `Stack`).
- `Transcript` exists (`show:`, `cr`, `print:`, `display:`, `tab`, `space`,
  `showCr:`, `<<`) and keeps order with `printNl`.
- `Character` exists (`$a`, `Character value: 65`, `isVowel`, `asUppercase`,
  `asInteger`); `String at:` answers a Character.
- `/` between integers is exact: `3 / 4` is the Fraction `(3/4)`; `//`, `\\`,
  `quo:`, `rem:` follow Smalltalk-80 (floor and truncation). Fractions take
  part in every arithmetic and comparison, and `ZeroDivide` (an
  `ArithmeticError`) is resumable.
- Class variables may be assigned from instance methods, and class-instance
  variables exist.
- `doesNotUnderstand:` can be overridden (it receives a `Message`), and
  `perform:`, `respondsTo:`, `isKindOf:` work.
- Every block activation has its own variables: blocks created in a loop
  capture that iteration's value, and a block parameter named like an outer
  variable is a distinct variable.
- Errors carry their class: `SubscriptOutOfBounds`, `KeyNotFound`,
  `NotFound`, `ZeroDivide`, `MessageNotUnderstood`; an error inside an actor
  keeps its class when a `wait` re-signals it; an uncaught error prints its
  class, text and a trace.
- The compiler reports, as Pharo does: an undeclared variable in a method,
  assignment to an argument or to `self`, a duplicated or redeclared instance
  variable.
- `outer` is Pharo's `outer` (since 0.10.0; until then it behaved as `pass`,
  D7): when the enclosing handler resumes, `outer` answers the resumption
  value inside the inner handler, which continues. `pass` runs the enclosing
  handler on top of the inner one, as in Pharo, so the inner handler's
  `ensure:` blocks run after it.

  ```smalltalk
  [[Warning signal: 'w'. 'body']
      on: Warning do: [:e | e outer printNl. 'inner continued']]
    on: Warning do: [:e | e resume: 5]     "=> 'inner continued'"
  ```

  prints `5` and answers `'inner continued'`.

## 14.6 Protocol you can rely on

Beyond the kernel classes you know, protoST answers the everyday protocol a
Smalltalk programmer reaches for:

- **Numbers:** exact Fractions, LargeIntegers, `printString:` / `printStringRadix:`,
  radix literals (`16rFF`), `gcd:`, `lcm:`, `factorial`, `sqrt`, `raisedTo:`,
  `**`, `roundTo:`, `bitAnd:` / `bitOr:` / `bitXor:` / `bitShift:`, `min:` /
  `max:` / `between:and:` across the tower.
- **Collections:** `with:`… / `withAll:` / `new:` constructors, `collect:`,
  `select:`, `reject:`, `detect:ifNone:`, `inject:into:`, `do:separatedBy:`,
  `allSatisfy:` / `anySatisfy:`, `groupedBy:`, `detectMax:`, `sum` / `sum:`,
  `asSortedCollection:`, `sort:`, `SortedCollection`, `Bag`, `Set`,
  `Dictionary` (`at:ifAbsent:`, `at:ifPresent:`, `at:ifAbsentPut:`,
  `keysAndValuesDo:`, `collect:` / `select:` answering Dictionaries),
  `Interval` (`1 to: 10 by: 2`), `Association`. A `Collection` subclass that
  defines only `do:` gets the enumeration protocol (`inject:into:`,
  `detect:`, `anySatisfy:`, `detectMax:`, `sum`, `includes:`, `size`,
  `asArray`, `asSortedCollection:`); its `collect:`, `select:` and `reject:`
  answer an `Array`. `groupedBy:` builds its groups with the receiver's
  species, so it also needs `add:`.
- **Strings and streams:** `,`, `copyFrom:to:`, `indexOf:`, `occurrencesOf:`,
  `substrings:`, `lines`, `trimBoth`, `asUppercase`, `format:`, `beginsWith:`,
  `includesSubstring:`, `asNumber`, `asSymbol`; `ReadStream` (`next`, `peek`,
  `upTo:`, `skipSeparators`, …), `WriteStream`, `String streamContents:`.
- **Exceptions:** `on:do:`, `ensure:`, `ifCurtailed:`, `signal:`, `retry`,
  `retryUsing:`, `resume:`, `return:`, `pass`, `ExceptionSet` (`Error ,
  ZeroDivide`), user `Error` subclasses.
- **Reflection:** `class`, `superclass`, `respondsTo:`, `perform:`…,
  `instVarNames`, `instVarNamed:`, `instVarAt:`, `canUnderstand:`,
  `selectors`, `subclasses`, `comment:`, `deepCopy`, `inspect`.
- **System:** `Smalltalk at:` / `at:put:` / `version` / `allClasses`, `Time
  now`, `Date today`, `Time millisecondsToRun:`, `timeToRun`, `Random` (`next`,
  `nextInt:`, `seed:`), `halt` (stops under `protost -d`, reported otherwise).
- **Input and output (0.5.0):** Pharo's names for files and the command
  line — `'data.txt' asFileReference contents`, `writeStreamDo:`, `/`,
  `children`, `Stdio stdin nextLine`, `Smalltalk arguments` — and
  `OSProcess run:arguments:` for other programs (its own small protocol, not
  Pharo's OSProcess or OSSubprocess packages). Sockets and HTTP are the `net`
  and `http` modules. See [Chapter 15](15-input-and-output.md).

## 14.7 Guard clauses and the trailing `^`

The *guard-clause* style — an early `^` inside an `ifTrue:` block, followed by
the method's main body — works as written:

```smalltalk
"guard-clause style — works"
Account >> withdraw: amount
  amount > balance ifTrue: [ ^ self error: 'insufficient funds' ].
  balance := balance - amount.
  ^ balance.
```

> A guard-clause `^` returning a bare instance variable used to be mis-compiled
> (the variable was wrongly boxed into a closure). That was tracker item D22,
> closed — the guard-clause form is now reliable. See `docs/STATUS.md`.

The **expression form** — compute the whole result and `^` it once — is equally
valid and many Smalltalkers prefer it stylistically:

```smalltalk
"expression form — also valid"
Account >> withdraw: amount
  ^ (amount > balance)
      ifTrue:  [ InsufficientFunds signal: 'insufficient funds' ]
      ifFalse: [ balance := balance - amount. balance ].
```

A `^` does not end the method body by itself (see "Where a method body ends"
in [Chapter 5](05-classes-and-methods.md) §5.3 and D33 in §14.4). Statements
indented under a top-level `^` stay in the method as unreachable code, as in
Pharo; the body ends at the next blank line, method declaration or unindented
line.

## 14.8 What is unchanged — the Smalltalk you keep

Lest this chapter read as a list of losses: the *core* of Smalltalk-80 is
intact and faithful. You keep, unchanged:

- The syntax — unary / binary / keyword messages, the three-level precedence,
  cascades `;`, `.` statement terminators, the file-out `>>` method form.
- "Everything is an object, everything is a message" — no operators that are
  not messages, no control-flow keywords.
- Blocks as first-class closures, with capture by reference.
- **Non-local return** — `^` from inside a block returns from the home method,
  from any nesting depth. Standard semantics.
- The exception protocol — `signal` / `on:do:` / `ensure:` / `ifCurtailed:`,
  and the handler actions `return:` / `retry` / `resume:` / `pass`.
- The collection protocol and its uniform iteration messages — `do:`,
  `collect:`, `select:`, `reject:`, `detect:`, `inject:into:`, and the rest
  (the class hierarchy behind it differs: see "Classes and syntax not
  present" in §14.4).
- `super` and instance variables.

If you skim Chapters 2–9 you will recognise nearly everything. The genuinely
new material is Chapters 10 (actors/futures) and 11 (`uses:` / `addBehavior:`),
plus the deviations catalogued above. protoST's stated design stance is "as
close and as compliant as reasonable to Smalltalk-80, but standard conformance
is not the goal" — the goal is a coherent language that shows off the protoCore
kernel. This chapter is the precise measure of that "reasonable".

## 14.9 Call-form sends — a protoCore-shaped extension

protoST adds a *call-form* message syntax that has no equivalent in
Smalltalk-80:

```smalltalk
Counter >> incr(by, factor = 1)   "declaration"
    value := value + (by * factor).
    ^ value.

c incr(2, factor = 3)              "call site"
```

It binds at unary precedence and accepts a comma-separated list of
positional arguments followed by named arguments of the form `name =
value`. Named parameters in declarations carry default expressions
evaluated lazily at call time in the method's own scope.

This shape exists because protoST shares the protoCore runtime kernel
with protoPython, protoJS, and other protoCore-hosted languages. Those
runtimes name methods with plain identifiers and pass positional + named
arguments. The call-form syntax is meant to let protoST call such methods
without selector-mangling at the bridge layer. It calls protoST methods and
protoCore methods exported by a module (verified with a C++ module, not yet
with another runtime; [`INTEROP.md`](../INTEROP.md) §0, §3.5).

Call-form methods and keyword-form methods are **distinct attributes**: a
class may host both `>> bar(x)` and `>> bar: x` without conflict. The
call-form method registers on the class under the bare name. Side-effect
order: positional args evaluate in source order; **named args evaluate
in alphabetical-key order** — explicitly different from Python, which
guarantees left-to-right. Use explicit temps where it matters.

A class cannot host *both* a unary `>> bar` and a call `>> bar(...)`
since they share the bare-name attribute key. Pick one form per name.

As of 0.17.5, actor receivers reject call-form sends — the async message
envelope does not yet decode the positional + named shape (the error says
`call-form send to an actor is not supported in v1`). Keyword sends remain
the way to message an actor. `super name(...)` is a compile error: a
call-form send cannot have `super` as its receiver (D40).

For full grammar, see `LANGUAGE.md` §3.5.1 and §3.3.

## 14.10 Summary

- **Added, not in Smalltalk-80:** the actor model (`asActor`), futures
  (`wait` / `thenDo:`), cooperative yield; `uses:` multiple inheritance /
  mixins; `addBehavior:` runtime composition; file-based modules and venvs;
  constant / write-once / atomic instance variables;
  **call-form sends** (`recv name(p, k = v)`) and call-form method
  declarations (`Class >> name(p, k = default)`).
- **Intentional deviations (§14.4):** programs are files, not an image; a
  blank line ends a method body (D33); a script is its top-level forms, run
  in order (D12); strings are immutable (D34); short symbols are represented
  as strings (D35); a few printed forms differ (D36); a `ByteArray` is
  immutable and has no `asString`, a `BinaryFile` has no position (D41-D48); `Decimal` has no arithmetic (D49); calendar values are Python's, with no tz database (D50); a thin metaclass; an
  actor that waits is not re-entrant (D37); bounded recursion depth (D38); one
  runtime alive at a time per process (D2); `addBehavior:` affects future
  instances only (D21); non-Boolean conditionals (D53); float literals (D51);
  whole-mailbox turns and the nested-wait limit (D56, D59).
- **Explicit state (D60-D64, D72):** constant, write-once and atomic instance
  variables; constructors other than `new` do not send `initialize`.
- **Explicit state II (D74-D78):** value classes with a pre-birth
  `initialize`; the value collections `ValueSequence`, `ValueMap`,
  `ValueSet`; read-only literal arrays; `Association`s as values; the
  `#{ … }` value literal.
- **Open bugs:** `superclass` answers a mixin after `uses:` (D65); a
  metaclass's `allInstVarNames` can miss a second mixin's variables (D66).
- **Not implemented:** `thisContext` is reserved (D17); the classes and
  syntax listed in "Classes and syntax not present" (§14.4).
- **As in Pharo since 0.4.0 (§14.5):** `new` sends `initialize`; `Transcript`;
  `Character`; exact `Fraction` division with floored `//` and `\\`; class
  variables and class-instance variables; `doesNotUnderstand:` overrides;
  per-activation block variables; exceptions that keep their class; top-level
  `| temps |`; and, since 0.10.0, `outer`.
- **Unchanged:** the syntax, the message model, blocks and closures, non-local
  return, the exception protocol, the collection protocol, `super`.
- `docs/STATUS.md` is the live, build-verified tracker — consult it when in
  doubt.

---

Next: [Chapter 15 — Input and output](15-input-and-output.md) · [Tutorial index](../TUTORIAL.md)
