# Chapter 11 — The advanced object model

[Tutorial index](../TUTORIAL.md) · Previous: [Chapter 10](10-actors-and-futures.md) · Next: [Chapter 12 — Tooling](12-tooling.md)

---

[Chapter 5](05-classes-and-methods.md) taught the object model as classic
single-inheritance OO, and noted in passing that protoST is *prototype-based*
underneath. This chapter cashes in that remark. The prototype kernel makes two
things possible that a rigid class system cannot: a class with **several
parents** (multiple inheritance and mixins, via `uses:`), and a class whose
behaviour is **assembled at runtime** (via `addBehavior:`). Both are protoST
extensions — not standard Smalltalk-80. The chapter ends with a third
extension that changes how you write shared state: **values**, objects that
never change, and the one pattern that keeps a changing world consistent
with them (§11.5).

## 11.1 Why a prototype kernel matters here

Recall the kernel model: a "class" is an object acting as a *prototype*, an
"instance" is a *child* that delegates messages it does not define up to its
parent, and "inheritance" is following that parent chain. Single inheritance is
just the special case where each prototype has *one* parent.

But protoCore — the kernel — does not restrict a prototype to one parent. A
prototype can have several. protoST exposes that capability through two
language features. Neither is bolted onto a class system after the fact; both
are the multi-parent kernel showing through.

## 11.2 Multiple inheritance and mixins: `uses:`

A class can be declared with **more than one parent**. The primary superclass
is named the usual way (after `subclass:`); additional parents go in a `uses:`
clause, as a collection of class objects:

```smalltalk
Object subclass: #Money
  instanceVariableNames: 'cents'
  uses: { Comparable. Printable }.
```

`Money`'s primary superclass is `Object`; its *additional* parents are
`Comparable` and `Printable`. A `Money` instance understands every message
defined by `Object`, by `Comparable`, by `Printable`, and by `Money` itself.

> **Known bug.** Reflection does not yet agree: `Money superclass` answers the
> first named parent, here `Comparable`, not `Object` (open bug D65 in
> [`docs/STATUS.md`](../STATUS.md)). Method lookup is not affected.

A **mixin** is not a special kind of entity. It is just a class — usually one
that defines behaviour but is never instantiated on its own. "Mixing in" means
listing that class in a `uses:` clause. `Comparable` below is a mixin: a bundle
of comparison methods that any class with a `compareTo:` can absorb.

```smalltalk
"-- mixin.st --"
Object subclass: #Comparable
  instanceVariableNames: ''.

Comparable >> > other
  ^ (self compareTo: other) > 0.

Comparable >> < other
  ^ (self compareTo: other) < 0.

Object subclass: #Money
  instanceVariableNames: 'cents'
  uses: { Comparable }.

Money >> setCents: c
  cents := c.
  ^ self.

Money >> cents
  ^ cents.

Money >> compareTo: other
  ^ cents - other cents.

a := Money new setCents: 500.
b := Money new setCents: 300.
((a > b) printString , ' and ' , (a < b) printString) displayNl.
```

```bash
$ ./build/protost mixin.st
true and false
```

`Money` defines only `compareTo:`. It *inherits* `>` and `<` from the
`Comparable` mixin — and those inherited methods call back into `Money`'s
`compareTo:`. `a > b` answers `true` (500 cents exceeds 300); `a < b` answers
`false`.

> **In Python** this is multiple inheritance: `class Money(Comparable):` — or,
> for true mixin style, `class Money(Comparable, Printable):`. **In
> JavaScript** there is no multiple inheritance; mixins are faked by copying
> methods onto a prototype with `Object.assign`. **In protoST** `uses:` is real
> multiple inheritance through the kernel's multi-parent prototype chain — and
> a mixin is, refreshingly, just a class. There is no separate `mixin` keyword
> to learn, no `Object.assign` ritual: you write an ordinary class and list it
> in `uses:`.

### Resolution order

When a message could be found on more than one parent, protoST resolves it
**depth-first, left-to-right**: the primary superclass subtree first, then each
`uses:` mixin subtree in the order listed. The *diamond* case — a selector
reachable through two parents that share an ancestor — resolves to the **first**
in that order, and a shared ancestor is visited once. `super` from a method of a
multiply-inheriting class searches the same order, starting after the method's
defining class.

