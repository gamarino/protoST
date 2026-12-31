# Chapter 8 — Collections

[Tutorial index](../TUTORIAL.md) · Previous: [Chapter 7](07-exceptions.md) · Next: [Chapter 9 — The standard library](09-standard-library.md)

---

Almost every real program is, underneath, the manipulation of collections of
things. protoST gives you a family of collection classes and — more
importantly — a single, uniform **iteration protocol** that every one of them
understands. Learn the protocol once and you can iterate, transform, filter,
and fold any collection in the language.

## 8.1 The collection family

protoST's collections form a small hierarchy under the abstract class
`Collection`:

```
Collection                  "abstract — defines the iteration protocol"
  SequenceableCollection     "abstract — ordered, integer-indexed"
    Array                    "fixed-size, indexed"
    OrderedCollection        "growable, indexed"
      SortedCollection       "kept sorted by a sort block"
    Interval                 "a lazy arithmetic sequence"
    ValueSequence            "a value: an immutable sequence (§8.10)"
  HashedCollection           "abstract"
    Set                      "deduplicating"
    Bag                      "counts duplicates"
    Dictionary               "key → value map"
    ValueMap                 "a value: an immutable key → value map (§8.10)"
    ValueSet                 "a value: an immutable set (§8.10)"
```

`Association` (a single key/value pair) sits beside them, a direct child of
`Object`. The three `Value…` classes are **values**: they never change, and
an update answers a new one. They have a section of their own, §8.10, after
the iteration protocol they share with the others.

> **In Python** the rough map is: `Array` ≈ `tuple` (fixed) / `Array` and
> `OrderedCollection` together ≈ `list`, `Set` ≈ `set`, `Dictionary` ≈ `dict`,
> `Bag` ≈ `collections.Counter`, `Interval` ≈ `range`. **In JavaScript**:
> `OrderedCollection` ≈ `Array`, `Set` ≈ `Set`, `Dictionary` ≈ `Map`. The
> shapes you know carry over — what changes is that *every* collection here
> answers the *same* iteration messages, with no `for`/comprehension/`.map()`
> split.

## 8.2 Indexing is 1-based

This is the first thing to internalise, because it differs from Python and
JavaScript and it is silent — an off-by-one will not error, it will just be
wrong:

> **Sequenceable collections are 1-indexed.** `at: 1` is the *first* element.

```bash
$ ./build/protost -e '#(10 20 30) at: 2'
20
```

`at: 2` is the *second* element. An index of `0`, or one past the end, signals
a catchable `SubscriptOutOfBounds` error.

> **In Python/JS** indexing is 0-based: `arr[0]` is the first element. **In
> protoST** — as in classic Smalltalk, Lua, and mathematics — it is 1-based:
> `arr at: 1` is the first. There is no negative-index "from the end" form;
> use `last` for the last element.

## 8.3 `Array` — fixed-size, indexed

You met array *literals* in [Chapter 3](03-variables-and-literals.md): `#(1 2
3)` (all-literal) and `{ 1 + 1. x }` (computed). An `Array` can also be built
from class-side constructors:

| Constructor | Result |
|-------------|--------|
| `Array new: n` | an `Array` of `n` `nil`s |
| `Array with: a with: b …` | an `Array` of the given elements |
| `Array withAll: aCollection` | an `Array` copying another collection |

```bash
$ ./build/protost -e '(Array with: 1 with: 2 with: 3) size'
3
```

An `Array`'s size is *fixed*. `at:put:` replaces an existing slot but cannot
grow the array:

```smalltalk
"-- array-slot.st --"
a := Array new: 3.
a at: 1 put: 99.
(a at: 1) displayNl.
```

```bash
$ ./build/protost array-slot.st
99
```

When you need to *grow* a collection, reach for `OrderedCollection`.

A **literal** array `#( … )` is the exception to `at:put:`: it is
**read-only**, as in Pharo. Writing into it signals `ModificationForbidden`
and writes nothing; send it `copy` for a writable `Array`, or build one with
a brace `{ … }` or `Array new:`.

```bash
$ ./build/protost -e '[#(3 1 2) sort] on: ModificationForbidden do: [:e | e messageText]'
a literal Array is read-only: sort cannot change it; send copy for a writable Array
$ ./build/protost -e '#(3 1 2) copy sort'
#(1 2 3)
```

## 8.4 `OrderedCollection` — growable, indexed

`OrderedCollection` is the workhorse: an ordered, integer-indexed collection
that grows and shrinks. It is what you would reach for a Python `list` or a
JavaScript `Array` to do.

```smalltalk
"-- ordered.st --"
oc := OrderedCollection new.
oc add: 1; add: 2; add: 3.
oc removeFirst.
{ oc size. oc first. oc last } displayNl.
```

```bash
$ ./build/protost ordered.st
#(2 2 3)
```

The script builds an `OrderedCollection`, appends three elements with a
*cascade* (`add: 1; add: 2; add: 3` — three messages to the same receiver, see
[Chapter 2](02-objects-and-messages.md)), removes the first, then prints a
dynamic array of three facts about it: the size `2`, the first element `2`
and the last element `3`. Printing a collection shows its elements (§8.9).

The key `OrderedCollection` protocol:

| Message | Effect |
|---------|--------|
| `add:` / `addLast:` | append an element |
| `addFirst:` | prepend an element |
| `addAll:` | append every element of another collection |
| `removeFirst` / `removeLast` | remove and return an end element |
| `remove:` | remove a matching element (`NotFound` if absent) |
| `remove:ifAbsent:` | remove, with a fallback block if absent |
| `at:` / `at:put:` / `first` / `last` / `size` | as you would expect |

> **In Python** `oc add: x` is `list.append(x)`, `addFirst:` is `insert(0, x)`,
> `removeFirst` is `pop(0)`. **In JavaScript**, `push` / `unshift` / `shift`.
> The names differ; the data structure is the same growable sequence.

## 8.5 `Set` and `Bag`

A `Set` is a deduplicating collection — adding an element already present is a
no-op:

```smalltalk
"-- set.st --"
s := Set new.
s add: 1; add: 1; add: 2; add: 2; add: 3.
s size displayNl.
```

```bash
$ ./build/protost set.st
3
```

Five `add:`s, but `size` is `3` — duplicates collapsed. `Set` also answers
`includes:` for a membership test and `remove:` to drop an element.

A `Bag` is the opposite choice: it *counts* duplicates instead of collapsing
them.

```smalltalk
"-- bag.st --"
b := Bag new.
b add: 5.
b add: 5.
b add: 7.
{ b size. b occurrencesOf: 5 } displayNl.
```

```bash
$ ./build/protost bag.st
#(3 2)
```

Here `b size` is `3` (a `Bag` counts every occurrence) and `b occurrencesOf: 5`
is `2`. `Bag` also has `add:withOccurrences:` to add several at once.

> **In Python** a `Set` is `set` and a `Bag` is `collections.Counter`. **In
> JavaScript** a `Set` is `Set` and a `Bag` has no built-in — you would use a
> `Map` of counts. The protoST `Bag` is exactly that, packaged as a class.

## 8.6 `Dictionary` — key → value

A `Dictionary` maps arbitrary keys to values. Keys may be symbols, strings,
integers, or any object.

```smalltalk
"-- dict.st --"
d := Dictionary new.
d at: #one put: 1.
d at: #two put: 2.
{ d at: #one. d includesKey: #two. d at: #missing ifAbsent: [ 0 ] } displayNl.
```

```bash
$ ./build/protost dict.st
#(1 true 0)
```

The three facts in the dynamic array are `1`, `true`, and `0`. The key
`Dictionary` protocol:

| Message | Effect |
|---------|--------|
| `at:put:` | store a key/value |
| `at:` | the value for a key — an *absent* key signals `KeyNotFound` |
| `at:ifAbsent:` | the value, or the fallback block's value if absent |
| `at:ifAbsentPut:` | the value, computing *and storing* the fallback if absent |
| `removeKey:` / `removeKey:ifAbsent:` | remove a key |
| `includesKey:` | key-presence test |
| `keys` / `values` / `associations` | collections of the parts |
| `keysAndValuesDo:` | iterate over key/value pairs |