You will rarely need to think about this; the rule is simply "the order you
wrote them". But it is deterministic, which is what you want.

### Mixin instance variables

A mixin may declare its own instance variables, and they combine with the using
class's own: a method of the using class names them directly, and they are
the same slots the mixin's methods use.

A `Doc` that `uses: { Tagged }`, where `Tagged` declares a `tag` variable,
may write a bare `tag` in `Doc >> describe`. Exposing mixin state through
accessors is still good discipline when several classes share the mixin.

```smalltalk
"-- mixin-ivar.st --"
Object subclass: #Tagged
  instanceVariableNames: 'tag'.

Tagged >> tag
  ^ tag.

Tagged >> setTag: t
  tag := t.
  ^ self.

Object subclass: #Doc
  instanceVariableNames: 'title'
  uses: { Tagged }.

Doc >> setTitle: t
  title := t.
  ^ self.

Doc >> describe
  ^ title , ' [' , self tag , ']'.

d := (Doc new setTitle: 'Q3 Report') setTag: 'urgent'.
d describe displayNl.
```

```bash
$ ./build/protost mixin-ivar.st
Q3 Report [urgent]
```

`Doc>>describe` reads its *own* variable `title` directly, but reaches the
mixin's `tag` through the accessor `self tag`.

## 11.3 Runtime composition: `addBehavior:`

`uses:` bakes a class's parents in *at definition time*. protoST goes one step
further: you can compose a behaviour into a class **after it is defined**, while
the program runs, with no recompilation. The message is `addBehavior:`:

```smalltalk
"-- add-behavior.st --"
Object subclass: #Service
  instanceVariableNames: ''.

Service >> name
  ^ 'payment-service'.

Object subclass: #Logging
  instanceVariableNames: ''.

Logging >> log: aMessage
  ^ '[LOG] ' , aMessage.

"Compose the Logging behaviour into Service — at runtime."
Service addBehavior: Logging.

s := Service new.
(s name , ' / ' , (s log: 'started')) displayNl.
```

```bash
$ ./build/protost add-behavior.st
payment-service / [LOG] started
```

`Service` was declared with no mention of `Logging`. The statement `Service
addBehavior: Logging` adds `Logging` as a further parent of `Service`, at
runtime. After it, a `Service` understands `log:` — a method it never declared
and was never compiled against.

`addBehavior:` composes freely with `uses:` (a class defined with mixins can be
given still more behaviour later) and may be called more than once. The added
behaviour is searched *after* the class's existing superclass and `uses:`
subtrees, consistent with the §11.2 resolution order. (`addParent:` is a
lower-level alias — the same operation named after the prototype mechanism.)

> **In Python** this is *monkey-patching* — assigning a method onto a class
> after the fact — and it is generally frowned upon as fragile. **In
> JavaScript** it is mutating a prototype. **In protoST** it is a *first-class,
> documented* operation: `addBehavior:` is a supported message, not a hack. It
> reflects the kernel's nature — a prototype's parent set is genuinely mutable
> — and it is the most direct demonstration of what protoST means by
> "prototype-based": a class's behaviour assembled incrementally, at runtime,
> from independent mixins.

### The one limitation: future instances only

There is a precise and important boundary on `addBehavior:`, and you must know
it:

> `addBehavior:` affects the class object and **every instance created *after*
> the call**. An instance created *before* the call does **not** gain the new
> behaviour.

```smalltalk
"-- d21.st --"
Object subclass: #Thing
  instanceVariableNames: ''.

Object subclass: #Bonus
  instanceVariableNames: ''.

Bonus >> bonus
  ^ 'bonus granted'.

earlyInstance := Thing new.        "created BEFORE addBehavior:"
Thing addBehavior: Bonus.
lateInstance := Thing new.         "created AFTER addBehavior:"

earlyResult := [ earlyInstance bonus ]
  on: Error
  do: [ :e | 'early instance: does not understand bonus' ].

(earlyResult , ' || ' , (lateInstance bonus)) displayNl.
```

```bash
$ ./build/protost d21.st
early instance: does not understand bonus || bonus granted
```

`lateInstance`, created after `addBehavior:`, understands `bonus`.
`earlyInstance`, created before, does **not** — sending it `bonus` is a
`MessageNotUnderstood`.

The reason is in the kernel: protoCore captures an object's *parent chain*
into the object at construction, and the object never re-reads it.
`addBehavior:` produces a new chain, and only *future* instances copy it. This
is recorded as intentional deviation D21 in `docs/STATUS.md`. More exactly,
`addBehavior:` rebuilds the class and rebinds its name to the rebuilt class,
and a pre-existing instance keeps the old class entirely: it also misses the
methods installed or redefined with `>>` after the call, and it is not
`isKindOf:` the rebuilt class. (Before any `addBehavior:`, a method installed
with `>>` *is* seen by existing instances.)

There is no `removeBehavior:` — protoCore's parent API offers no clean removal
of a baked-in parent, so it is out of scope.

> **Practical guidance.** Call `addBehavior:` *early* — during program setup,
> before you create the instances that need the composed behaviour. Used that
> way, the "future instances only" rule never bites: every instance you go on
> to create sees the full behaviour. The rule only surprises you if you mutate
> a class *after* its instances already exist.

## 11.4 Choosing between `uses:` and `addBehavior:`

Both compose behaviour from mixins; they differ in *when*:

- **`uses:`** — the parents are fixed in the class declaration. Use it when you
  know, at the time you write the class, which behaviours it needs. This is the
  common case, and the one to prefer.
- **`addBehavior:`** — the parent is added at runtime. Use it when the
  composition is genuinely dynamic — decided by configuration, by a plugin
  discovered at startup, by program logic. Call it during setup, before the
  affected instances exist.

If in doubt, use `uses:`. `addBehavior:` is the tool for the genuinely runtime
case — and it is what most vividly shows off the prototype kernel.

## 11.5 Values, versions and retries

Every object you have written so far could change after it was made: a
method assigns an instance variable, and every holder of the object sees the
change. That is convenient until two parts of a program, or two actors, hold
the same object. Then each reader must ask: is this object half-way through
someone else's change? Can it change while I use it? This section teaches
the other kind of object protoST offers, and the pattern that makes shared
state safe with it.

### What a value is

A **value** is an object that is complete when it is born and never changes
afterwards. You already use values every day: `3`, `'abc'`, `#name` and
`3/4` never change; `3 + 1` does not change `3`, it answers another number.
protoST lets you declare classes whose instances behave the same way, with
`valueSubclass:` instead of `subclass:`. The instance variables of a value
are called its **fields**, and a change answers a **new** value:

```smalltalk
"-- bounds.st --"
Object valueSubclass: #Bounds
  instanceVariableNames: 'low high'.

Bounds >> initialize
  low <= high ifFalse: [
    ^ InvalidArgument signal: 'Bounds: low ' , low printString , ' > high ' , high printString].

Bounds >> includes: x
  ^ x between: low and: high

b := Bounds low: 0 high: 10.
c := b withHigh: 20.
{ b high. c high. b includes: 15. c includes: 15 } printNl.
(b = (Bounds low: 0 high: 10)) printNl.
[b withLow: 50] on: InvalidArgument do: [:e | e messageText displayNl].
(b withAll: #{ #low -> 50. #high -> 60 }) low printNl.
[b instVarNamed: 'low' put: 3] on: ModificationForbidden do: [:e | e messageText displayNl].
```

```bash
$ ./build/protost bounds.st
#(10 20 false true)
true
Bounds: low 50 > high 10
50
Bounds is a value class: its field 'low' is fixed at birth; nothing was written
```

Read it line by line:

- `Bounds low: 0 high: 10` is the **generated constructor**: one keyword per
  field. It is the only way to make a `Bounds`; `Bounds new` is refused.
- `initialize` runs **before birth**, on the values the constructor received.
  Inside it, `low` and `high` behave like temporaries: you may check them,
  normalise them, or compute a field the constructor does not take (a
  *derived* field, declared with `derivedNames:`). There is no `self` in it,
  because the value does not exist yet. If it signals, nothing is born.
- `b withHigh: 20` answers a **new** `Bounds`; `b` is untouched. Every field
  has such a `withX:` update, and each runs `initialize` again, so every
  value that exists has passed the check.