> **The absent-key trap.** In Python `d[k]` raises `KeyError` for a missing
> key, and `d.get(k, default)` is the safe form. **In protoST** `d at: k`
> likewise signals `KeyNotFound` for a missing key, and `d at: k ifAbsent:
> [ default ]` is the safe form — the fallback is a *block*, evaluated only
> when the key is absent. `at:ifAbsentPut:` is the "compute-once cache" idiom:
> it stores the fallback so the next lookup finds it.

A `Set` or a `Dictionary` visits its elements in an order that depends on
their hashes, not on the order you added them; use an `OrderedCollection` when
the order matters.

An `Association` — a single key/value pair — is built with the `->` operator
and answers `key` and `value`:

```bash
$ ./build/protost -e '(#answer -> 42) value'
42
```

An `Association` is a value: once made, it never changes. `withValue:` and
`withKey:` answer a new one and leave the original as it was, and `value:`,
`key:` and `key:value:` signal `ModificationForbidden` (a user subclass of
`Association` made with `new` stays writable; LANGUAGE.md §9.9):

```bash
$ ./build/protost -e '((#answer -> 42) withValue: 43) value'
43
$ ./build/protost -e '[(#answer -> 42) value: 43] on: ModificationForbidden do: [:e | e messageText]'
an Association is a value: value: cannot change it; answer a new one with withValue:
```

## 8.7 `Interval` — a lazy sequence

An `Interval` is an arithmetic sequence that stores only its `start`, `stop`,
and `step` — it computes elements on demand and keeps no backing array. You
create one with `to:` or `to:by:` on a number:

```bash
$ ./build/protost -e '(1 to: 5) size'
5
$ ./build/protost -e '(1 to: 10 by: 2) last'
9
```

`1 to: 5` is the sequence 1, 2, 3, 4, 5; `1 to: 10 by: 2` is 1, 3, 5, 7, 9. An
`Interval` is a full collection — it answers `do:`, `collect:`, `at:`, and the
rest — so you can iterate it without ever materialising the numbers into an
array.

> **In Python** this is exactly `range(1, 6)` — lazy, stores only its bounds.
> **In JavaScript** there is no built-in equivalent. protoST's `Interval` is
> Python's `range`, and `1 to: 5 do: [ :i | … ]` from [Chapter 4](04-blocks.md)
> is "iterate that interval" written as a single fused message.

## 8.8 The iteration protocol — the heart of the chapter

Every collection — `Array`, `OrderedCollection`, `Set`, `Bag`, `Dictionary`,
`Interval` — inherits one shared protocol from `Collection`. These are the
messages you will use every day. Each takes a *block*; the collection runs the
block against its elements.

### `do:` — visit each element

```smalltalk
"-- sum-do.st --"
sum := 0.
#(10 20 30) do: [ :e | sum := sum + e ].
sum displayNl.
```

```bash
$ ./build/protost sum-do.st
60
```

`do:` evaluates the block once per element and answers the receiver. It is the
foundation; everything below could be built from it.

### `collect:` — transform (map)

`collect:` answers a *new* collection of the block's results — one result per
element:

```bash
$ ./build/protost -e '#(1 2 3 4) collect: [ :e | e * e ]'
#(1 4 9 16)
```

`#(1 2 3 4) collect: [ :e | e * e ]` produces an array of the squares.

> **In Python** `collect:` is `[e*e for e in xs]` or `map(...)`. **In
> JavaScript** it is `xs.map(e => e*e)`. **In protoST** it is `xs collect:
> [ :e | e * e ]` — the same map operation, written as a message taking a
> block.

### `select:` and `reject:` — filter

`select:` keeps the elements for which the block answers `true`; `reject:` keeps
those for which it answers `false`:

```bash
$ ./build/protost -e '#(1 2 3 4 5 6) select: [ :e | e isEven ]'
#(2 4 6)
```

The even elements are kept. `reject:` of the same block would keep `1 3 5`.

> **In Python** `select:` is `[e for e in xs if cond]` or `filter(...)`. **In
> JavaScript** it is `xs.filter(...)`. `reject:` is the negation — Python and
> JS have no dedicated "filter-out" so you negate the predicate; protoST gives
> you both directions a name.