- `withAll:` changes several fields in one birth. `b withLow: 50` alone fails
  (50 is above `high`), while `withAll:` checks the final pair once. The
  argument `#{ … }` is a value literal (Chapter 8, §8.10).
- `=` and `hash` compare fields, so two equal `Bounds` are interchangeable.
- Every write is refused with `ModificationForbidden`, reflection included.

The reference is `LANGUAGE.md` §4.14.

### Why there is no "freeze"

Pharo makes an object read-only *after* building it (`beReadOnlyObject`).
protoST deliberately offers no such step, for two reasons:

1. **The mutable phase leaks.** Between `new` and the freeze the object is
   mutable and half-built. If a method called during construction stores
   `self` somewhere, or another thread sees it, someone holds an object that
   breaks its own invariant.
2. **Freezing a copy misses the original.** A frozen copy is a different
   object; every reference to the original still points at a mutable one.

A value has neither problem: it is born from its constructor, already
checked, and nothing ever referred to a mutable version of it. Ask the model
when in doubt:

```smalltalk
"-- ask.st --"
Object valueSubclass: #Bounds
  instanceVariableNames: 'low high'.

Bounds isValueClass printNl.
[Bounds new] on: Error do: [:e | e messageText displayNl].
((Bounds instVarModifierOf: #low) == #field) printNl.
p := Bounds low: 1 high: 2.
((p withLow: 1) == p) printNl.
```

```bash
$ ./build/protost ask.st
true
Bounds is a value class: make one with low:high:
true
true
```

`isValueClass` tells a value class apart, `new` names the constructor to
use, `instVarModifierOf:` answers `#field` for every field, and an update
that changes nothing (`withLow: 1` on a `Bounds` whose `low` is already 1)
answers the receiver itself: nothing new is born.

### Versions: one value in one atomic variable

A world still changes: a sensor records new readings. The pattern is to keep
the **mutable** part as small as possible, one atomic variable
([Chapter 5](05-classes-and-methods.md) §5.9, Chapter 10), and let it hold a
value. Each change builds a new value from the current one and installs it
with `update:with:`, a compare-and-swap that re-runs its block when another
writer got there first:

```smalltalk
"-- sensor.st --"
Object valueSubclass: #Bounds
  instanceVariableNames: 'low high'.

Bounds >> initialize
  low <= high ifFalse: [
    ^ InvalidArgument signal: 'Bounds: low ' , low printString , ' > high ' , high printString].

Bounds >> including: x
  ^ self withAll: #{ #low -> (low min: x). #high -> (high max: x) }

Object valueSubclass: #Track
  instanceVariableNames: 'bounds count'.

Track >> with: x
  ^ Track bounds: (bounds including: x) count: count + 1

Object subclass: #Sensor
  atomicNames: 'track'.

Sensor >> initialize
  self compareAndSet: #track from: nil to: (Track bounds: (Bounds low: 0 high: 0) count: 0).

Sensor >> record: x
  ^ self update: #track with: [:t | t with: x].

Sensor >> snapshot
  ^ track.

Object subclass: #Probe instanceVariableNames: ''.

Probe >> feed: aSensor from: first to: last
  first to: last do: [:x | aSensor record: x].
  ^ last - first + 1

s := Sensor new.
probes := (1 to: 4) collect: [:i | Probe new asActor].
futures := (1 to: 4) collect: [:i |
  (probes at: i) feed: s from: (i - 3) * 1000 to: (i - 2) * 1000].
total := futures inject: 0 into: [:sum :f | sum + f wait].
t := s snapshot.
{ total. t count. t bounds low. t bounds high } printNl.
```

```bash
$ ./build/protost sensor.st
#(4004 4004 -2000 2000)
```

The value here is a `Track`: a `Bounds` and the number of readings, a value
holding a value. `Sensor >> initialize` installs the first one with
`compareAndSet:from:to:` because an atomic variable is never assigned with
`:=` (that is a compile error); its writes are compare-and-swaps. Four actors
send 4,004 readings to one `Sensor` at the same time, and the final `count`
is 4,004: every `record:` built on the latest version, so no update was lost
(a lost one would leave the count short). Three properties come for free:

- **Readers see one whole version.** `s snapshot` answers a `Track` that
  passed `initialize`, with the `Bounds` it holds; a reader can never mix
  the `low` of one version with the `high` or the `count` of another.
- **Writers never lose an update.** When two writers race, the loser's
  compare-and-swap fails and `update:with:` runs its block again on the newer
  version. That is why the block must be *pure*: it only computes a value.
- **A version can be kept for ever.** A reader may hold the `Track` it read
  as long as it likes; nobody can change it under its feet.

### A collection that is a value: a `ValueMap` index

The same pattern works for a whole index. `ValueMap` is the value form of a
`Dictionary` (Chapter 8, §8.10): `withAt:put:` answers a new map and leaves
the old one as it was.

```smalltalk
"-- stock.st --"
Object subclass: #Stock
  atomicNames: 'index'.

Stock >> initialize
  self compareAndSet: #index from: nil to: ValueMap new.

Stock >> add: n of: item
  ^ self update: #index with: [:m |
      m withAt: item put: (m at: item ifAbsent: [0]) + n].

Stock >> index
  ^ index.

Object subclass: #Clerk instanceVariableNames: ''.

Clerk >> deliver: n of: item to: aStock
  n timesRepeat: [aStock add: 1 of: item].
  ^ n

stock := Stock new.
before := stock index.
clerks := (1 to: 4) collect: [:i | Clerk new asActor].
futures := (1 to: 4) collect: [:i |
  (clerks at: i) deliver: 500 of: (i odd ifTrue: [#bolts] ifFalse: [#nuts]) to: stock].
futures do: [:f | f wait].
{ stock index at: #bolts. stock index at: #nuts. before size } printNl.
```

```bash
$ ./build/protost stock.st
#(1000 1000 0)
```

Two clerks deliver bolts and two deliver nuts, 2,000 updates racing on one
variable: the counts are exact. `before`, the map read before any delivery,
is still empty: it is a version, not a view.

### One pattern from the attribute to the commit

The sensor and the stock use the same four steps: take a **snapshot**, run a
**pure computation** on it, **publish** the result only if the snapshot is
still current, and **re-run** on conflict. protoST uses those four steps at
every level, from one variable to a database transaction:

| Level | Unit | Read | Compute | Publish if current | On conflict |
|---|---|---|---|---|---|
| attribute, raw | one variable | read it | any | `compareAndSet:from:to:` | answers `false`; the caller loops |
| attribute, managed | one variable | `update:with:` reads it | pure block | CAS | re-reads, re-runs the block |
| cell | an `Atom` | `value` | pure block | `swap:` / `value:ifCurrent:` | same |
| invariant | a value in an atomic variable (`Bounds`, a `ValueMap`) | `update:with:` | block over the constructor, `withX:`, `withAll:` or `withAt:put:`; `initialize` validates | CAS | same |
| database | a protoBaseST transaction | snapshot at the transaction's start | the block passed to `run:` | commit | `PBConflictError`; `run:` re-runs the block with a fresh transaction, with backoff |

Learn it once and you can read every row: the higher rows hold more state
in one unit, but the protocol is the same. `LANGUAGE.md` §10.9 has the
reference version.

### How programs drift back to mutables

A value saves work only where nothing mutable is made on its way. A few
habits make objects you do not need, mostly mutables. You can watch the
mutables with a private
diagnostic, `Smalltalk __mutableBirthCount`, which counts every mutable
object born so far (`docs/debugging.md`, *Counting mutables*; it is for
measuring, not for programs):

```smalltalk
"-- drift.st --"
Object subclass: #Drift instanceVariableNames: ''.

Drift class >> births: aBlock
  | before |
  before := Smalltalk __mutableBirthCount.
  aBlock value.
  ^ Smalltalk __mutableBirthCount - before

Drift class >> find: x in: c
  ^ c detect: [:e | e = x] ifNone: [nil]

Drift class >> findThenClear: x in: c
  | t r |
  t := x.
  r := c detect: [:e | e = t] ifNone: [nil].
  t := nil.
  ^ r

c := #(1 2 3).
{ Drift births: [1 to: 1000 do: [:i | { i. i + 1 }]].
  Drift births: [1 to: 1000 do: [:i | #{ i. i + 1 }]].
  Drift births: [1 to: 1000 do: [:i | ValueSequence with: i with: i + 1]].
  Drift births: [1 to: 1000 do: [:i | Drift find: 2 in: c]].
  Drift births: [1 to: 1000 do: [:i | Drift findThenClear: 2 in: c]] } printNl.
```