### `detect:` — find the first match

`detect:` answers the *first* element satisfying the block. If none matches it
signals an `Error` — unless you use `detect:ifNone:`, which evaluates a fallback
block instead. ("First" means first in iteration order, which for a `Set` or
`Dictionary` is unspecified.)

```bash
$ ./build/protost -e '(#(3 1 4 1 5 9) detect: [ :e | e > 3 ])'
4
$ ./build/protost -e '(#(1 2 3) detect: [ :e | e > 9 ] ifNone: [ -1 ])'
-1
```

### `inject:into:` — fold (reduce)

`inject:into:` folds a collection down to a single value. The first argument is
the seed; the block receives the running accumulator and each element, and
answers the new accumulator:

```bash
$ ./build/protost -e '(#(1 2 3 4 5) inject: 0 into: [ :acc :each | acc + each ])'
15
```

Seed `0`; the block adds each element into the accumulator; the final
accumulator is `15`. Fold the same array with seed `1` and `[ :acc :each | acc
* each ]` and you get `120` — the product. `inject:into:` is the most general
of the iteration messages: `collect:`, `select:`, `count:` and the rest are all
expressible as folds.

> **In Python** this is `functools.reduce(lambda acc, e: acc + e, xs, 0)`. **In
> JavaScript**, `xs.reduce((acc, e) => acc + e, 0)`. **In protoST** it is
> `xs inject: 0 into: [ :acc :e | acc + e ]` — same fold, the seed and the
> two-argument block laid out as a keyword message.

### Predicates and counts

| Message | Answers |
|---------|---------|
| `count: aBlock` | how many elements satisfy the block |
| `anySatisfy: aBlock` | `true` if *any* element satisfies it |
| `allSatisfy: aBlock` | `true` if *every* element satisfies it |
| `isEmpty` / `notEmpty` | emptiness tests |
| `size` | the element count |

```bash
$ ./build/protost -e '(#(1 2 3 4 5 6) count: [ :e | e > 3 ])'
3
$ ./build/protost -e '(#(2 4 6 8) allSatisfy: [ :e | e isEven ])'
true
```

### `do:separatedBy:` and `,`

`do:separatedBy:` runs a second block *between* elements — useful for building
delimited output. `,` concatenates two collections into a new one:

```bash
$ ./build/protost -e '(#(1 2 3) , #(4 5)) size'
5
```

### More everyday protocol

| Message | Answers |
|---------|---------|
| `sum`, `sum: aBlock`, `max`, `detectMax: aBlock` | totals and extremes |
| `groupedBy: aBlock` | a `Dictionary` from each block value to the elements that gave it |
| `asSortedCollection`, `asSortedCollection: sortBlock` | a `SortedCollection` |
| `sort`, `sort: sortBlock` | sorts the receiver in place (a literal array refuses it, §8.3) |

```bash
$ ./build/protost -e '#(3 1 4 1 5) asSortedCollection asArray'
#(1 1 3 4 5)
$ ./build/protost -e '#(3 1 4) sum'
8
```

### Species — what `collect:` gives back

`collect:`, `select:`, and `reject:` answer a collection of the receiver's own
*species*: an `Array` from an `Array`, an `OrderedCollection` from an
`OrderedCollection`, a `Set` from a `Set`. The transformation does not change
the *kind* of collection — only its contents. `collect:` and `select:` on a
`Dictionary` answer a `Dictionary` with the same keys. A value collection
answers a value collection: a `ValueSequence` from a `ValueSequence`, a
`ValueSet` from a `ValueSet`, and a `ValueSequence` of the values from a
`ValueMap`.

## 8.9 Inspecting a collection's contents

Printing a collection shows its elements, in the Smalltalk form: an `Array`
prints as a literal array, other collections as their class followed by the
elements.

```bash
$ ./build/protost -e '(OrderedCollection new add: 3; add: 4; yourself) printString'
an OrderedCollection(3 4)
$ ./build/protost -e '(1 to: 3) printString'
(1 to: 3)
```

For a format of your own, build a string — for example by folding the
elements:

```smalltalk
"-- show.st --"
nums := #(3 1 4 1 5).
text := nums inject: '' into: [ :acc :e | acc , e printString , ' ' ].
text displayNl.
```

```bash
$ ./build/protost show.st
3 1 4 1 5 
```

`inject:into:` with an empty-string seed and a block that appends each
element's `printString` gives you a rendering of your own. (`String new
writeStream` and `do:separatedBy:` are the other usual tools.) A class makes
its own instances print informatively by overriding `printOn:`
([Chapter 5](05-classes-and-methods.md)).

## 8.10 Value collections

Every collection so far is **mutable**: `add:`, `at:put:` and `removeFirst`
change it in place, and everyone holding it sees the change. protoST has a
second kind, the **value collections** `ValueSequence`, `ValueMap` and
`ValueSet`. A value collection never changes. Instead of changing it, you
ask it for an updated copy: `with:` instead of `add:`, `withAt:put:`
instead of `at:put:`, `withoutKey:` instead of `removeKey:`.

That is less strange than it sounds. Underneath, protoCore's lists and maps
are already immutable: an `OrderedCollection` holds one, and `add:` replaces
it with a new one that shares almost all of its structure with the old. A
value collection is that immutable snapshot, handed to you directly. An
update costs about what the same `add:` or `at:put:` costs (a few cells,
growing with the logarithm of the size, not a full copy), and it makes no
mutable object.

Why would you want one? Because a value can be **shared** without care: kept
in an instance variable, passed to a method, sent to another actor, read by
many threads at once, and no one can change it under anyone else.
[Chapter 11](11-advanced-object-model.md) §11.5 shows the pattern that
builds on this.

```smalltalk
"-- values.st --"
s := ValueSequence with: 10 with: 20 with: 30.
t := s withAt: 2 put: 99.
{ s. t. (s withAt: 1 put: 10) == s } printNl.
(s with: 40) printNl.
(s collect: [:e | e // 10]) printNl.
[s at: 1 put: 0] on: ModificationForbidden do: [:e | e messageText displayNl].
m := (ValueMap new withAt: #bolt put: 3) withAt: #nut put: 2.
{ m size. m at: #bolt. (m withoutKey: #nut) size. m size } printNl.
tags := ValueSet withAll: #(#red #green #red).
{ tags size. (tags with: #blue) size. (tags with: #red) == tags } printNl.
```

```bash
$ ./build/protost values.st
#(a ValueSequence(10 20 30) a ValueSequence(10 99 30) true)
a ValueSequence(10 20 30 40)
a ValueSequence(1 2 3)
a ValueSequence is a value: at:put: cannot change it; answer a new one with withAt:put:
#(2 3 1 2)
#(2 3 true)
```

What the script shows:

- **The receiver never changes.** `t` has `99`; `s` still has `20`. The map
  `m` keeps both entries after `withoutKey: #nut` answered a smaller map.
- **An update that changes nothing answers the receiver** (`==`), and costs
  nothing: putting `10` where `10` already is, or adding `#red` to a set
  that holds it.
- **Mutators are refused, never ignored.** `at:put:` signals
  `ModificationForbidden`, and the text names the update to use.
- **The iteration protocol of §8.8 works unchanged.** `collect:` on a
  `ValueSequence` answers a `ValueSequence`.

The main updates:

| Class | Updates (each answers a new value) |
|-------|------------------------------------|
| `ValueSequence` | `with:` (append), `withFirst:`, `withAt:put:`, `withAt:insert:`, `withoutAt:`, `withoutFirst`, `withoutLast`, `without:`, `withAll:` / `,`, `copyFrom:to:` |
| `ValueMap` | `withAt:put:`, `withoutKey:`, `withAll:` |
| `ValueSet` | `with:`, `without:`, `withAll:` / `union:`, `intersection:`, `difference:` |

### The value literal `#{ … }`

A brace `{ … }` builds a mutable `Array`. When you only want a sequence to
read, the **value literal** `#{ … }` is written the same way and answers a
`ValueSequence`, with no mutable `Array` made first:

```bash
$ ./build/protost -e '#{ 3 + 4. 2 * 5 }'
a ValueSequence(7 10)
```

### Converting between the two kinds

`asValueSequence`, `asValueMap` and `asValueSet` turn a mutable collection
into a value; `asArray`, `asOrderedCollection`, `asDictionary` and `asSet`
go the other way. Between the matching pairs (`Array` or
`OrderedCollection` and `ValueSequence`, `Dictionary` and `ValueMap`, `Set`
and `ValueSet`) a conversion shares the snapshot, so it copies no element;
the others (a `Set` to a `ValueSequence`, a collection of `Association`s to a
`ValueMap` …) build the new collection (`LANGUAGE.md` §9.11.5 has the cost of
each). Either way the two collections are independent afterwards:

```smalltalk
"-- convert.st --"
a := OrderedCollection withAll: #(1 2 3).
v := a asValueSequence.
a add: 4.
{ a size. v size } printNl.
w := v asOrderedCollection.
w addFirst: 0.
{ w size. v size } printNl.
```

```bash
$ ./build/protost convert.st
#(4 3)
#(4 3)
```

A good rule: build with a mutable collection where it is convenient (a loop
that `add:`s), then convert once and share the value. Where you know the
elements up front, start with `#{ … }` or `ValueSequence with:` and skip the
mutable altogether. `LANGUAGE.md` §9.11 has the whole protocol, the costs and
the conversion table.

> **In Python** the closest are `tuple` and `frozenset`, but they have no
> cheap "copy with one change": `t[:1] + (99,) + t[2:]` copies everything.
> **In JavaScript** `Object.freeze` stops writes but offers no update
> protocol either. protoST's value collections are persistent data
> structures, the kind Clojure and Scala build on: an update shares the
> unchanged part.

## 8.11 A worked example — readings above a threshold

Putting the protocol together. Count how many numbers in a list exceed a
threshold, two ways:

```smalltalk
"-- threshold.st --"
readings := #(12 47 8 91 33 60 5 77).

"Way 1 — select then size."
highBySelect := (readings select: [ :r | r > 40 ]) size.

"Way 2 — inject:into: as a counting fold."
highByFold := readings inject: 0 into: [ :acc :r |
  (r > 40) ifTrue: [ acc + 1 ] ifFalse: [ acc ] ].

{ highBySelect. highByFold } displayNl.
```

```bash
$ ./build/protost threshold.st
#(4 4)
```

Both paths compute `4` (the readings `47 91 60 77` exceed `40`). The first
filters then counts; the second folds, incrementing the accumulator
conditionally. Two ways to the same answer — and a good illustration that
`select:` and friends are *conveniences over* the more fundamental
`inject:into:`.

## 8.12 Summary

- The collection family: `Array` (fixed), `OrderedCollection` (growable),
  `Interval` (lazy range), `Set` (dedup), `Bag` (counts), `Dictionary` (map),
  plus `Association` (one pair, a value: `withKey:` / `withValue:` answer new ones).
- Sequenceable collections are **1-indexed** — `at: 1` is the first element.
- One shared **iteration protocol** works on every collection: `do:` (visit),
  `collect:` (map), `select:` / `reject:` (filter), `detect:` / `detect:ifNone:`
  (find), `inject:into:` (fold), `count:` / `anySatisfy:` / `allSatisfy:`
  (predicates). Each takes a block.
- `collect:` / `select:` / `reject:` preserve the receiver's species.
- A `Dictionary` lookup of an absent key signals `KeyNotFound`;
  `at:ifAbsent:` (and `at:ifAbsentPut:`) is the safe form.
- Printing a collection shows its elements (`#(1 2)`,
  `an OrderedCollection(1 2)`).
- A literal array `#( … )` is read-only; `copy` it, or use a brace, to write.
- **Value collections** (`ValueSequence`, `ValueMap`, `ValueSet`, and the
  literal `#{ … }`) never change: `with:`, `withAt:put:`, `withoutKey:` …
  answer new values, mutators are refused, and a value can be shared
  freely. `as…` conversions move between the two kinds; between matching
  pairs (`OrderedCollection` and `ValueSequence`, `Dictionary` and
  `ValueMap`, `Set` and `ValueSet`) they copy no element.

---

Next: [Chapter 9 — The standard library](09-standard-library.md)