```bash
$ ./build/protost drift.st
#(1000 0 0 0 1000)
```

1. **A brace where a value would do.** `{ i. i + 1 }` builds a mutable
   `Array` every time (1,000 births). If nobody writes into it, write
   `#{ i. i + 1 }` or `ValueSequence with: i with: i + 1`: no mutable at all.
   The same goes for the argument of `withAll:`: `#{ #low -> 5. #high -> 10 }`
   rather than `{ #low -> 5. #high -> 10 }`.
2. **Assigning a captured temporary after its closure.** `find:in:` makes no
   mutable: the block reads `x`, which nothing assigns after the block
   exists, so the compiler seals the block's environment (the object that
   holds the method's variables the block uses) into an immutable
   object (`LANGUAGE.md` §6.3). `findThenClear:in:` assigns `t := nil`
   *after* the block was made, so the whole method keeps a mutable
   environment, one per call. A temporary you only read in a block should
   not be reused afterwards.
3. **`associationsDo:` where `keysAndValuesDo:` will do.** This one makes
   no mutable, so the script does not count it. Both visit every entry of a
   `Dictionary` or a `ValueMap`, but `associationsDo:` (and `associations`)
   makes one extra `Association` object per entry (`associations` also
   answers a mutable `Array`). Since 0.20.0 an
   `Association` is a value, not a mutable, but it is still an object per
   entry for nothing: `keysAndValuesDo: [:k :v | …]` makes none.
4. **A value holding a mutable collection.** Immutability is *shallow*: a
   field's binding never changes, but the object it holds may.

```smalltalk
"-- shallow.st --"
Object valueSubclass: #Order
  instanceVariableNames: 'id lines'.

a := Order id: 7 lines: (OrderedCollection with: 'bolt').
b := Order id: 7 lines: (OrderedCollection with: 'bolt').
before := a = b.
a lines add: 'nut'.
{ before. a = b } printNl.
v := Order id: 7 lines: #{ 'bolt' }.
w := v withLines: (v lines with: 'nut').
{ v lines size. w lines size } printNl.
```

```bash
$ ./build/protost shallow.st
#(true false)
#(1 2)
```

`a` changed its `=` (and its `hash`) without anyone writing a field: its
`OrderedCollection` changed. Such a value is not safe to share, and it must
not be a `Dictionary` key or a `Set` element. Hold a value collection
instead (`#{ 'bolt' }`, a `ValueMap`, a `ValueSet`) and update it with
`with:`: the value is then immutable all the way down.

## 11.6 Summary

- protoST's object model is prototype-based; a prototype may have **several
  parents**, and that is what powers this chapter's two features.
- **`uses: { Mixin … }`** in a class declaration gives the class additional
  parents — real multiple inheritance. A *mixin* is just an ordinary class.
- Method resolution across parents is depth-first, left-to-right: primary
  superclass subtree first, then each `uses:` mixin in listed order; the
  diamond case resolves to the first match.
- A **mixin's instance variables** are named directly by the using class's
  methods, like inherited ones.
- **`addBehavior:`** composes a mixin into a class **at runtime**, with no
  recompilation. It affects the class and all instances created *afterwards* —
  intentional deviation D21 — so call it during setup. There is no
  `removeBehavior:`.
- Prefer `uses:` when the composition is known at write time; reach for
  `addBehavior:` only when it is genuinely dynamic.
- A **value** (`valueSubclass:`) is complete at birth and never changes:
  `initialize` checks it before it exists, `withX:` / `withAll:` answer new
  values, and there is no freeze, so no half-built object can escape.
- Shared state that must stay consistent is **one value in one atomic
  variable**, changed with `update:with:`: readers see whole versions,
  writers lose no update. The same snapshot, compute, publish, re-run
  pattern runs from one variable to a database commit.
- Avoid the habits that make objects you do not need: mutables from braces
  where `#{ … }` or `with:` would do and from captured temporaries assigned
  after their closure, an extra `Association` per entry from
  `associationsDo:` where `keysAndValuesDo:` will do; and do not let a value
  hold a mutable collection.

---

Next: [Chapter 12 — Tooling](12-tooling.md)
