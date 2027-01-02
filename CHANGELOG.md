# Changelog

All notable changes to protoST are recorded here. The living, item-by-item
state of the language is tracked in [`docs/STATUS.md`](docs/STATUS.md).

## Unreleased

### Fixed

- The standard library's values are born immutable (STATUS S65, protoBaseST
  review finding R3-1). `Decimal`, `UUID`, `CalendarDate`, `TimeOfDay`,
  `DateTime`, `TimeSpan`, `ZoneOffset`, `ZoneName` and the `time` module's
  `Timestamp` and `Duration` are value classes (LANGUAGE.md §4.14.9, STATUS
  D82): a reflective write (`instVarAt:put:`, `instVarNamed:put:`) signals
  `ModificationForbidden` and writes nothing, so a value held in shared
  state, such as the `Decimal` constant of a stored invariant, can no longer
  be changed under the threads that read it. Every constructor, parser and
  arithmetic result answers the same value as 0.20.1; the checks run in each
  class's pre-birth `initialize`, so the generated updates (`withDay:`, …)
  are checked too.
  **Visible changes:** `copy` and `shallowCopy` answer the receiver;
  `basicNew` and `new` are refused (`UUID new` still answers a fresh UUID);
  a program subclass is declared with `valueSubclass:` (`Decimal subclass:
  #Money` is refused), and one with fields of its own is made by its own
  generated constructor. New selectors: each class's generated constructor,
  readers and updates (`Decimal sign:coefficient:exponent:kind:`, `UUID
  bytes:`, `DateTime zone:year:month:day:hour:minute:second:microsecond:fold:`,
  `Timestamp millis:`, the readers `kind`, `integer`,
  `local`, `total`, `millis`). Removed: the private initialisers and the
  `time` module's `setMillis:`. `UUID`'s second instance variable is
  `integer` (was `value`) and `DateTime`'s variables start with `zone`.
  The `time` module's `Timestamp` and `Duration` hash by their count, so
  `hash` agrees with `=` (it was the identity hash: two equal values were
  two `Set` elements), and `Timestamp millis:` and `Duration milliseconds:`
  refuse a count that is not an Integer. A generated update replaces
  a stored field and converts nothing: `DateTime withZone:` keeps the
  fields, so a wall clock `withZone:` a `ZoneName` is read as the UTC
  instant; an instant form keeps fold 0 (`withFold: 1` is refused).

- The kernel's values are born immutable too (STATUS S66, D83): `Duration`,
  `Time`, `Date`, `FileReference`, `OSProcessResult`, `MessagePackExt` and
  `MessagePackMap`, and the `http` module's `HTTPRequest`, are value classes
  (LANGUAGE.md §4.14.9). Their documented constructors answer the same
  values; the setters their constructors used (`setMilliseconds:`,
  `setHours:minutes:seconds:`, `setYear:month:day:weekday:`, `setPath:`,
  `setExitCode:output:errorOutput:`, `__setAssociations:`, `__setType:data:`,
  `setMethod:path:query:headers:body:peer:`), undocumented and without other
  callers, are removed. **Visible changes:** as for the library values;
  `Duration milliseconds:` (and so `seconds:` and the `time` module's
  `minutes:`) takes any number whose value is an exact Integer and refuses
  the others (`seconds: 1.5` is 1500 ms, `minutes: 1.5` 90000 ms;
  `seconds: 1.0005`, which 0.20.1 rounded, is refused); a `Date`'s weekday
  is derived from the date (`dayOfWeek` answered `nil` for a `Date` built
  from its parts; the generated constructor is `year:month:day:`, and there
  is no `withWeekday:`); the `http` server gives an `HTTPRequest` its query
  and its headers as `ValueMap`s (they were `Dictionary`s).
- `Point` is a value class (STATUS S68, D84, the maintainer's decision):
  `x:y:` and `x @ y` answer the same Points, `withX:` and `withY:` answer
  new ones, and **`setX:y:` is removed**; a reflective write is refused,
  `copy` answers the receiver, `Point new` is refused, and a subclass is
  declared with `valueSubclass:` (LANGUAGE.md §4.13.2 shows a labelled
  point as `Point valueSubclass: #Pin instanceVariableNames: 'label'`).
- A `Fraction` is born immutable (STATUS S69, D84): every `Fraction`, from
  the constructor, a division, the arithmetic, `asExactFraction` or a
  range, is made in one step by a private primitive; a reflective write is
  refused, and `copy`, `shallowCopy` and `deepCopy` answer the receiver.
  `setNumerator:denominator:` is removed. `=`, `hash` and the arithmetic
  answer as before. A class that inherits from `Fraction` follows the
  `String` rule: its `basicNew` and `new` answer an immutable `Fraction`
  of it without parts (they were writable), its `signal:` and constant
  constructors are refused, and it cannot declare instance variables of
  its own.
- `Import from: 'time'` no longer breaks the kernel's `Time` and `Duration`
  (STATUS S67): the module's classes, still bound to the globals, are value
  subclasses of the kernel's, so `Time utcMicroseconds`, `Time
  hour:minute:second:` and `DateTime nowUTC` keep working after the import.
  The module's `Duration` is made by `milliseconds:` (was `millis:`) and
  prints as the kernel's. The kernel's `=` no longer reads the rebound
  globals, so a `Time` or a `Duration` made before the import equals one
  made after it, both ways, and `=` agrees with `hash` (it did not, on
  0.20.1 either); the module's `Time now` still answers a `Timestamp`.

## 0.20.1 — 2026-12-31

The maintainer's decisions on the 0.20.0 open items. `String =` is symmetric
(S55); a value class is refused by dispatch, and the generic `basicNew` runs the
instructions of 0.19.3 again; a `NumericInterval` is born immutable; the holes
S56 to S59 are closed; `String basicNew` answers `''` (S60) and `basicNew` of
the kernel classes born immutable answers their empty form by every route
(S61); rulings 2a, 4a and 5a are recorded.

### Documentation

- Maintainer rulings of 2026-12-31 on the 0.20.0 open items. Criterion 5 of the
  0.20.0 addendum (§6.2) is read as "no mutable per `Association`":
  `associations` answers a mutable `Array` and `associationsDo:` makes none
  (STATUS D77). The extra cycles per read and send of 0.20.0 are recorded as an
  informational, unexplained item for a later performance track (STATUS
  P-0.20.0-1). The four `conformance-allow.txt` justifications for
  `ValueClass.cpp` are approved as false positives. The entries of that file
  follow the lines 0.20.1 moved.

### Fixed

- `String =` answers `false`, and `~=` `true`, for an argument that is neither
  a `String` nor a `Symbol`, instead of converting it: `'' = 7`, `'' = nil`,
  `'' = #()` and `'' = $a` were true, while their mirrors (`7 = ''`) were
  false (STATUS S55; also in 0.19.3). `'abc' = #abc` stays true. An audit of
  every primitive that reads an argument as a string found no other site that
  treats a non-string as the empty string: each one refuses it, or answers
  without reading it as text (`canUnderstand:` false, `lookupSelector:` nil,
  a default reason in the debugger).
  **Visible change:** an object that inherits from `String` without being a
  string cell has no content, and is now equal to itself only, from either
  side; its `asSymbol` signals an `Error` instead of answering nil. Since
  S60 (below) only `String newChild` makes one, and, on a program's
  subclass of `String`, a generated constant constructor and the
  class-side `signal:` of one composed with `Exception` (STATUS D81). Up to 0.20.0 `String newChild = String
  newChild` was true, so two of them were one key in a `Set` or a
  `Dictionary`; now it is false. Each still answers `isString` true, `size`
  0 and prints as `''` (LANGUAGE.md §12.4).
- `String basicNew` answers `''`, as `String new` does, by every route,
  a class-side extension method's `super basicNew` included (STATUS S60, the
  maintainer's decision of 2026-12-31), so it is `=` to every empty `String`
  and `asSymbol` and `,` work on it. **Visible change:** `basicNew` on
  `Symbol` and on a program's subclass of `String` or `Symbol` answers `''`
  too, a `String` (a string's class is always `String`, and protoST has no
  empty `Symbol`), where 0.20.0 answered a contentless instance of the
  class.
- `basicNew` of the six kernel classes whose own instances are born
  immutable (`Association`, `Interval`, `NumericInterval`, `ValueSequence`,
  `ValueMap`, `ValueSet`) answers their immutable empty form by every route
  (STATUS S61, the maintainer's option a of 2026-12-31): a class-side
  extension method's `super basicNew`, which skips the class's own
  `basicNew`, answered a mutable instance whose `instVarNamed:put:` wrote
  (since 0.20.0). These classes never hold an instance template now, so the
  generic allocator's cold path answers their empty form, and each class's
  own `basicNew` answers the same one. No test is added to the warm path of
  an ordinary class; `births.st basicnew` measures a small shift of about
  +3 instructions per iteration on about 2 356 (+2.4 to +3.2 by the median
  of 6 rounds, `assoc-sub` +2.8 to +4.3), within the ±5 target. A program's subclass of
  one stays mutable. `newChild` on `Association`, `Interval` and
  `NumericInterval` still answers an ordinary mutable child, recorded as the
  deviation STATUS D81: a class declaration sends it to the superclass.
- A kernel class whose instances are born immutable (the six above, and
  `String` and `Symbol`), given `Exception` behaviour with `addBehavior:
  Error`, no longer makes a writable instance through the class-side
  `signal` and `signal:`: they signal `Association makes only immutable
  instances: signal and a constant constructor, which fill a new instance,
  make none` (STATUS S64; since 0.20.0).
- A kernel object born immutable has no writable copy (STATUS S59; since
  0.20.0 for `Association`, the integer `Interval` and the value
  collections, and for `NumericInterval`, immutable since this release). A
  super send from a program's extension method skips the class's own
  `shallowCopy` and `deepCopy`: `Object`'s `shallowCopy` now answers the
  immutable receiver itself, and `Object`'s `deepCopy` and the private
  `__copyWithInstVarValues:` answer another immutable `NumericInterval` built
  as `from:to:by:` builds it (a zero step is refused), or the receiver for a
  class that declares no instance variable. Up to 0.20.0 each answered a
  writable copy. A mutable instance of such a class keeps its ordinary
  copies.
- A value has no mutable copy: an instance-side `super shallowCopy` in a
  method of a value class's ordinary superclass answers the value itself
  instead of a writable copy, and `super deepCopy` there answers a new value
  built through the constructor, as the value's own `deepCopy` does, instead
  of a writable copy (STATUS S56; since 0.20.0).
- A value class composed with Exception behaviour (`uses: {Exception}` or
  `addBehavior: Error`) is no longer instantiated by the class-side `signal`
  and `signal:`, which made a mutable value (STATUS S57; since 0.20.0).
- The class a textual `valueSubclass:` declaration builds makes no instance
  and is no superclass or mixin until its declaration completes; an instance
  made of it before survived as a mutable instance of the value class (STATUS
  S58; since 0.20.0, reachable through the compiler-emitted
  `__valueSubclassNamed:`).

### Changed

- **A `NumericInterval` is born immutable** (maintainer decision 3b on the
  0.20.0 open items; addendum §5.5), as the integer `Interval` is since
  0.20.0. The ranges the native `Interval` cannot hold (empty or
  single-element, an inexact stride, Float, Fraction or LargeInteger bounds),
  their `copy` and `shallowCopy` (another `NumericInterval`) and
  `NumericInterval basicNew` make no mutable object: built in a method from
  non-literal bounds and read once by `size`, 10 000 evaluations of `1 to: 0`,
  `1 to: 1`, `1 to: 10 by: 4` and `0.0 to: 1.0 by: 0.25` make 0 mutable
  births each (construction: the Fraction arithmetic of a Fraction range's
  `size` and elements still makes mutable `Fraction`s), against 10 000, 10 000, 20 000 and 10 000 in 0.20.0 (the
  second birth of `1 to: 10 by: 4` was the `Fraction` 9/4 its `size` made;
  `size` now divides integer bounds with `//`). Answers as a collection are
  unchanged (conformance `numeric-interval-collection-pins.st`). Visible
  change, the same accepted exception to "no visible change" as the integer
  `Interval`'s: `instVarNamed:put:` on a `NumericInterval`, which wrote the
  variable up to 0.20.0, signals `ModificationForbidden`, and so does
  `setFrom:to:by:` on `NumericInterval basicNew`. An instance of a program's
  subclass of `NumericInterval` stays an ordinary mutable object.

### Performance

- The generic `basicNew` of an ordinary class runs no value-class test again
  (maintainer decision 1b on the 0.20.0 open items): 0.20.0's per-call
  own-attribute read (+461 instructions per `basicNew`, the figure of the
  0.20.0 release report `benchmarks/reports/2026-12-30-release-0.20.0-values.md`,
  open item 1) is gone, and the
  instruction count of `births.st basicnew` per iteration is that of 0.19.3
  once the loop's own change is taken out. A value class is still refused on
  every route: a send finds the refusals bound on its metaclass, and a
  class-side super send that skips them reaches an allocator that refuses
  it, because a value class never holds the instance template `basicNew`
  clones (its births use a template cached apart). `newChild` keeps a
  cheaper per-call test (the mark read alone, about 355 fewer instructions
  per call than 0.20.0).
- One cost is added: the generic `shallowCopy` (and so `copy` of an object
  without a `shallowCopy` of its own) reads the value-class mark of the
  receiver's class on every call, so that a value, or a kernel object born
  immutable, answers itself (STATUS S56, S59): +150 to +170 instructions on
  about 6 700 against 0.20.0 (+2.3 to +2.6 % across the 0.20.1
  measurements), of which S59's widening of the same read is about 12. Only
  a receiver whose class owns the mark is asked about its cell.

## 0.20.0 — 2026-12-31

Explicit state II: value classes, immutable value collections and fewer hidden
mutables. **Requires protoCore 3.6.1** and **protoIO 0.8.0** at build time,
both unchanged; protoCore 3.7.2 is recommended. **Breaking:** literal arrays
are read-only, `Association`s are values, `setInstVar:from:to:` is removed and
`ValueSequence`, `ValueMap` and `ValueSet` are new globals.

### Added

- **Range replacement on sequenceable collections** (`docs/LANGUAGE.md`
  §9.4.1): `replaceFrom:to:with:` and `replaceFrom:to:with:startingAt:` on
  `Array` and `OrderedCollection`, and `copyReplaceFrom:to:with:` on those and
  on `ValueSequence`. Each send builds one new store from protoCore slices; the
  replacement must be a sequence. Literal arrays, `SortedCollection`s and
  `ValueSequence`s refuse the two writers.
- **Private diagnostics that count mutables**, for tests and benchmarks:
  `Smalltalk __mutableBirthCount` (mutable births, written or not) and
  `Smalltalk __mutableHandleCount` (entries in protoCore's mutable table; -1
  when the scan was truncated). See `docs/debugging.md`, Counting mutables.
- **Value-class declarations** (`docs/LANGUAGE.md` §4.14.1, STATUS D74):
  `Object valueSubclass: #Span instanceVariableNames: 'low high'`, with
  `derivedNames:` for the fields `initialize` computes, in the textual form
  and as messages (`valueSubclass:`, `…instanceVariableNames:`,
  `…instanceVariableNames:derivedNames:`, `…instanceVariableNames:uses:`).
  `isValueClass` answers whether a class is one, and `instVarModifierOf:`
  answers `#field` for its fields. The declaration is checked before
  anything is recorded: a superclass with instance variables (V1) or a
  native representation (V18), a mixin with instance variables (V2),
  `subclass:` on a value class (V3), a modifier clause (V4, compile error),
  a field whose generated selector collides or hides an `Object` selector
  (V7), `derivedNames:` on `subclass:` (V19, compile error) and a
  redeclaration that changes the kind of a class (V20).
- **Values are born from their generated constructor** (`docs/LANGUAGE.md`
  §4.14.2): `Pt x: 1 y: 2` answers one immutable object, made in one step on
  the class's instance template, with no mutable object created. Each field
  has a reader, which a method on the class overrides. `new` (unless it is
  the constructor of a class without non-derived fields), `new:`,
  `basicNew`, `basicNew:` and `newChild` are refused (V5), an inherited
  constructor sent to a value subclass is refused (V6), and the constructor
  cannot be redefined (V8).
- **Value updates, equality and copies** (`docs/LANGUAGE.md` §4.14.5,
  §4.14.6): `p withX: 3` answers a new value with one field replaced, and
  `b withAll: { #low -> 5. #high -> 10 }` (or a `Dictionary`) several in one
  birth, validated once; both run the class's initializers again, answer the
  receiver when nothing changes and make no mutable object. A `withAll:` key
  that names no field (V14), a derived field (V15) or a field twice (V16),
  and a malformed argument (V17) signal `InvalidArgument` before anything
  runs. `withX:` and `withAll:` cannot be redefined (V8). `=` and `hash`
  compare the non-derived fields; `copy` and `shallowCopy` answer the
  receiver, and `deepCopy` builds a new value through the constructor.
- **Pre-birth `initialize` for value classes** (`docs/LANGUAGE.md` §4.14.3,
  §4.14.4): a value class's `initialize` validates and derives fields before
  the value is born. Its fields are temporaries it may read and assign; the
  initializers of the chain run automatically, root class first; a `^` ends
  only that initializer; an exception means nothing is born. `self`, `super`
  and `thisContext` in it are compile errors (V10), sending `initialize` to a
  value signals an `Error` (V11), an `initialize` for a value class the
  compiler could not identify is refused at install (V9), and assigning a
  field anywhere else is a compile or install error (V12). New opcode
  `RETURN_FIELDS` (66, `docs/VM.md` Example 21).
- **Every run-time write to a value is refused** (`docs/LANGUAGE.md`
  §4.14.7): a store opcode, `instVarNamed:put:`, `instVarAt:put:`,
  `compareAndSet:from:to:` and `update:with:` on a value signal
  `ModificationForbidden` with
  `Pt is a value class: its field 'x' is fixed at birth; nothing was written`
  (V13), and write nothing. The CAS messages never answer `false` on a value.
  Reflection on value classes (§4.14.7): `isValueClass`,
  `instVarModifierOf:` answering `#field`, `instVarIsSet:` on fields;
  `selectors` and `includesSelector:` list the class's own methods, not the
  readers, `=` and `hash` of its hidden parent, and `lookupSelector:`
  answers the value class asked.
- **`ValueSequence`, an immutable sequence** (`docs/LANGUAGE.md` §9.10,
  §9.11.1, STATUS D75): `ValueSequence with: 1 with: 2` (up to eight
  `with:`), `new`, `new:`, `new:withAll:` and `withAll:` build one; `with:`,
  `withFirst:`, `withAt:put:`, `withAt:insert:`, `withoutAt:`,
  `withoutFirst`, `withoutLast`, `withoutFrom:to:`, `without:`, `withAll:`,
  `,` and `copyFrom:to:` answer a new one, or the receiver when nothing
  changes, and make no mutable object. Its in-place mutators (`at:put:`,
  `add:`, `removeFirst`, `sort` …) signal `ModificationForbidden` naming the
  update to use (VC1). `collect:`, `select:`, `reject:` and `,` answer a
  `ValueSequence`. `asValueSequence` (any collection; an `Array` or
  `OrderedCollection` shares its snapshot) and `asArray` /
  `asOrderedCollection` of a `ValueSequence` convert without copying
  elements; a `String` converts to its characters. A collection without a
  native store (a program's `Collection` subclass) is refused with
  `InvalidArgument` naming `asArray` as the way out (VC6). `subclass:` and
  `valueSubclass:` on it signal VC2.
- **`ValueMap` and `ValueSet`, immutable hashed collections**
  (`docs/LANGUAGE.md` §9.11.2–§9.11.5, STATUS D75): `ValueMap new`,
  `withAll:` (a `Dictionary`, a `ValueMap` or `Association`s) and `with:`;
  `withAt:put:`, `withoutKey:` and `withAll:` answer a new map, or the
  receiver when nothing changes. `ValueSet new`, `with:` (up to eight) and
  `withAll:`; `with:`, `without:`, `withAll:`, `union:`, `intersection:`
  and `difference:` answer a new set. None makes a mutable object. Their
  in-place mutators (`at:put:`, `removeKey:`, `add:`, `remove:` …) signal
  `ModificationForbidden` naming the update to use (VC1); a `withAll:`
  element that is not an `Association` is refused with `InvalidArgument`
  (VC3). `=` compares entries; `hash` agrees with it whatever the insertion
  order. `collect:` and `select:` answer a `ValueSet` from a `ValueSet` and a
  `ValueSequence` of values from a `ValueMap`. `asValueMap` / `asDictionary`
  and `asValueSet` / `asSet` convert without copying entries. A value
  class's `withAll:` takes a `ValueMap`.
- **The value literal `#{ ... }`** (D78, `docs/LANGUAGE.md` §2.9, §9.11.1,
  approved by the maintainer): `#{ x. x + 1 }` evaluates its elements as a
  brace does and answers a `ValueSequence` in one immutable birth (new
  opcode `MAKE_VALUE_SEQUENCE`, 69), with no mutable `Array` first; `#{ }`
  is the empty sequence, and the literal nests and holds literal arrays,
  braces and associations (`#{ 'k' -> v }` makes no mutable at all). Its
  mutators are refused as any `ValueSequence`'s (VC1). A brace `{ ... }`
  still answers a mutable `Array`. `#{` was a malformed-symbol error
  before, so no program changes meaning.
- **MessagePack encodes value collections** (`docs/LANGUAGE.md` §12.12.3):
  `MessagePack encode:` writes a `ValueSequence` as an array and a
  `ValueMap` as a map, the same bytes as the `Array` and the `Dictionary`
  with the same contents. Decoding is unchanged (`Array`, `Dictionary`).
- **Values and value collections cross actors without a proxy**
  (`docs/LANGUAGE.md` §4.14.8, §9.11.6): five new `tsan`-labelled
  conformance programs share values and value collections between actors,
  update a `ValueMap` held in an atomic variable from 8 actors without
  losing an entry, and build and read values while the collector runs
  (collections measured with `PROTOCORE_HEAP_TRACE=1`); all pass under
  ThreadSanitizer with no report.

### Changed

- **New globals `ValueSequence`, `ValueMap` and `ValueSet`.** A program that
  declares a class of one of those names now meets the kernel class:
  `Object subclass: #ValueSequence` signals `ValueSequence cannot be
  subclassed; hold one in a field of a value class instead` (`ValueMap` and
  `ValueSet` alike). Rename the class.

- **`instVarNamed:put:` on an integer `Interval` is refused** (addendum §5.5,
  C4; `docs/LANGUAGE.md` §9.5). Up to 0.19.3 `(1 to: 5) instVarNamed: 'zork'
  put: 9` (any name, and the variables of a redeclared `Interval`) wrote the
  object; the `Interval` is now immutable, so it signals
  `ModificationForbidden`: `instVarNamed:put: cannot write the instance
  variable 'zork' of an Interval: the receiver is immutable; nothing was
  written`. `instVarNamed:` still reads.
- **Literal arrays are read-only** (D76, `docs/LANGUAGE.md` §2.9, approved
  by the maintainer). `#( ... )`, nested literals included, now answers an
  `Array` born immutable (new opcode `MAKE_LITERAL_ARRAY`, 68), which makes no
  mutable object; `at:put:`, `sort`, `sort:`, `replaceFrom:to:with:` and
  `replaceFrom:to:with:startingAt:` on it signal
  `ModificationForbidden`: `a literal Array is read-only: at:put: cannot
  change it; send copy for a writable Array` (the selector varies: it names
  the message sent). Before, each evaluation built a
  fresh mutable `Array` and a write into it was silently lost at the next
  evaluation. Every read, `=`, `hash`, printing and `class` are unchanged,
  and `copy`, `collect:`, `select:`, `,`, `asArray` and `sorted` answer
  writable `Array`s. **Breaking** for code that writes into a literal
  (`buf := #(0 0 0). buf at: 1 put: x`): write `#(0 0 0) copy` or a brace
  `{0. 0. 0}`. Every collection write site now compares the answer of its
  write with the receiver (one pointer comparison; reads unchanged), so no
  write into an immutable collection is lost silently.

- **`Association`s are values** (D77, `docs/LANGUAGE.md` §9.9, approved by
  the maintainer). Every `Association` the kernel makes (`->`,
  `Association key:value:`, `Association new`, `Association basicNew`,
  `associations`, `associationsDo:`, the MessagePack decoder) is born
  immutable in one write and makes no mutable object; `copy` and
  `shallowCopy` answer the receiver and `deepCopy` a new value. New
  `withKey:` and `withValue:` answer a new `Association`. `key:`, `value:` and `key:value:` on one signal
  `ModificationForbidden`: `an Association is a value: value: cannot change
  it; answer a new one with withValue:` (`withKey:` for `key:`, `->` for
  `key:value:`), and write nothing. `key`, `value`, `=`, `hash`, printing and
  every `Dictionary` operation are unchanged: protoST's `Dictionary` never
  held its associations, so a write into one never reached it. A user
  subclass of `Association` made with `new` is still an ordinary mutable
  instance and keeps writing. **Breaking** for code that writes into an
  `Association` (`a value: 3`): write `a := a withValue: 3`, or a new `->`.
  `key:value:` on a user subclass now writes both attributes at once and no
  longer sends `key:` and `value:`, as Pharo's `key:value:` assigns both
  directly.

- `derivedNames:` and `valueSubclass:` in a class declaration are no longer
  parse errors (`unknown keyword in class declaration`), and a top-level
  statement whose receiver is followed by `valueSubclass:` starts a class
  declaration, as `subclass:` does. A method body ends at such a line.

### Removed

- **`setInstVar:from:to:`** (D63, closed), deprecated since 0.17.0: a send is
  now `MessageNotUnderstood`. Use `compareAndSet:from:to:`. Warning W1 and
  its CLI test `cli_setinstvar_deprecation` are retired; conformance 85
  (`setinstvar-alias`) is replaced by 86 (`setinstvar-removed`).

### Fixed

- The collection primitives no longer read a `NumericInterval` (Float or
  Fraction bounds, or an empty interval) as empty: `#(1) , (0.5 to: 2)`
  answers `#(1 0.5 1.5)`, and `withAll:` and `addAll:` take its elements
  (STATUS S52). The class object `Interval` is refused as any other
  non-collection argument.
- A collection class object is no longer read as an empty collection:
  `#(1) , Array`, `ValueSequence withAll: Array`, a value's `withAll: Array`,
  `Float fsum: Array` and `MessagePack encode: Array` signal their usual
  refusal. An interval whose `size` is not an Integer is
  refused instead of recursing (STATUS S53).
- A method or block temporary spelled like one of the compiler's hidden
  frame slots (`__deopt_box__`, `__deopt_scope__`, `__cascade_tmp_3`,
  `__td_i_4`, `__nn_3`, `__bt_3`, `__dy_coll_4`, ...) is its own variable:
  it used to share the hidden slot, so a de-optimised conditional, a
  cascade, an inlined `to:do:` or `ifNotNil:`, an inlined block's
  temporaries or `doYielding:` overwrote it or read it (STATUS S54, also in
  0.19.3).
- Found by the final review of this release, before it shipped:
  - `ValueMap withAll:` and a value's `withAll:` kept the key and value
    pairs read from the argument's `Association`s as raw pointers while user
    code ran (`=`, `hash`, a pre-birth `initialize`). A user subclass of
    `Association` is mutable (D77), so that code could empty one and a
    collection free its old value: under `PROTOCORE_HEAP_LIMIT_CELLS` both
    crashed (the value case when split into REPL inputs, CLI test
    `cli_repl_value_withall_pairs_gc`). The pairs are now gathered into one pinned
    immutable list before any user code runs.
  - `reversed`, `reverse`, `with:collect:`, `withIndexCollect:`, `sorted`
    and `sorted:` of a `ValueSequence` answered a mutable `Array` (built
    through an `OrderedCollection`); they answer a `ValueSequence` and make
    no mutable. `reversed` of an `Array` or an `Interval` still answers an
    `Array`. `withIndexCollect:` (and so `with:collect:`) of a `ValueSequence`
    with an argument that is not a block now signals `Error: a block was
    expected here, but the argument is not a block`, as `sorted:` does,
    where it signalled `MessageNotUnderstood: value:value:`.
  - `ValueSequence newChild` (and `ValueMap`, `ValueSet`) answered a mutable
    child of the kernel class; it signals VC2, as subclassing one does.
  - The private, compiler-emitted `__declareValueClass:fields:derived:`
    converted an existing mutable class, live mutable instances included,
    into a value class; it now declares only a class a value-class
    declaration built, or redeclares a value class.
  - `sort:` and `sort` on a literal `Array` ran the comparison block before
    refusing; the refusal comes first.
  - A declaration checks the `withX:` of every field against a user's
    method (V8), inherited fields included, so a subclass's `withW:` written
    before its superclass gained `w` no longer shadows the generated update.
  - With a debugger attached, the `Association` subclass `new` sends an
    empty `initialize` too, so a breakpoint in it is hit, as with the
    frame-free `new`.
  - A pre-birth `initialize` installed as the `initialize` of another value
    class with the same fields (through the private `__installMethod:as:`)
    is refused.
  - An empty modifier clause on `valueSubclass:` (`atomicNames: ''`) and an
    empty `derivedNames: ''` on `subclass:` are refused (V4, V19): the
    clause, not its names, is what is refused.
  - V9 for an `initialize` compiled for other fields (a later declaration
    of the class in the same module) names both field lists.
  - `ValueSequence withAll:`, `withAll:` and `,` take a `ByteArray`, as
    `Array withAll:` does; `ValueSet union:` names `union:` in its refusal;
    `ValueMap copyWith: anAssociation` answers the map with that entry
    (it named `add:`); the class object `Association` is not taken for an
    `Association` (V17, VC3); an `Interval` that does not understand `at:`
    is refused rather than read as nils.
  - `Smalltalk __mutableBirthCount` answers protoCore's raw counter: only
    differences of two readings mean anything (as every caller uses it). The
    runtime no longer copies protoCore's internal layout of a mutable
    reference.
  - A value birth no longer interns the construction-cache key or builds the
    class name unless it fails, and `withX:` compares field keys by spelling
    instead of interning one per call.

### Performance

Counted in protoCore cells (`ProtoContext::allocatedCellsCount`, unit case
`ValueCollections: cells per operation`), not timed; the full table is in
`docs/LANGUAGE.md` §9.11.

- **A value costs its data and one object, and no mutable.** The birth of a
  value-collection object from its template is 1 cell (`ValueSequence new`
  is 2 with its empty list); a value-class birth is 1 cell with 2 fields and
  2 with 6. On 10 000 elements, `withAt:put:` allocates 8 cells, `with:` 3,
  `withoutAt:` 13 and `ValueMap withAt:put:` of a new key 19; an update
  that changes nothing allocates none, and `asValueSequence` of an `Array`
  one. Ten thousand values held in a `ValueSequence` and a `ValueMap` of
  ten thousand entries make no mutable and add no entry to protoCore's
  global mutable table, within a slack of 16 (measured 0; conformance
  `values-no-mutable-entries.st`), where ten thousand ordinary objects make
  ten thousand mutables and table entries.
- **Closure environments of read-only captures are immutable** (addendum
  §5.2, C1; `docs/VM.md` §1.4, example 22). A method or block whose captured
  variables are never assigned once a block reads them (arguments, and
  temporaries assigned only before the first such block, outside loops that
  make it) keeps them in frame locals and builds one immutable environment
  per activation with the new opcode `SEAL_CAPTURED` (67), instead of a
  mutable dict and one write per variable (`MAKE_CAPTURED`,
  `DEFINE_CAPTURED`). Any other scope compiles exactly as before. Ten
  thousand calls of `m: x in: coll  ^ coll detect: [:e | e = x] ifNone:
  [nil]` make no mutable, within a slack of 16 (conformance
  `sealed-capture-no-mutable.st`). In the protoBaseST commit of addendum
  §1.1 (`count_mutables.st`, 2 measured commits after 20, references drawn
  per commit; Task 12, sealed environments alone), captured environments fall from 1,895 (0.19.3) to 345, and
  all references from 5,621 to 4,027 (repeat runs: 1,894 to 369, 5,619 to
  4,290).
- **Integer `Interval`s are born immutable** (addendum §5.5, C4). The native
  `Interval` that `to:` and `to:by:` answer for SmallInteger bounds (at least
  two elements, a stop the stride reaches), its `copy` and `shallowCopy`, and
  `Interval basicNew` make no mutable object (conformance
  `interval-no-mutable.st`, `interval-copy-is-value.st`). The other intervals
  (`NumericInterval`) stay ordinary mutable objects. One visible change, listed
  under Changed.
- **`basicNew` is 18 to 23 % slower than in 0.19.3, and `new` on an
  `Association` subclass 1.16 to 1.29 times 0.19.3's.** Both had been worse
  earlier in this cycle. The value-class refusal in the `basicNew` and
  `newChild` primitives interned its mark's name on every call (about 480
  cycles; `Point x:y:` was 12 % slower); it now reads a symbol interned once
  at bootstrap, and what remains is the refusal's own read: +461
  instructions and about +200 to +245 cycles per `basicNew` (+18 to +23 %),
  `Point x:y:` +3 to +6 %. `Association new` is a class-side primitive, as
  its `basicNew` is; a Smalltalk `new` with `super new` had cost a subclass
  4.9 times 0.19.3's birth. For a user subclass the primitive resolves
  `basicNew` and `initialize` by lookup, as the frame-free `new` does: a
  `basicNew` the subclass defines is sent, and `initialize` is sent unless
  the method found is `^ self`. A birth is about 1 470 cycles against
  0.19.3's 1 190 (×1.16 to ×1.29 per round, ×1.23 on average). Figures in
  `benchmarks/reports/2026-12-30-release-0.20.0-values.md` §8 and §9.

- **The value churn gate passes** (`benchmarks/value_churn_gate.py`, report
  `benchmarks/reports/2026-12-30-release-0.20.0-values.md`, DEV12, against
  0.19.3 on protoCore 3.7.2). Time of a fixed batch of allocations after
  rounds of 500 000 updates, last rounds over first: the mutable baseline
  (`(Array new: 2) at: 1 put:`) grows by 1.63 to 1.84 times; updates of a
  `ValueSequence`, a value class (birth and `withX:`) and a `ValueMap` stay
  between 0.85 and 1.02, with 0 mutable births.
- **The inventory transaction of protoBaseST** (not changed, no value class
  declared yet) goes from 5,711 to 3,320 mutable births per commit (second
  run 5,765 to 3,365), 42 % fewer: captured environments -81 %, array
  literals and braces -51 %, `Association`s and integer `Interval`s to 0.
- **The plain path** (`perf stat` cycles, startup subtracted): `instances.st`
  and `vm_ops.st` are unchanged in total; startup is 4.9 to 5.5 % slower (the
  kernel grew); `attr_lookup` is 4 % slower and a hand-written reader 10 to
  12 % slower with fewer instructions, **unexplained** (instruction-cache,
  iTLB and branch misses are ruled out). `micro/closures.st` runs in 0.67 of
  the cycles, which is not the sealed environments' effect alone: its mutable
  control speeds up as much, for a cause not identified.
- **Value classes cost** (cycles per iteration): a birth without
  `initialize` 2 436, about 0.4 of an ordinary constructor; an `initialize`
  adds about 1 200 (a nested engine per birth); a generated reader is about
  16 % slower than a hand-written one (it pushes a frame).
- **Not covered:** `d associations` still makes one mutable per call (the
  answered `Array`; its `Association`s are values), and integer ranges that
  are empty, hold one element or have a stride that misses the stop remain
  mutable `NumericInterval`s (10 000 to 20 000 births per 10 000
  evaluations).

### Tests

- `ctest` registers 1918 cases when protoCore's example geometry module is not
  built (1694 for 0.19.3 the same way), all passing on 2026-12-30 against
  protoCore 3.7.2 and protoIO 0.8.0, and against the floor protoCore 3.6.1
  (1917 passed, 1 skipped for want of a sibling protoIO checkout). New conformance directories:
  `18-value-collections/` and the explicit state II programs of
  `16-explicit-state/`. The concurrency programs, including the sealed closure
  environments and the values shared between actors, pass under
  ThreadSanitizer.

### Documentation

- **The tutorial teaches values.** Chapter 11 gains §11.5, "Values,
  versions and retries": what a value is and why protoST has no freeze, a
  `Bounds` value class, a `Sensor` holding a `Track` value (a `Bounds` and a
  reading count) in an atomic variable and a
  stock index held as a `ValueMap`, both updated by four actors at once, the
  one pattern from the attribute to the commit, and the habits that make
  objects a program does not need: a brace where `#{ … }` would do and a
  captured temporary assigned after its closure, whose mutables a runnable
  script counts (1,000 against 0 each), `associationsDo:` where
  `keysAndValuesDo:` will do (an extra `Association` per entry, not a
  mutable, explained rather than measured), and a value holding a mutable
  collection (a runnable script shows its `=` changing). Chapter 8 gains §8.10, "Value collections";
  chapter 3 the read-only literal and the `#{ … }` literal; chapter 14 the
  deviations D74-D78.
- `docs/LANGUAGE.md`: §4.14 is complete; §6.3 states the sealing rule per
  scope first; §2.9 notes that an out-of-range write into a literal reports
  `SubscriptOutOfBounds`; §8.1, §10.9 (the pattern table's invariant row
  with value collections), §12.1, §12.8 and the deviation summary §14 cover
  the release. STATUS D74 and D75 are final, and the *Implemented* list has
  the release's entries. The addendum's print example for `ValueMap`, its
  list of refused literal writers and its VC3 row match the implementation.
- **VS Code:** the TextMate grammar highlights the byte-array literal
  `#[ … ]` and the value literal `#{ … }`, braces included nested ones
  (before, `#[` and `#{` were a stray `#` followed by block or brace
  punctuation).

### Follow-up

- **protoBaseST's migration to values** (its own release). Values are fixed at
  birth: there is no post-birth write-once field and no `lazyNames:`
  (maintainer, addendum §11 answer 1). Its atoms become value classes by
  drawing their oid at construction and keeping the saved state and the memo
  in a commit-level or space-level map.
- **protoBaseST and read-only literals (D76).** The literal-array refusal was
  run against protoBaseST's own programs (commit 43d9427, from a copy): 594
  `.st` files of `tests/` (less `tests/audit` and `tests/interop`) and
  `examples/`, sequentially, with a per-file timeout (90 s, then 20 s).
  None signalled `a literal Array is read-only`; 45 files did not finish in
  the timeout and the `.sh` tests (the Python interop, the ERP and model
  database runners) were not run, so a write into a literal on those paths
  is not excluded. protoBaseST is not changed by this release.

- **protoBaseST and Associations as values (D77).** The same run against
  protoBaseST ea6d88b (597 `.st` files, from a copy; files that timed out at
  20 s and not in the D76 run were re-run with up to 170 s and answered as
  before) found two programs that write into an `Association` and now
  signal `an Association is a value: value: cannot change it; answer a new
  one with withValue:`: `tests/unit/registry_build.st:293`
  (`defs first value: …`, checking that a `PBChainLink`'s definitions
  cannot be changed through their associations) and
  `tests/unit/values_immutable.st:119` (`map associations first value: 5`,
  the same check on a `PBFrozenDict`). Both tests check that such a write
  does not reach the collection; they need to expect the refusal instead.
  No other program changed its exit status; the timeouts and the `.sh`
  tests are as for D76. protoBaseST is not changed by this release.

## 0.19.3 — 2026-12-28

Patch release: a leaner interpreter, with no API change. **Requires protoCore
3.6.1** and **protoIO 0.8.0** at build time, both unchanged; protoCore 3.7.2 is
recommended.

### Changed

- **The interpreter does less work around each operation.** The same
  operations written in C++ on protoCore showed how much of their cost was
  protoST's own. No language behaviour changes: every method is still looked
  up on every send. Instructions executed per operation, before and after
  (x86-64, GCC 15):

  | Operation | 0.19.2 | Now |
  |---|---|---|
  | iteration of an empty counting loop | 498 | 325 |
  | `j := i + 3` | 206 | 125 |
  | `j := x + 2.5` (Float) | 1285 | 839 |
  | `j := x < 2.5` (Float) | 1183 | 717 |
  | send of a method that answers `self` | 1185 | 765 |
  | send of a method with a body | 1468 | 1247 |
  | `Object new` | 3831 | 2189 |

  - The running frame's program counter and stack pointer stay in local
    variables between simple instructions, and each instruction's handler has
    its own indirect jump again (47 of them shared one).
  - A method that only answers `self`, an argument, an instance variable, nil
    or a Boolean runs without a frame, and so does the standard `new` of a
    class whose `initialize` does nothing.
  - `+ - *` and the comparisons compute on Floats directly while the class
    still answers them with the built-in primitive.
  - A closure's captured variables and home are looked up only when used.

  In Hernán Wilkinson's benchmark suite (three alternated runs, minimum):
  `fibonacci-30` 1.29 times faster, `float-series-2M` 1.28, `object-churn-2M`
  1.22, `integer-arithmetic-3M` 1.18; collections and instance-variable
  updates are unchanged within the noise.
- **Known cost:** signalling and handling an exception executes about 8 %
  more instructions (`exception-handling-100k`: 670 ms before, 733 ms now).
  The C++ unwinder searches `runLoop`'s table of call sites in order, and the
  new code layout puts the relevant one further along.
- **Debugger:** one attached while a program runs is noticed at the next send,
  return or loop back-edge instead of the next instruction.

### Acknowledgements

- Thanks again to **Hernán Wilkinson**: his comparison of protoST with Cuis
  Smalltalk
  ([protoCore-Cuis-Comparison](https://github.com/hernanwilkinson/protoCore-Cuis-Comparison))
  is what started this review of the interpreter's cost.

## 0.19.2 — 2026-12-28

Patch release: fast division of large Integers, with no API change.
**Requires protoCore 3.6.1** and **protoIO 0.8.0** at build time, both
unchanged. protoCore 3.7.2, released the same day, is recommended: it makes
creating and updating objects faster, and protoST needs no rebuild to use it.

### Changed

- **Division of large Integers uses protoCore's.** protoCore up to 2.5.0
  answered wrong quotients for divisors of 64 bits or more, and protoST
  divided such operands itself, bit by bit, with several big-integer
  operations per bit. protoCore has divided them with Knuth's Algorithm D
  since 2.10.0, below protoST's floor of 3.6.1, so the workaround
  (`IntegerDivision.h`) is removed. `//`, `\\`, `quo:`, `rem:`, `gcd:`,
  `lcm:`, modular inverses and hashes of large Integers use it, and with
  `gcd:` every `Fraction` operation on large terms: the exact sum of `1/n`
  for n up to 400 takes 43 ms instead of 13.5 s. New conformance
  tests: `largeint-division-crosscheck.st` (152 divisions against values
  computed by Python) and `fraction-long-sum.st`.
- **Test:** the allocation bound of the `IvarGroups` cells case no longer
  assumes protoCore's old shard count. The case constructs an object and sets
  its five variables with one publication each: 57.5 cells with protoCore
  3.7.1, 24.9 with 3.7.2.

### Acknowledgements

- Thanks to **Hernán Wilkinson**, whose independent comparison of protoST with
  Cuis Smalltalk
  ([protoCore-Cuis-Comparison](https://github.com/hernanwilkinson/protoCore-Cuis-Comparison))
  exposed the slow division through its `Fraction` workload, and the cost of
  writes that protoCore 3.7.2 reduces. The code of every
  benchmark is published, which made both reproducible.

## 0.19.1 — 2026-12-28

Patch release: two fixes, in `JSON parse:` and in `ensure:` / `sort:`, with no
API change. **Requires protoCore 3.6.1** and **protoIO 0.8.0** at build time,
both unchanged from 0.19.0. The `.deb` is built against protoCore 3.6.2 and
protoIO 0.8.0, and installs with protoCore 3.6.2 or later below 4.0 (3.7.x
included). `ctest` passes 1692 of 1692 cases (701 with the `tsan` label)
against protoCore 3.7.1 with its example geometry module, and 1689 of 1689
against the protoCore 3.6.2 and protoIO 0.8.0 packages in ubuntu:24.04 (the
two CPython interop cases skip there), measured 2026-12-28.

### Fixed

- **`JSON parse:` answers the correctly rounded `Float` of a number
  literal**, the one the same literal reads as in source and `String >>
  asNumber` answers, as Python's `json.loads` does. The parser assembled a
  `Float` with arithmetic (integer part, plus the fraction, times `10.0` once
  per exponent digit), which rounds at every step: `1.5e300` read as
  `1.5000000000000004e300`, `1e-300` as `9.999999999999999e-301`, and the
  subnormal `5e-324` as `0.0`; a `Float` that `JSON stringify:` wrote did
  not always read back as itself. The scanner still checks the grammar and
  then reads the literal's text with `asNumber`. Integers are unchanged.
  Reported by protoBaseST. An exponent now takes at most one sign, as RFC
  8259 has it: `1e+-5` was read as `1e-5`, and is now a parse error. New
  conformance tests: `json-parse-float-correctly-rounded.st`,
  `json-parse-float-roundtrip.st`, `json-invalid-exponent-two-signs.st`.
- **`ensure:` keeps the value of its receiver block alive while the cleanup
  block runs.** The primitive held that value in a C++ local, not in a GC
  root, while the cleanup ran; a cleanup that allocated enough to reach a
  collection could free it, and `ensure:` then answered a recycled cell (a
  wrong value, or a crash on the next send). It is now held by a
  `TransientPin`. Reported by protoBaseST, whose reproduction lost the value
  about 5 times in 100 under `PROTOCORE_HEAP_LIMIT_CELLS=300000`. The audit
  of the primitives that hold a value across a block or a send found one
  more: `sort:` kept the elements it sorts in a C++ array while the sort
  block ran, and a block that stored into the receiver left them reachable
  from nothing; it now pins the list they came from. `ifCurtailed:`,
  `on:do:`, the handler and `resume:` paths and the unwind carriers
  (non-local return, `return:`, `retry`) already pinned what they hold. The
  conformance runner reads an optional `"ENV: NAME=VALUE ..."` line after the
  directive, which sets variables for that program only. The entries are
  taken literally, and `14-io/runner-env-line-taken-literally.st` checks the
  runner (`tests/conformance/README.md`). New conformance tests, both run with a
  heap limit of 100,000 cells and failing 20 runs out of 20 before the fix:
  `ensure-keeps-result-alive-across-cleanup.st`,
  `sort-keeps-elements-alive-across-block.st`.
- **An `ensure:` cleanup runs once when it raises or returns after a normal
  exit.** The primitive ran the cleanup of a normal exit inside the C++ `try`
  that guards the receiver block. An unwind that left the cleanup itself (an
  Error that a handler outside returned from, an unhandled Error, a `^` in
  the cleanup) was therefore taken for an abnormal exit of the receiver
  block, and the cleanup ran a second time:
  `[[1] ensure: [n := n + 1. Error signal]] on: Error do: [:e | -1]` left
  `n = 2`. That matters to a cleanup with effects, such as protoBaseST's
  commit in an `ensure:` block. Only the receiver block runs inside the
  `try` now, and whatever leaves the cleanup propagates as it is. New
  conformance tests, one per exit path, each checking that the cleanup runs
  exactly once. These three failed before the fix:
  `ensure-raising-cleanup-runs-once.st`,
  `ensure-raising-cleanup-unhandled-runs-once.st` and
  `ensure-cleanup-with-non-local-return-runs-once.st`. These five already
  passed and guard the other paths:
  `ensure-cleanup-runs-once-on-normal-exit.st`,
  `ensure-cleanup-runs-once-on-error.st`,
  `ensure-cleanup-runs-once-on-resumed-error.st`,
  `ensure-cleanup-runs-once-on-resumed-error-in-cleanup.st` and
  `ensure-cleanup-runs-once-on-non-local-return.st`. Two more cover a cleanup
  that unwinds while an Error is already unwinding the receiver block: one
  raises, one returns with `^`. In both, the cleanup's own unwind replaces the
  one in flight and the cleanup runs once:
  `ensure-raising-cleanup-during-unwind-runs-once.st` and
  `ensure-cleanup-non-local-return-during-unwind-runs-once.st`. That path was
  already outside the `try`, so these two are regression guards; they have not
  been seen to fail.

## 0.19.0 — 2026-12-25

Minor release: `ScopedValue`. **Requires protoCore 3.6.1** and **protoIO
0.8.0** at build time, both unchanged from 0.18.0. The `.deb` is built against
protoCore 3.6.2 and protoIO 0.8.0, and installs with protoCore 3.6.2 or later
below 4.0 (3.7.x included). `ctest` passes 1676 of 1676 cases (700 with the
`tsan` label) against a protoCore 3.7.1 build tree, and 1673 of 1673 against
the protoCore 3.6.2 and protoIO 0.8.0 packages in ubuntu:24.04 (the two
CPython interop cases skip there), measured 2026-12-25.

### Added

- **`ScopedValue`, a binding for the dynamic extent of a block**, requested
  by protoBaseST (its `docs/decisions.md`, P4-73 and P4-74, "Proposals to
  protoST"): `aScopedValue value: anObject during: aBlock` binds the value
  for the extent of `aBlock` and ends the binding on every exit (a normal
  return, an unwind, a non-local return, `retry`); `aScopedValue value`
  answers the innermost binding or the default given by `ScopedValue
  default:`, without a signal, a lock or an allocation. A library can now
  know that it runs inside a scope its caller opened without an
  application's `on: Exception do:` seeing the question. A binding is
  visible exactly where a handler established at the same point would be
  eligible: a handler block sees the bindings of its `on:do:`, and another
  actor's message (also one run on the thread of an actor that waits inside
  a block), a Future callback, a foreign send and a debugger evaluation see
  none of the bindings below them. LANGUAGE.md §8.8, tutorial §7.6a, STATUS
  deviation D73 (the differences from Pharo's `DynamicVariable`); design in
  `docs/superpowers/specs/2026-12-24-dynamic-variables-design.md`.

### Fixed

- The deprecation warning of `setInstVar:from:to:` said that the message is
  removed in protoST 0.18.0, which still ships it. It now reads
  `protoST: warning: setInstVar:from:to: is deprecated since protoST 0.17.0; it will be removed in a later release; use compareAndSet:from:to:`.

### Documentation

- Corrected statements that `setInstVar:from:to:` is removed in 0.18.0: it is
  deprecated since 0.17.0 and still present in 0.18.0; removal is planned for a
  later release.
- Value classes (explicit state II) are no longer announced for 0.18.0; the
  explicit-state spec carries a dated note.

## 0.18.0 — 2026-12-23

Minor release. **Requires protoCore 3.6.1**, as 0.17.6 did, and **protoIO
0.8.0** at build time (the identity of an open file; 0.17.6 needed 0.7.1).
The `.deb` is built against protoCore 3.6.2 and protoIO 0.8.0, and installs
with protoCore 3.6.2 or later below 4.0 (3.7.x included). `ctest` passes
1652 of 1652 cases (690 with the `tsan` label) against a protoCore 3.7.1
build tree, and 1649 of 1649 against the protoCore 3.6.2 and protoIO 0.8.0
packages in ubuntu:24.04, measured 2026-12-23.

### Added

- **The identity of an open `BinaryFile`**, requested by protoBaseST
  (its `docs/proposals/2026-12-19-protost-open-file-identity.md`), for a
  program that checks a path and must read exactly the file the check
  allowed:
  - `#nonBlocking`, an option of `BinaryFile class >> open:options:`:
    `O_NONBLOCK | O_NOCTTY` on POSIX, so a FIFO with no writer, or a device,
    opens at once; accepted with no effect on Windows.
  - `BinaryFile >> stat`: the Array `FileReference >> stat` answers, read
    from the descriptor; `isFile` only for a regular file; `readable` and
    `writable` are the descriptor's access mode.
  - `BinaryFile >> realPath`: a `FileReference` on the path the system gives
    for the descriptor (Linux `/proc/self/fd`, macOS `F_GETPATH`, Windows
    `GetFinalPathNameByHandleW`), or `nil` when it cannot tell.
  - `BinaryFile >> isSameFileAs:`: whether a path names the open file (device
    and inode; volume serial number and file index on Windows).
  The system calls (in protoIO) were built and tested in protoIO's CI on
  Linux, Windows and macOS, and protoST's suite passes in CI on all three.

### Fixed

- **`String >> lines` was quadratic.** It sent `size` on every iteration
  and `copyFrom:to:` for every line, and both primitives decode the whole
  receiver: 80 KB of 40-character lines took 147.8 s. One scan with `at:`
  now finds the line ends and the empty lines, and a single `substrings:`
  call copies the non-empty lines: 48 ms for the same text, linear from
  10 KB to 80 KB, ASCII or not. `linesDo:` goes through `lines`.
  `FileReference >> lines` and `IOStream >> lines` read line by line and were
  already linear (5 ms at 80 KB).
- **`String >> size` and `copyFrom:to:` decoded the whole receiver on every
  call**, which made every kernel loop that sent them per character or per
  piece quadratic: `findString:startingAt:` (a copy at every position, after
  a whole-receiver `includesSubstring:` check), `occurrencesOfString:`,
  `splitOn:` (a copy per piece), `trimLeft` / `trimSeparators` / `trimmed`
  (`size` per leading separator) and a `ReadStream` on a String (`size` per
  `next`). `size` now answers protoCore's code-point count (O(1)),
  `copyFrom:to:` a rope slice (O(log n)), and `findString:startingAt:` is a
  primitive that reads the receiver in growing slices from the start index.
  From 5 KB to 20 KB of text, before -> after: `findString:startingAt:`
  106 -> 0 ms and 3259 -> 0 ms; `occurrencesOfString:` 106 -> 1 and
  3225 -> 4 ms; `splitOn:` (String, Character and Block) 121 -> 10 and
  3457 -> 33 ms; a `ReadStream` read to the end 213 -> 10 and 5231 -> 59 ms;
  `trimLeft` over 10 KB / 40 KB of separators 520 / 9456 -> 39 / 130 ms.
  The search reads a 64-character slice first and doubles it, so its cost
  follows the distance to the match: dense matches (`occurrencesOfString:
  'a'` over 40 KB of a's, 132 ms; `splitOn: ','` as fast as `splitOn: $,`)
  cost what a character scan costs.
  Behaviour changes: `findString:startingAt:` with a start below 1 now
  searches from 1, as Pharo does. Before, the answer depended on the text:
  `SubscriptOutOfBounds` when the pattern occurred in the receiver (the copy
  at index 0 failed), and 0 when it did not. `indexOf:startingAt:` is
  unchanged and still signals `SubscriptOutOfBounds` for a start below 1. A
  pattern that is not a String now signals `Error` naming
  `findString:startingAt:`. `copyFrom: 1 to: self size` now answers the
  receiver itself instead of an equal new String (`==` is true), as `copy`
  already did; Strings are immutable, so nothing can tell them apart but
  identity (`string-copy-whole-is-receiver`).

## 0.17.6 — 2026-12-12

Patch release. **Requires protoCore 3.6.1**, as 0.17.5 did, and protoIO 0.7.1
at build time. The `.deb` is built against protoCore 3.6.2 and installs with
3.6.2 or 3.7.0. No runtime change: the package installs the 2026-12-17 FAST
talk material and the documentation as corrected below.

protoCore 3.7.0 (2026-12-11) needs no change: 0.17.5
builds against it and `ctest` passes 1637 of 1637 cases (687 with the `tsan`
label), measured 2026-12-12 with a protoCore build tree. Built against an
installed protoCore package the suite registers 1634 cases, because the three
`umd/` tests need protoCore's example module; the 0.17.6 package build
(ubuntu:24.04, protoCore 3.6.2) passes 1634 of 1634.

### Benchmarks

- **0.17.5 re-measured on protoCore 3.7.0 against 3.6.2**, with an A/A
  control and an `-falign-functions=32` experiment: no change that clears the
  noise; the aligned build costs `fib` 5 %
  (`benchmarks/reports/2026-12-12-protocore-3.7.0.md`).
- **The actor benchmarks were re-measured in five rounds**, and message
  throughput is reported in messages per second (enqueue, drain, round trip,
  many producers), in the same report.
- **The mailbox benchmarks' output could not be read by their runner.** They
  printed their key-value lines with `printNl`, which quotes a String, so
  `run_mailbox_bench.sh` could not parse them; they now use `displayNl`, and
  the runner sets `LC_NUMERIC=C` so its `printf` reads decimal points under
  any locale.

### CI

- **Windows:** the ZIP check lists and extracts the archive with Python's
  `zipfile`; the windows-latest image no longer ships `unzip`.

### Documentation

- **README:** the Performance section gives the 2026-12-12 figures first and
  moves older measurements under "Earlier measurements"; the Status section is
  condensed, with the release history left to this file; the `.deb`'s
  protoCore range (3.6.2 or later below 4.0) is stated; the build
  instructions pin protoCore `v3.7.0` and protoIO `v0.7.1`.
- **Dates:** 0.16.0 is dated 2026-11-21 and 0.4.0 2026-09-29, the dates of
  their tags.

## 0.17.5 — 2026-12-04

Patch release. **Requires protoCore 3.6.1**, as 0.17.4 did, and protoIO 0.7.1
at build time. The `.deb` is built against protoCore 3.6.2. No runtime
change.

### Documentation

- **The 2026-12-17 FAST talk deck is rewritten**, in Spanish and English, so
  the package installs it under `/usr/share/protoST/talks`.
  - **Before.** 70 slides, with positioning and discussion slides between
    the technical parts.
  - **Now.** 30 talk slides plus a 24-slide appendix, in a technical and
    neutral register: each slide states a technical fact with its source.
    The discussion questions are in the speaker notes and the script. The
    script, workbook agendas and READMEs follow the new numbering; the PDFs
    are regenerated.
- **The talk installs 0.17.5.**

## 0.17.4 — 2026-12-03

Patch release. **Requires protoCore 3.6.1**, as 0.17.3 did, and protoIO 0.7.1
at build time. The `.deb` is built against protoCore 3.6.2. No runtime
change.

### Fixed

- **The demos of the 2026-10-15 FAST talk refused every protoST but 0.6.6.**
  - **Before.** `docs/talks/2026-10-15-fas/demos/run_demo.sh`, and through it
    `check_all.sh`, required `protost --version` to print exactly
    `protoST 0.6.6`, so they could not run from any later installed package.
  - **Now.** They accept 0.6.6 or later, compared in version order
    (`sort -V`). The four demos give the expected output 10 of 10 times with
    0.17.3 and with 0.17.4.

### Documentation

- **The 2026-12-17 talk installs 0.17.4.** Slide 4 now says that all four
  October demos run the same on 0.17.4.

## 0.17.3 — 2026-12-03

Patch release. **Requires protoCore 3.6.1**, as 0.17.2 did (the floor is
unchanged), and protoIO 0.7.1 at build time. The `.deb` is built against
protoCore 3.6.2. No API change; the fixes below change only cost and what
another thread can observe.

### Documentation

- **FAST talk of 2026-12-17, Spanish and English** (`docs/talks/2026-12-17-fas/`).
  The workshop planned for 2026-12-03 moved to 2026-12-17 and was rebuilt as
  one two-hour session. Ninety percent of it is protoST; protoBaseST gets a
  six-minute preview for a talk of its own.
  - **New parts I and II.** They draw protoCore's structures from the 3.6.2
    source: the cell and the tagged word, identity and value through the
    256-shard table, shared shapes and the transition table, the 4·6^d value
    tree, the write path, the RRB list, ropes and inline strings, hashed maps,
    and the perennial structures. Each Smalltalk class is mapped to the
    structure beneath it.
  - **Exercise 11** (`11-estructuras.st`) measures what part II draws.
  - **Files.** The deck in both languages (`deck.html`, `en/deck.html`), the
    PDFs, the workbook, the timed script, the hard questions, and the eleven
    exercises in both languages (`ejercicios/`, `en/exercises/`). Both runners
    pass on 0.17.2.
  - **Archive.** The combined protoST + protoBaseST material prepared for
    2026-12-03 moved unchanged to `docs/talks/2026-12-17-fas/combinada-2026-12-03/`.
- **Three findings from preparing the talk**, fixed below (#39, #40, #41).
  The talk now installs 0.17.3. Its deck, workbook and script say how 0.17.2
  behaved, and invite attendees to find the next finding.
  - **Exercise 11.** It also times 10,000 insertions in the middle: about
    8 ms on 0.17.3. A single insertion took 75 ms on 0.17.2.
  - **Installed copy.** The 0.17.3 package installs the talk's exercises
    under `/usr/share/protoST/talks/2026-12-17-fas/`.

### Fixed

- **`OrderedCollection>>add:beforeIndex:` and `removeAt:` run in O(log n)
  and publish one version (#39).**
  - **Before.** Both were kernel methods that shifted the tail through
    `removeLast` / `addLast:`. One insertion in the middle of 100,000
    elements took about 75 ms, and each insertion published about
    2·(size − index) intermediate versions, so another thread could see the
    collection shrink while an insertion was running.
  - **Now.** Both are primitives over protoCore's `ProtoList::insertAt` and
    `removeAt`.
  - **Test.** `09-collections/oc-insert-publishes-once.st` has one actor watch
    the size while another inserts.
- **`Dictionary` and `Set` publish the new map and the new size in one
  version (#40).**
  - **Before.** `setHashedData` made two `setAttribute` calls, so a reader
    could see the new map with the old size.
  - **Now.** It makes one protoCore `setAttributes` call.
  - **Test.** `09-collections/dictionary-publishes-map-and-size-together.st`.
- **Docs and comments now match the code (#41).**
  - SmallInteger is 54 bits signed, not 56.
  - Dictionary is a `ProtoMap`.
  - D32 describes the numeric hash correctly.
  - `Behavior`, `Class`, `Metaclass` and `ByteArray` exist.
  - A block is a `BlockClosure`.
  - Booleans and nil are re-pointed to protoST's prototypes.
  - protoCore's symbol table is process-wide and lock-free.

## 0.17.2 — 2026-11-25

Patch release. **Requires protoCore 3.6.1**, as 0.17.1 did (the floor is
unchanged), and protoIO 0.7.1 at build time. The `.deb` is built against
protoCore 3.6.2, as 0.17.1's was. No API or behaviour change besides the fix.

### Fixed

- **S51: on macOS arm64 a message sent to an actor could be left unrun, and a
  program waiting on its Future hung.** A sender pushes the message and then
  reads the actor's scheduling flag; if the flag said a wakeup was already
  marked, it returned without a compare-and-swap. The worker ending the actor's
  turn cleared that mark, checked the mailbox, found it empty and released the
  actor. Without a full fence on either side, arm64 let both reads see the old
  values, so the message stayed in the mailbox with nothing scheduled.
  `cli_actor_stress` hit it about once in 7,500 runs under load on GitHub's
  macOS runners. `schedule()` and `finishDrain()` now fence between their write
  and their read. x86 was not affected. PR #36.

## 0.17.1 — 2026-11-24

Patch release. **Requires protoCore 3.6.1**, as 0.17.0 did (the floor is
unchanged), and protoIO 0.7.1 at build time. CI now builds against protoCore
3.6.2 (tag `v3.6.2`), and the `.deb` is built against it: 3.6.2 makes adding
attributes to an object that already has more than 64 linear again (O(N^2)
since 3.6.1), with no API or ABI change.

### Fixed

- **S50: a program could hang at shutdown after growing the worker pool.**
  `~STRuntime` released every worker at once; each exiting thread runs
  protoCore's thread teardown, which submits its young generation under a
  process-wide spin lock with no backoff. With 256 workers under
  ThreadSanitizer on four CPUs the spinners made no progress for minutes, and
  the scheduled CI job timed out on `cli_nested_wait_progress` (run
  45420985532). The workers now leave one at a time: each waits at an exit
  gate, and `~STRuntime` releases one, joins it, then releases the next. The
  unit case `S50: workers leave one at a time at shutdown` checks that at most
  one worker is ever between leaving its loop and its join (structural, no
  timing). PR #33.
- **`--print-last` could lose its result.** The result was written to stdout
  and left in its buffer while the runtime shut down; a shutdown that was slow
  or killed discarded it. It is now flushed before `~STRuntime` runs.
- **`cli_actor_stress` reported a hang as "exited 0".** The script read `$?`
  after `if ! out=$(...)`, which is the negated status; a run that hit its
  15 s timeout looked like a clean exit. It now reports a timeout as a
  deadlock and any other failure with its real status.

## 0.17.0 — 2026-11-24

Explicit state I: instance-variable modifiers on mutable
classes, from the approved spec
`docs/superpowers/specs/2026-11-23-explicit-state-design.md` (the first row
of its §15). Value classes are 0.18.0. protoCore stays at 3.6.1 and protoIO
at 0.7.1, unchanged.

### Added

- **Instance-variable modifiers** (LANGUAGE.md §4.13, STATUS D60): the
  clauses `constantNames:`, `writeOnceNames:` and `atomicNames:` in the
  textual class declaration, in any order and each optional, and the message
  form `subclass:instanceVariableNames:constantNames:writeOnceNames:atomicNames:`.
  - **Constants** are assigned only in `initialize`, outside closures (a
    compile error elsewhere, and an install-time error for a method installed
    late), at most once (a second set signals `ModificationForbidden`), and
    must be set when `initialize` returns inside `new` or the generated
    constructor.
  - **The generated constructor:** a class with constants answers a
    class-side keyword constructor over them, inherited first
    (`Account number:owner:`), which writes them in one write group, sends
    `initialize` and runs the end-of-construction check. It cannot be
    redefined.
  - **The generated `new`:** a class with constants inherits a generated
    class-side `new`, held by a hidden parent of its metaclass, which runs
    `super new` (an ancestor's `new` included, such as `SortedCollection`'s)
    and then the end-of-construction check. Reflection does not show it
    (`Account class superclass` is `Object class`, `selectors` does not
    list it). A user class-side `new` overrides it: one that calls `super
    new` is checked, one written `^ self basicNew initialize` is not.
  - **Write-once variables:** `:=` is a CAS from nil; a write that finds the
    variable set is silent when the installed value is `=` to the written one,
    and signals `ModificationForbidden` otherwise.
  - **Atomic variables** cannot be assigned; they are written with the new
    `update:with:` (a CAS loop over a pure block) and
    `compareAndSet:from:to:`, both understood by every object. A wait inside
    an `update:with:` block, its handlers included, signals an `Error` (D61).
  - **Checked constant reads:** a read of an unset constant signals the new
    kernel class `UnsetConstantError` (with `receiver` and `variableName`;
    D62), on every read path. It is signalled through the class captured when
    the kernel loaded, and its name is reserved: a declaration under it,
    `Smalltalk at:put:`, a REPL assignment and `addBehavior:` on it are
    refused.
  - `instVarIsSet:` asks whether a declared variable is set without reading
    it; `Behavior >> instVarModifierOf:` answers a variable's modifier.
  - Reflection (`instVarNamed:put:`, `instVarAt:put:`), `copy`,
    `shallowCopy`, `deepCopy` and `inspect` (`<unset constant>`) honour the
    modifiers.
  - A redeclaration keeps the modifier of every variable it repeats. One
    that brings back a variable an earlier declaration dropped, with another
    modifier, is refused while an installed method of the class, or of a
    class that inherits it, was compiled for the old modifier (M1, M2 or M4,
    or a "was compiled when" text); the class keeps its previous declaration.
    The same holds from above: a declaration (or `addBehavior:`) that gives
    a class a constant, write-once or atomic variable is refused while a
    superclass or mixin that does not see it holds a method compiled when it
    declared that name itself.
- **Opcodes** `STORE_CONST_INSTVAR` (63), `STORE_ONCE_INSTVAR` (64) and
  `PUSH_CONST_INSTVAR` (65) (VM.md 2.3, 1.9 and example 20). Plain reads and
  stores keep their instructions.

### Changed

Behaviour changes for code that uses none of the new forms (spec §13.1):

- **An instance-variable assignment to an immutable receiver signals
  `ModificationForbidden`** (`STORE_INSTVAR` and the end of a write group),
  where it signalled a plain `Error`: same condition, now catchable by class.
  The text names the variable and the receiver, in the form every refused
  write to an immutable receiver now shares:
  `cannot assign to the instance variable 'x' of a BlockClosure: the receiver is immutable; nothing was written`
  (it was `instance variable assignment: the receiver is an immutable value; nothing was written`).
  `instVarNamed:put:` on a block says `instVarNamed:put: cannot write the
  instance variable 'x' of a BlockClosure: ...` instead of `instVarNamed:put:
  the receiver is an immutable value (a block or a method); nothing was
  written`.
- **A refused declaration no longer leaves a half-built class bound.** The
  `uses:` and message forms bind the class only after its variables are
  declared, so a declaration refused for a modifier conflict or a reserved
  name binds nothing.
- **The kernel `new` of `SortedCollection`, `WriteStream`, `Random` and
  `UUID` now sends `initialize` exactly once.** In 0.16.1 it sent it zero
  times, so a user subclass's `initialize` now runs under `new`; the kernel
  classes define none, so for them nothing changes. `Object class >> new`
  itself is unchanged from 0.16.1 and checks nothing: the
  end-of-construction check of a class with constants is in that class's
  generated `new`.
- **`SortedCollection new` and `Random new` no longer go through the
  class-side `sortBlock:` / `seed:`.** A subclass that overrides those
  selectors is no longer reached from `new`, as in Pharo.
- **Kernel and library constructors other than `new` run the
  end-of-construction check.** `x:y:`, `sortBlock:`, `on:`, `seed:`, the
  calendar, decimal, UUID, MessagePack and network constructors still do not
  send `initialize` (as in 0.16.1 and in Pharo), and cost no send for a class
  without constants. A user subclass with unset constants built through one
  of them gets the end-of-construction error naming that constructor, and
  must write its own constructor (D72, LANGUAGE.md §4.13.2). This also
  affects inherited arithmetic and decoding that build instances through
  private selectors: `DateTime` (`_fromLocal:zone:`, `utcFields:zoneName:`)
  and `MessagePackMap` (`__fromAssociations:`).
- **`allInstVarNames` lists each name once, in layout order** (superclass,
  then mixins, then own), including a second mixin's variables. Before, it
  followed `superclass` and missed mixin variables (0.16.1:
  `Base subclass: #K instanceVariableNames: 'own' uses: {Ma. Mb}` gave
  `#('base' 'own')`; now `#('base' 'a' 'b' 'own')`). This is
  a bug fix; the metaclass side (class-instance variables) still follows
  `superclass` (open bug D66).
- `deepCopy` builds the copy with private primitives in one write group, so
  set constants and write-once variables copy; it does not send
  `shallowCopy`, as in Pharo, so an override of `shallowCopy` is ignored by
  `deepCopy`.

### Performance

Measured in CPU cycles against 0.16.1, with three rounds of `perf stat -r 3`,
a fresh copy of the binary and libprotoCore per run, and verified outputs
(`benchmarks/reports/2026-11-23-release-0.17.0-const-read.md`).

- **The §14.1 constant-read gate.**
  - At the release head, `attr_lookup` is 1.040 over the whole program
    and 1.023 with startup subtracted; `const_read` is 0.971 of
    `attr_lookup`, inside its 3 % bound.
  - The read loop is at parity with the build first accepted (0.953 with
    startup subtracted, eight rounds); what grew is startup, +2 to +5 %
    against 0.16.1 (about ±4 % between runs): the larger kernel, and the
    generated `new` planned on every class declaration. That is above the
    1 % bound, and the maintainer accepted it on 2026-11-23 and 2026-11-24.
- **No `std::string` temporaries in `runLoop`, and no allocation for an
  unchanged metaclass chain** (rebuilt on every class declaration).
- **`BytecodeModule::constSym` and `ivSymbol` are forced inline**
  (`always_inline`). GCC had stopped inlining `ivSymbol` into `PUSH_INSTVAR`
  and `PUSH_OWN_INSTVAR` once the three new opcodes grew `runLoop`, which
  cost about 16 cycles per plain read (`attr_lookup` was 1.061 before).
- **Construction.** `new` on a class without constants is the 0.16.1
  method, with no test and no send added: the end-of-construction check
  lives in the generated `new` of a class with constants (maintainer ruling
  of 2026-11-23). The kernel constructors other than `new` still call
  `__checkConstructed:selector:`, which reads `__has_constants__` through
  the chain; the maintainer accepted that cost for `Point` and `Fraction`.

  | Program | 0.17.0 / 0.16.1 |
  |---|---:|
  | 1,000,000 × bare `new` | 0.974 (within noise) |
  | `Point x:y:` | 1.052 |
  | `Fraction numerator:denominator:` | 1.063 |
  | `micro/instances.st` | 1.012 (noise) |

  Two load-gated runs of three rounds each, pooled: bare `new` and
  `instances.st` on the final build, `Point` and `Fraction` on the build
  before the generated `new` moved into a hidden parent, which does not
  touch their path; per-round ratios for those two range from 0.95 to 1.20
  on this machine.

### Deprecated

- **`setInstVar:from:to:`** (D63): an alias of `compareAndSet:from:to:`, now
  with its name check (an undeclared name signals an `Error` instead of
  silently creating an attribute) and modifier checks. The first call in a
  process prints, once, on standard error:
  `protoST: warning: setInstVar:from:to: is deprecated and is removed in protoST 0.18.0; use compareAndSet:from:to:`.
  It is removed in 0.18.0. protoST's own tests and examples use
  `compareAndSet:from:to:`.

### Known gaps

Recorded in STATUS, found while building the release: the kernel error
classes other than `UnsetConstantError` are found by their global name and
are not reserved, so rebinding one (`Smalltalk at: #SubscriptOutOfBounds
put: x`) turns its signals into plain `Error`s (D64, predates 0.17.0); a compiled plain read can find a
same-named class-instance variable (D67, predates 0.17.0); a stale generated
constructor fails when called, naming the class to redeclare (D68); the
compile-time constructor-redefinition check needs a plain-name receiver of
`addBehavior:` (D69); the DAP shows no modifiers, having no
instance-variable view (D70); and two pre-existing reflection bugs,
`superclass` answering a mixin or a class `addBehavior:` rebuilt (D65) and
the metaclass `allInstVarNames` (D66).

### protoBaseST

protoBaseST 0.4.x runs on 0.17.0 and prints warning W1 once (it uses
`setInstVar:from:to:` for its write-once fields). It does not run on 0.18.0.
Its migration to `writeOnceNames:` and `compareAndSet:from:to:` is
protoBaseST 0.5.0, after protoST 0.18.0 (spec §13.2); the write-once equality
rule decides which of its publishers keep `:=`. Nothing in protoBaseST
changes here.

### Tests

- `tests/conformance/16-explicit-state/`: the 0.17.0 rows of the spec's
  conformance list, the concurrency cases T1, T2, T4 and T5 (`tsan` label),
  and the review findings, including
  `unset-constant-error-global-reserved.st` and
  `cli_unset_constant_error_reserved` (the reserved global refused on every
  route), and the unit case that M14 keeps its class when the global is
  rebound from C++. `const-generated-new-never-stale.st`,
  `const-generated-new-stale.st`, `const-generated-new-super.st`,
  `const-generated-new-subclass-override.st`,
  `const-generated-new-late-user-new.st` and `const-generated-new-hidden.st`
  cover the generated `new` under redeclaration, `addBehavior:`, mixins,
  kernel `new`s and user overrides, and its invisibility to reflection;
  `cli_repl_generated_new_in_place` covers a metaclass re-parented by a
  declaration in place and the M9 refusal on the metaclass install path.
  `cli_repl_redeclare_stale_method` covers the REPL redeclaration that brings
  a variable back with another modifier.
- `tests/unit/test_ivar_modifiers.cpp` (`IvarModifiers:` cases), among them
  the pin of the mutability probe.
- `docs/vm-examples/20-explicit-state` (the VM listing of the new opcodes).
- `conformance/04-object-model/class-variable-names-whitespace.st`: class
  variable names split on any whitespace (`__initClassVars:` now uses the
  declaration clauses' splitter).

### Documentation

- LANGUAGE.md: new §4.13 *Instance-variable modifiers*, a note in §4.5 on
  why locals take no modifier, `UnsetConstantError` and the extended
  `ModificationForbidden` in §8.1, `Atom` as one atomic variable and the
  deprecation in §10.8, and new §10.9 *One pattern from the attribute to the
  commit*. Tutorial chapter 10 uses `compareAndSet:from:to:` and
  `update:with:`, and explains why handlers inside an `update:with:` block
  must be pure too. VM.md: the three opcodes, the late-store shape, the
  class records, private selectors and the generated constructor (1.9), and
  example 20. STATUS: D60-D72.

- **FAST workshop of 2026-12-03** (Spanish): the workshop material of
  `docs/talks/2026-11-12-fas-workshop/` moved to
  `docs/talks/2026-12-03-fas-workshop/` and was brought up to 0.16.1: the
  deck, the guide (timing for a two-to-three-hour workshop shared with a
  protoBaseST session, what changed from 0.9.0 to 0.16.1, the S48 lesson, and
  the explicit-state proposal of PR #25 marked as a proposal under review), and
  exercise 7, whose `outer` case now shows Pharo's `outer` (D7, closed in
  0.10.0). `verificar.sh` passes on 0.16.1. The 0.16.1 package still installs
  the earlier copy under `<datadir>/protoST/talks/2026-11-12-fas-workshop/`,
  whose exercise 7 expects the pre-0.10.0 `outer`.

## 0.16.1 — 2026-11-23

**Requires protoCore 3.6.1**, as 0.16.0 did, and **protoIO 0.7.1** at build
time (the floor rises from 0.7.0; 0.7.0 is refused). A patch release: two
fixes, found by protoBaseST's TCP cluster transport, which could bury an
actor waiting inside a block for good.

### Fixed

- **A wait that helps can no longer be buried by an actor that keeps sending
  itself messages** (STATUS S48). A wait inside a block that a primitive
  evaluates (`ensure:`, `on:do:`, `do:` ...) blocks its worker, which runs
  other actors' messages on top of it (LANGUAGE.md §10.4).
  - **Before:** each such run was a whole mailbox turn, and the turn took
    the messages the actor sent itself meanwhile as well. Under an actor that
    re-sent itself a finite message for ever, the turn never ended, and the
    wait never checked its Future again. With `PROTOST_WORKERS=1` the whole
    program stopped, timers included. When each re-sent message also waited,
    the wait stayed buried with the default pool too.
  - **Now:** the wait runs one message at a time (`STRuntime::helpOne`): a
    queued task, or one message of one ready actor, or the resumption of one
    suspended method. After each it checks its Future. The rest of the
    actor's batch keeps its place ahead of the queue (`__pending__`), and
    the actor is re-queued.
  - **Unchanged:** per-actor order, the single runner per actor, the helping
    cap and the capped park (S40, S43, S45-S47), and the deadlock verdicts.
  - **Not changed, on purpose:** a worker that waits for nothing still runs
    the popped actor's whole mailbox in one turn, its self-sends included
    (F6 v5). So an actor that keeps re-sending itself keeps that worker, and
    with one worker nothing else runs meanwhile. This is new deviation D59,
    which also explains why bounding those turns would not buy fairness with
    the LIFO ready queue.
- **A socket's `timeout:` bounds a whole write, however large** (S49,
  protoIO 0.7.1).
  - **Before:** `nextPutBytes:` of 8 MiB to a peer that never reads blocked
    in the kernel's `send` without limit.
  - **Now:** the write never waits past the deadline. It signals
    `ConnectionTimedOut`, as a read that times out does.
  - **New `ConnectionTimedOut>>bytesWritten`:** for a write, the exact number
    of leading bytes that went out (nil for a connect or a read). The message
    text says it too: `write (N of M bytes written): Connection timed out`.
  - **Continuing after a timeout:** on a socket without TLS the stream goes
    on after those bytes, so writing the rest continues it. A TLS socket
    refuses later writes after a failed one, because the half-sent record can
    only be finished with the same bytes.
  - **Pipes:** a pipe or terminal with a timeout is bounded the same way and
    signals `FileSystemError`.

### Tests

- `conformance/10-actors/helping-wait-under-self-sending-actor.st` (the
  protoBaseST probe).
- `cli_helping_bounded_turn` (`tsan` label) runs, with `PROTOST_WORKERS=1`
  and with the default pool:
  - that program;
  - a Spinner that waits 1 ms per spin;
  - two timer-bound waits under a Spinner;
  - a 500-message mailbox helped one message at a time, whose order and
    single runner are checked.
- `conformance/14-io/net_write_timeout.st`: a timed-out write's
  `bytesWritten` is exact (the peer receives exactly what was written, then
  the rest, in order), and a read timeout answers nil.
- Against 0.16.0, four runs failed:
  - the Spinner, the waiting Spinner and the timer cases with one worker:
    the first and the timer case hung, and the waiting Spinner left the
    waiter buried;
  - the waiting Spinner with the default pool: the waiter stayed buried;
  - the write test hung.

## 0.16.0 — 2026-11-21

**Requires protoCore 3.6.1**, as 0.15.0 did (the floor is unchanged), and
protoIO 0.7.0 at build time. A minor release: it adds API.

### Added

- **`Float fsumOfPowSquaredDifferences: a with: b`**, for protoBaseST's vector
  k-means, whose distance is the fsum of `(a_i - b_i) raisedTo: 2`.
  - Each term is `pow(d, 2.0)` with `d = a_i - b_i`, the difference rounded
    first: the C library's `pow`, as `raisedTo: 2` and CPython's `d ** 2`
    compute it. The answer equals
    `Float fsum: ((1 to: n) collect: [:i | ((a at: i) - (b at: i)) raisedTo: 2])`
    and, on the same platform, CPython's `math.fsum((x - y) ** 2 ...)`.
  - **It is not always `fsumOfSquaredDifferences:with:`.** glibc's `pow` is
    not correctly rounded: it rounds about half of the squares that lie
    exactly half-way between two `Float`s, and a few others, away from
    `d * d`. Since the answer follows the platform's `pow`, it can differ
    between C libraries, as CPython's does.
  - Sequences, element checks, the size check and the sum errors are those of
    `fsumOfSquaredDifferences:with:`, with this selector in the texts.
  - **One difference from CPython:** a square that overflows is an infinite
    term, as `raisedTo: 2` answers it; CPython's `**` raises `OverflowError`
    there.
  - **Platform note (Windows).** MSVC's `pow(x, 2.0)` is not correctly
    rounded on some exact half-way squares that glibc's rounds to even. CI
    measured 3 of the 72 vector cases one unit in the last place higher on
    Windows, so the sum can differ from Linux's in the last bit. It still
    equals CPython's on Windows, which calls the same `pow`, and
    `raisedTo: 2` on every platform. `raisedTo:` with a `Float` receiver
    already called the platform's `pow` before this release. The deviation
    is D58 in `docs/STATUS.md`.
  - GCC folds `pow(d, 2.0)` with a constant exponent into `d * d` even at
    `-O2`. The exponent is therefore read from a `volatile`, so it reaches
    `pow` at run time; the object file calls `pow`.
- **Tests.**
  - `gen_fsum_vectors.py` also writes `_vectors_fsum_pow.st`: 72 cases from
    CPython 3.14's `math.fsum` and `float **` on glibc. In 22 of them `pow`
    and `d * d` differ for some term and give different sums (half-way and
    misrounded squares); the others cover ties of the difference, overflow,
    NaN, the infinities, `-0.0`, subnormals, and random and k-means shapes.
    `_vectors_fsum.st` is unchanged.
  - `float-fsum-pow-vectors.st` runs each case on an `Array`, an
    `OrderedCollection` and a `size`/`at:` sequence, and against the
    `raisedTo: 2` sum (288 checks). The 22 glibc-dependent cases pin their
    bytes on Linux; on macOS they must equal the `raisedTo: 2` sum. On
    Windows the test is skipped, with the reason printed: the bytes are those
    of CPython on glibc, and MSVC's `pow` rounds some squares otherwise.
  - `float-fsum-pow-decisive.st` (Linux) shows that the `d * d` form fails
    all 22 decisive cases.
  - `float-fsum-pow-matches-raisedto.st` compares the primitive with the
    `raisedTo: 2` sum on every platform, Windows included: 1416 sums, over
    400 vectors made in Smalltalk and the 72 vector cases, on 3 shapes each.
  - Two further tests cover the refusals and the uncaught overflow.

## 0.15.0 — 2026-11-20

**Requires protoCore 3.6.1**, as 0.14.x did (the floor is unchanged), and
protoIO 0.7.0 at build time. A minor release: it adds API.

### Added

- **Correctly rounded sums, class-side on `Float`.** They are for protoBaseST's
  vector indexes (the vectors addendum, section 2.2.4), whose Smalltalk kernel
  stays the reference and the fallback.
  - `Float fsum: aSequence` answers CPython's `math.fsum`, to the last bit. It
    is a line-for-line port of `math_fsum` (Shewchuk's partials and the final
    half-way correction).
  - `Float fsumOfProducts: a with: b` is the fsum of the IEEE products
    `a_i * b_i`.
  - `Float fsumOfSquaredDifferences: a with: b` is the fsum of
    `(a_i - b_i) * (a_i - b_i)`, with the difference and the product each
    rounded.
- **Terms.** Every term must be a `Float`. An `Integer`, a `Fraction` or any
  other element signals `Error`.
- **Sequences.** An `Array` or `OrderedCollection` (or a subclass) is read
  directly from its element list. Any other object is read through `size` and
  `at:`, so protoBaseST's `PBTuple` and `PBFrozenList` are accepted as they
  are.
- **Special values** are handled as in CPython:
  - a NaN term gives NaN;
  - an infinite term gives that infinity;
  - `-0.0` terms sum to `0.0`.
- **Errors.** Each of these is signalled as an `Error`:
  - `fsum: intermediate overflow` (CPython's `OverflowError`);
  - `fsum: -inf + inf` (CPython's `ValueError`);
  - two sequences of different sizes.
- The new translation unit, `src/primitives/fsum_prims.cpp`, is compiled with
  `-ffp-contract=off` on GCC and Clang, so no fused multiply-add can change a
  partial or a rounded product.
- **Tests.**
  - `tests/conformance/12-builtins/gen_fsum_vectors.py` generates 237 cases
    from CPython 3.14's `math.fsum`. They cover near-cancelling sums,
    subnormals, the overflow paths, NaN, the infinities, `-0.0`, half-way
    final roundings, half-way products and differences, and long random
    sequences.
  - Each result is compared by its 8 bytes. Each case runs on an `Array`, on
    an `OrderedCollection` and on a `size`/`at:` sequence.
  - Three further tests cover the refusals and the uncaught errors.

## 0.14.2 — 2026-11-20

**Requires protoCore 3.6.1**, as 0.14.1 did (the floor is unchanged), and
protoIO 0.7.0 at build time. A patch release with the fixes from the
adversarial review of S43. No language or library behaviour changes.

### Fixed

- **A program that ends with the worker pool paused no longer hangs (S45).**
  When a program called `WorkerPool stopProcessing` and ended while a wait
  past the helping cap was still pending, the runtime waited for that wait in
  its shutdown, but no worker ran the actor turns it needed: a turn made ready
  while paused released no worker (a regression of 0.14.1, whose shutdown
  workers park instead of polling), and a worker already held in the pause
  gate was never woken (older). The runtime now ends the pause when it shuts
  down. New test `cli_exit_capped_pending`.
- **A deadlock verdict whose last event is the program thread's park (S46).**
  The verdict of a chain of nested waits (S40) needs the program thread
  blocked. Workers that judged the round between the program thread's
  announcement of its wait and its park refused the verdict and parked, and
  nothing judged the round again: the program hung instead of reporting
  `deadlock: too many nested waits`. The park now ends the round. New test
  `cli_late_main_park`, which makes that order happen in every run with the
  test hook `PROTOST_TEST_HOLD_MAIN_PARK=1`.
- **A capped park registration is exception-safe (S47).** The registration of
  a capped wait for a park is now a scope object: if the code between
  registering and parking throws, the registration is undone, so no stale
  registration makes later settles and tasks wake a thread that is not
  parked. New unit test.

### Known

- Two performance costs the review found in S43 are recorded in
  `docs/STATUS.md` and left for a later release: a queued task wakes every
  parked capped wait, and a capped wait spins briefly while another thread
  has taken a task but not yet counted it out.

## 0.14.1 — 2026-11-20

**Requires protoCore 3.6.1**, as 0.14.0 did (the floor is unchanged), and
protoIO 0.7.0 at build time. A patch release: the fix for S43 and a
regression test for S44. No language or library behaviour changes.

### Fixed

- **A wait nested in a block past the helping cap parks instead of polling
  (S43).** Each such wait (S40) woke every 200 microseconds to look for work
  or a settled Future, and the workers at shutdown polled the same way; with
  up to 256 of them, the polling took the CPU from the threads doing the work.
  The ThreadSanitizer CI job failed intermittently from it: the 5,000-link
  chain of `cli_nested_wait_progress` signalled its deadlock error but did not
  exit within 900 s, and the tests beside it starved. A capped wait now sleeps
  on a futex until its Future is settled, a task is queued, or a deadlock
  verdict may have changed, and the workers at shutdown wait on the pool's
  semaphore. The 5,000 chain takes 11 s under ThreadSanitizer on four CPUs
  (158 s before) and 1.3 s in a release build (3 s), with a seventh of the
  CPU time. New test `cli_capped_wait_parks`. `PROTOST_WORKER_STATS=1` also
  prints the number of idle rounds of capped waits.
- **`asSortedCollection:` on an empty collection (S44).** protoBaseST found
  that `#() asSortedCollection: aBlock`, and the same on an empty `Set`,
  `OrderedCollection` or `Bag`, signalled `sort: needs an Array or an
  OrderedCollection` at 0.12.0. The S42 fix of 0.14.0 had already removed the
  cause (the result, made by `basicNew`, had no element store when `sort:`
  ran); `09-collections/empty-conversions.st` now pins every form, with the
  sibling conversions (`asBag`, `asSet`, `asOrderedCollection`, `asArray`,
  `sorted`, `sorted:`) on empty receivers.

## 0.14.0 — 2026-11-19

**Requires protoCore 3.6.1**, as 0.13.0 did (the floor is unchanged:
`find_package(protoCore 3.6.1)`, and the `.deb` depends on
`protocore (>= 3.6.1)`), and protoIO 0.7.0 at build time. New primitives for
exact `Fraction` comparison and for reading an unsigned Integer from a byte
range, and the fixes for S41 and S42.

### Added

- **`ByteArray >> unsignedIntegerFrom: start to: stop bigEndian: aBoolean`**:
  the unsigned Integer that a byte range spells, big- or little-endian, of any
  length, in one primitive (`__unsignedFrom:to:bigEndian:` in
  `bytes_prims.cpp`). A value below 2^53 is a `SmallInteger`, a larger one a
  `LargeInteger` built from 48-bit chunks with protoCore's exact shift and add;
  the high bit is never a sign. The range follows `copyFrom:to:` (a stop before
  the start answers 0; past either end, `SubscriptOutOfBounds`). It can replace
  the two `unsignedLong64At:bigEndian:` reads, the shift and the add that
  protoBaseST used for a 16-byte oid.

### Changed

- **Fraction comparisons are one exact primitive.** `<`, `<=`, `>`, `>=`, `=`
  and `~=` of a `Fraction` against a `Fraction`, an `Integer` or a finite
  `Float`, and the reverse comparisons that native numbers delegate through
  `adaptToNumber:andSend:`, call `__fractionCompare:by:` /
  `__fractionCompareFrom:by:` (`src/primitives/fraction_prims.cpp`). The order
  was the sign of `self - aNumber`: about forty message sends, two gcds and two
  new Fractions per comparison. It is now a cross-multiplication, in 128-bit
  arithmetic when every operand is a `SmallInteger` (protoCore's exact Integer
  arithmetic otherwise), and a `Float` is compared as its exact binary value.
  The cases the primitive does not order (NaN, non-numbers, Decimal and other
  adaptors, instances of another class) take the former code.
- Results that change, all toward the exact answer:
  - a `Fraction` against a finite `Float` no longer rounds the `Fraction` to a
    `Float` first: `((1/2) - (1 / (2 raisedTo: 80))) < 0.5` is now true (it was
    false, while `<=` was true and `=` false);
  - a `Fraction` too large for a `Float` (`(10 raisedTo: 400) / 3`) is below
    `Float infinity`; `Float infinity = ((10 raisedTo: 400) / 3)` was true;
  - an unnormalized `Fraction`, which only `basicNew setNumerator:denominator:`
    makes, is `=` to the normalized one and to an equal `Integer`, as its
    `hash` already was.
  Against NaN the primitive answers nothing and the general code decides;
  see S41 under Fixed for `<=` and `>=`.

### Fixed

- **A `Fraction`'s `<=` and `>=` against NaN answer `false` (S41).** They
  answered `true`, being the negations of `>` and `<`, while every other
  ordering with NaN answered `false`. Every ordering with NaN and `=` now
  answer `false` and `~=` answers `true`, in both directions, as IEEE 754,
  Pharo and protoST's `Float` answer. Pinned by the NaN table of
  `12-builtins/fraction-compare-exact.st`.
- **`Array new` is a real empty Array, and a collection made by `basicNew`
  can be iterated (S42).** `Array new collect: [:x | x]` recursed until
  `stack depth exceeded`, and so did `do:`, `select:`, `,` and `printString`:
  `Array new` fell back to `Behavior >> new`, whose instance has no element
  store, and the native iteration, which recognised an Array by its store,
  asked its `do:`, which is the native iteration again. `basicNew` of `Array`,
  `OrderedCollection`, `Bag` and `SortedCollection` made the same instance, so
  an empty `SortedCollection` recursed and `#() asSortedCollection` failed. An
  instance of those classes whose store was never set now iterates as empty,
  `Array new` answers `Array new: 0` (as in Pharo) and `Interval new` the
  empty interval `(1 to: 0)`. Found while building protoBaseST. Test:
  `09-collections/new-without-size.st`.

### Measured

`benchmarks/micro/fraction_bytes.st` (new): nanoseconds per loop iteration,
loop included, median of three interleaved runs of 0.13.0 and this tree,
RelWithDebInfo, protoCore 3.6.1, run one at a time. The loop alone costs
about 0.5 µs (Fraction loops) and 0.9 µs (oid loops), the control lines.

| Operation | 0.13.0 | now |
|---|---:|---:|
| Fraction < Fraction | 11301 | 987 |
| Fraction <= Fraction | 15095 | 1016 |
| Fraction > Fraction | 16265 | 1009 |
| Fraction = Fraction | 1740 | 1004 |
| Fraction < Fraction, 80-bit terms | 1902657 | 2450 |
| Fraction < Integer | 8428 | 960 |
| Integer < Fraction | 22300 | 1274 |
| Fraction < Float | 3078 | 1101 |
| Float < Fraction | 79272 | 1438 |
| 16-byte oid, two `unsignedLong64At:bigEndian:` reads, shift, add | 8926 | 7723 |
| 16-byte oid, `unsignedIntegerFrom:to:bigEndian:` | — | 2000 |

## 0.13.0 — 2026-11-18

**Requires protoCore 3.6.1** (its object-shape model and
`ProtoObject::newClone`; SOVERSION 5 as before). The declared floor rises from
3.4.0 to 3.6.1: `find_package(protoCore 3.6.1)`, and the `.deb` depends on
`protocore (>= 3.6.1)`. A 3.6.0 library fails at start-up with an undefined
`ProtoObject::newClone`; the developer-tree probe checks the header for
`newClone`. CI pins protoCore v3.6.1 (the floor job builds the same release)
and protoIO v0.7.0, which is unchanged as the build-time requirement.

### Changed

- **Instances, closures and Arrays are clones of templates**
  (`src/runtime/InstanceTemplate.h`). Each class keeps an immutable instance
  template whose `ProtoShape` names every instance variable the class declares
  or inherits, all unset; `basicNew` / `new`, class-side `Exception signal`
  and instances of user subclasses of the built-in collections are
  `template->newClone(ctx, true)`, so all instances of a class share one
  parent link and one shape, and assigning a declared variable replaces a
  value instead of extending the object's shape. A declaration of instance
  variables anywhere advances a layout epoch, so re-declared classes and their
  subclasses rebuild their templates; a class rebuilt by `addBehavior:` gets
  its own. Closures and Arrays are written over two per-runtime templates.
  Unset variables stay invisible (`nil` on read, absent to reflection).
  `newChild` keeps making a plain child.
- **protoST uses protoCore's public API only.** Seven hand-copied pointer-tag
  tests (`(uintptr_t)p & 0x3F`) are replaced by `getOwnAttributeDirect`'s own
  type check, `isSmallInt`, `isStringTagFast`, `isCellPointer` and the
  `is*`/`as*` predicates. The `src_public_api_only` test fails when `src/` or
  `include/` include `proto_internal.h`, name protoCore's tag or cell types,
  or mask a pointer cast to an integer.
- `cli_gc_recursion_reclaims` allocates four Arrays per call instead of two:
  with three-cell Arrays its negative control no longer filled the ceiling.

### Measured

`perf stat -r 3`, user-space instructions per operation (a loop of 300,000
minus the same program at 0; each program verifies its result), protoCore
`eced46bd`. Instruction counts are the reliable figure: the machine ran other
sessions' builds throughout (load 7 to 27), so cycles are reported but noisy.
Full tables: `docs/superpowers/reports/2026-11-17-protocore-shapes-adoption.md`.

| Operation | 0.12.0 | public API only | final | final vs 0.12.0 |
|---|---:|---:|---:|---:|
| send | 1679 | 1761 | 1794 | +6.9% |
| `Array new:` | 3981 | 4099 | 3410 | −14.3% |
| `Array at:` | 1638 | 1739 | 1719 | +5.0% |
| `Array at:put:` | 2445 | 2546 | 2526 | +3.3% |
| `new` (no variables set) | 4102 | 4176 | 4586 | +11.8% |
| `new` + 4 variables | 11812 | 11863 | 12048 | +2.0% |
| subclass `new` + 8 variables | 15512 | 15952 | 16372 | +5.5% |
| 4 variable reads, 1000 instances | 4256 | 4438 | 4330 | +1.7% |
| closure + `value:` | 3163 | 3164 | 2704 | −14.5% |
| class-side `Error signal` + `on:do:` | 92973 | 90543 | 91508 | −1.6% |

Whole programs (instructions; cycles in parentheses): `blocks_kindof` −7.8%
(−12.0%), `instances.st` +1.4% (−8.8%), `vm_ops` −0.8% (−3.0%), `fib` +3.5%
(−5.4%), `exception_latency` −1.9% (−1.4%); `attr_lookup` and `list_append`
unchanged in instructions.

Regressions, honestly: the public-API change costs about 60 instructions per
send (+82 before the predicates were reordered for the commonest receiver):
`methodHolder` can no longer recognise an object by its tag, so a plain
object runs three or four out-of-line kind predicates after the metaclass
probe. The rest of the send row (+56) is the template: the benchmark's
receiver has assigned none of its variables, so under 0.12.0 it had no shape
to probe before its class, and now it has its class's; a receiver that has
assigned a variable probes its own shape either way. Class instantiation costs about 400 more instructions per `new` than
`newChild`: the template lookup reads two attributes of the (mutable) class
and checks the template's parent. A templated instance allocates one cell
fewer (4 against 5, measured by `[templates][cells]`), and every instance of
a class shares one shape, which is the model protoCore's object-shape change
is built for; the cycle figures, though noisy, do not show the instruction
regression. Closures and Arrays are clear wins.

## 0.12.0 — 2026-11-13

**Requires protoIO 0.7.0** (or a later 0.7.x; a 0.6.x checkout is refused at
configure time).

### Added

- **`FileReference >> realPath`**: the canonical reference, absolute, with
  every symbolic link resolved and `.` and `..` folded physically (protoIO's
  `file::realPath`: `realpath(3)`; `GetFinalPathNameByHandleW` on Windows).
  It has the semantics of Python's non-strict `os.path.realpath`: the part of
  the path that does not exist yet is appended as written and a dangling link
  is followed to its target, so a log about to be created has the name it
  will have. protoBaseST names its log's lock file after it, as ProtoBase's
  `open_log` does, so two openers reaching the same log through a symbolic
  link and through its real path take the same lock. Unlike Python's
  non-strict form, a symbolic link loop signals `FileSystemError`.
  `fullName` is unchanged (lexical, links kept). New primitive
  `__fileRealPath:`.

## 0.11.0 — 2026-11-13

**Requires protoIO 0.6.0** (or a later 0.6.x; a 0.5.x checkout is refused at
configure time).

### Added

- **`BinaryFile >> linkCount`**: the number of hard links (names) of the open
  file, read from the descriptor (protoIO's `file::linkCount(fd)`: `fstat`;
  `GetFileInformationByHandle` on Windows), so it describes the file this
  `BinaryFile` opened even if its path was renamed or replaced since. A store
  whose lock file is named after the path of its data file checks
  `linkCount = 1` on the open file before reading or repairing it, as
  ProtoBase's `open_log` does with `os.fstat(fd).st_nlink`; protoBaseST needs
  it for its log. On POSIX a file whose last name was removed while open
  answers 0. After `close` it signals `Error` like every other use.
- **`FileReference >> linkCount`**: the same count by path (symbolic links
  followed), from protoIO's `Stat::linkCount`; `FileDoesNotExist` when the
  path is missing, as `size` and `modificationTime`. The array the
  `__fileStat:` primitive answers gains a seventh element, the link count.

## 0.10.0 — protoBaseST groundwork (2026-11-13)

**Requires protoIO 0.5.0** (or a later 0.5.x; a 0.4.x checkout is refused at
configure time). The planned floor was 0.4.1; protoIO numbers new API as a
minor release, so the two services arrive in 0.5.0.

### Added

- **`STRuntime::adoptModule(std::unique_ptr<BytecodeModule>)`.** The runtime
  keeps a module an embedder hands it until the runtime is destroyed, and
  answers it to run with `runTopLevel`. The classes and methods a module
  defines run its code for as long as the runtime lives, so a module run with
  `runTopLevel` must outlive the runtime (now stated in `STRuntime.h`);
  handing it over removes that duty, and the closures over it share their
  code cell. The `protost` executable and the REPL hand over every module
  they run.
- **`ByteArray randomBytes: n` and `Time utcMicroseconds`.**
  `randomBytes:` answers `n` bytes from the operating system's
  cryptographically secure generator (protoIO's `random::bytes`: `getrandom`
  on Linux, `arc4random_buf` on macOS and the BSDs, `BCryptGenRandom` on
  Windows), as a frozen `ByteArray` like every other, so it is shared without
  a lock. `n` is a SmallInteger from 0 to 1048576 (1 MiB); a negative or
  larger size, a LargeInteger or a non-Integer signals `InvalidArgument`. The
  call runs outside the collector's quorum (`unmanaged`), since `getrandom`
  may wait for the kernel pool at boot. `Time utcMicroseconds` answers the
  wall clock as microseconds since 1970-01-01T00:00Z, a SmallInteger
  (protoIO's `clock::utcMicroseconds`); `Time microsecondClockValue` stays
  monotonic, and the wall clock has its own name so that neither reading is
  mistaken for the other (Pharo's `microsecondClockValue` is a wall clock).
  `DateTime nowUTC` (`lib/calendar.st`) is built on it, and
  `13-stdlib/calendar-now-utc.st` now runs instead of skipping. Docs:
  LANGUAGE.md §12.12.1 and the new §12.15 (clocks); tutorial §9.7 and §15.11.
  Tests: `15-binary/random_bytes.st`, `random_bytes_bounds.st`,
  `random_bytes_sizes.st`, `random_bytes_actors.st` (four actors drawing at
  once; in the `tsan` label), `12-builtins/time_utc_microseconds.st` (bounded
  by two wall-clock readings taken around it, never by elapsed time). The
  version banner in the REPL transcripts of tutorial chapters 1 and 12 and
  the `User-Agent` in `14-io/http_request_shape.st` read 0.10.0.
- **`lib/uuid.st`: `UUID` values (RFC 4122).** `Import from: 'uuid'` binds
  `UUID`: `fromString:` (32 hexadecimal digits or the 36-character form, in
  either case), `fromBytes:` (16 bytes in RFC 4122 order) and `new`, a
  version-4 UUID from `ByteArray randomBytes: 16` with the version and
  variant bits set; `bytes`, `hex`, `printString` (the 36-character
  lowercase form) and `asInteger` (the unsigned big-endian value). `=`,
  `hash` and `<`, `<=`, `>`, `>=` are Python's `uuid.UUID` (`hash` is
  `asInteger hash`, Python's `hash(uuid)`), which makes `UUID` the value of
  ProtoBase's `@uuid`. Immutable, pure protoST. Docs: LANGUAGE.md §12.16,
  tutorial §9.10, `lib/README.md`. Tests: `13-stdlib/uuid-parse-print.st`,
  `uuid-compare.st`, `uuid-v4.st`.
- **Python's numeric hash and `raisedTo:modulo:` (R3).** `hash` of an
  `Integer`, `LargeInteger`, `Float`, `Fraction` and `Decimal` is now
  CPython's numeric hash (modulo 2^61 - 1, Python's "Hashing of numeric
  types"): equal values of any kind hash alike, and to the value `hash()`
  answers in Python, which ProtoBase relies on. The values change: `0.5 hash`
  was a hash of the double's bits and is now 2^60, `-1 hash` is `-2`, and a
  hash can be negative or reach 2^61 - 2 (the hashed collections take any
  Integer a `hash` method answers; a user `hash` outside 0..2^53 used to share
  one slot). `Decimal >> hash` no longer builds the exact value, so a huge
  exponent hashes at once (STATUS D49); a signaling NaN cannot be hashed, and
  a NaN hashes by identity. `b raisedTo: e modulo: m` is Python's
  `pow(b, e, m)`: modular exponentiation of Integers, a negative exponent
  through the modular inverse (`ArithmeticError` when there is none),
  `ZeroDivide` for `m = 0`, the result with the sign of `m`. Docs:
  LANGUAGE.md §12.2 and §12.13. Tests: `12-builtins/numeric-hash-cpython.st`
  (55 values, each against python3.14's `hash()`),
  `numeric-hash-across-kinds.st`, `number-raised-to-modulo.st` (against
  `pow`). Hashed collections fold the bits above 54 of a key's hash into the
  slot word protoCore keys a slot by (a SmallInteger's slot is unchanged), and
  `Point`, `Association`, `SequenceableCollection` and `MessagePackMap`
  combine hashes modulo 2^61 - 1 with the multiplier 1000003 instead of
  reducing modulo 2^30: a Float's hash keeps its fraction bits high, and
  without both changes `i / 64.0` keys shared one slot per 64 keys and a grid
  of `i / 4.0 @ (j / 4.0)` Points a slot per 16. The combining step is one
  primitive, `a __hashMix: b` (`(a hash * 1000003 + b hash) mod (2^61 - 1)`
  on machine words), so no LargeInteger is built (measured against 0.9.0's
  `4b47115`, `perf stat` user-space: Fraction keys 4.8x fewer instructions,
  Point keys 24 % fewer instructions and 22 % fewer cycles, Integer keys 11 %
  fewer instructions and 21 % fewer cycles, Float keys 12 % more
  instructions and the same cycles). `Fraction >> hash` and
  `raisedTo:modulo:` run on machine words when the operands fit one. Test:
  `12-builtins/composite-hash-values.st` (Point, Association, Array and
  nested values, each against the Python expression it mirrors).
  Tests: `R3: keys differing in high hash bits take distinct slots` (slot
  count per workload, `tests/unit/test_hashed_collections.cpp`),
  `12-builtins/class-objects-as-hashed-keys.st`.
- **`Decimal`, an exact decimal value** (`lib/decimal.st`, `Import from:
  'decimal'`): Python's decimal model (sign, coefficient, exponent; Infinity,
  NaN and sNaN with payloads) with its text in both directions,
  `fromString:` for `Decimal(str)` and `printString` for `str(Decimal)`, which
  is ProtoBase's `@dec` text. `asExactFraction`, exact comparison with any
  `Number`, in both directions (`(Decimal fromString: '1.00') = 1` and
  `1 = (Decimal fromString: '1.00')` are true, `= 0.1` is false),
  `hash` consistent with `=`, and `sameRepresentationAs:` (`1.0` and `1.00`
  differ). No arithmetic, context or rounding (STATUS D49). Written in
  protoST; no new primitive, so it runs on the 0.9.0 binary. Docs:
  LANGUAGE.md §12.13, tutorial §9.8. Tests:
  `tests/conformance/13-stdlib/decimal-*` (8 files).
- **Calendar values with fixed offsets** (`lib/calendar.st`, `Import from:
  'calendar'`): `CalendarDate` (proleptic Gregorian, years 1-9999, `ordinal`
  and `fromOrdinal:` as Python's `toordinal`), `TimeOfDay`, `DateTime` (naive,
  at a `ZoneOffset`, or the instant form in a `ZoneName`: the fields are the
  UTC instant), `TimeSpan` (normalised as `timedelta`), `ZoneOffset`,
  `ZoneName` and the error `TimeZoneUnavailable`. Two epochs, each with its own
  selectors: `localOrdinalMicroseconds`, `utcOrdinalMicroseconds` and
  `utcOrdinalMicroseconds:zone:` count from 0001-01-01 (the format's epoch),
  `unixMicroseconds` and `fromUnixMicroseconds:zone:` from 1970, with
  `DateTime unixEpochOrdinalMicroseconds` between them; `DateTime nowUTC`
  (needs `Time utcMicroseconds`, 0.10.0). Comparison and `hash` as Python's
  `datetime` (aware values by instant, naive never `=` to aware, ordering them
  refused); `printString` as `str()`. No IANA database: a wall clock in a
  named zone signals `TimeZoneUnavailable` (STATUS D50). Written in protoST;
  runs on the 0.9.0 binary. Docs: LANGUAGE.md §12.14, tutorial §9.9. Tests:
  `tests/conformance/13-stdlib/calendar-*` (9 files).
- **`Fraction` defers to a non-Number that adapts** (`lib/kernel/fraction.st`):
  `=`, `<` (and so `>`, `<=`, `>=`), `+`, `-`, `*`, `/`, and `Integer >> /`,
  send `adaptToNumber:andSend:` to an argument that is not a Number but
  understands it, as the numeric primitives already do. This is what makes
  `(5/4) = aDecimal` answer `true`; numbers and Fractions are unaffected.

### Fixed

- **A wait nested in a block no longer hangs past 16 nested waits per worker
  (S40).** Such a wait blocks its worker, which runs other actors' messages
  meanwhile; past the cap of 16 on one thread it ran none, and when every
  worker was there the program hung with no `deadlock:` (a chain of 18
  actors on one worker, 200 clients of one server on the default pool). A
  worker at the cap now counts as blocked, as one in I/O does, so the pool
  adds a worker for the other actors' messages (up to its 256 workers). Past
  that, when nothing can end a wait any more (every worker waits at the limit
  for an actor message that has not started, no timer is pending, no task is
  queued or running, the program's thread is parked in its wait), one wait
  signals `deadlock: too many nested waits` instead of hanging; the runtime
  decides it from pool-wide state confirmed in rounds that any event ends, so
  the error is never signalled while the program can finish. The cases it
  cannot prove stuck still wait (STATUS D56). The worker's idle back-off
  sleeps with `ProtoThread::sleepFor` instead of `std::this_thread`, and a
  worker that could not be created no longer leaves the pool short for good.
  LANGUAGE.md §10.4. Test: `cli_nested_wait_progress`.
- **`Atom new swap:` returns (S39).** A cell made by `new` holds nothing yet;
  `swap:` compared it against an explicit nil, which never matches, and
  retried for ever, and `value: x ifCurrent: nil` answered `false`. The empty
  cell now reads, swaps and compares as nil, also when another thread stores
  an explicit nil meanwhile. Tests:
  `10-actors/atom-new-swap`, `atom-subclass-new-swap`, `atom-new-cas-from-nil`.
- **`Atom on:` builds an instance of its receiver (S38).** `SeamAtom on: 7`
  answered a plain `Atom`, so a subclass's `initialize` and overrides were
  never reached through it. `on:` now sends `new` to its receiver (so
  `initialize` runs) and then fills the cell; it stays a primitive, so it
  works without the kernel library. `swap:` and `value:ifCurrent:` keep working on the cell,
  not through an overridden `value`: a compare-and-swap must expect what the
  cell holds (LANGUAGE.md §10.8). Tests: `10-actors/atom-on-builds-receiver`,
  `atom-swap-updates-the-cell`.
- **A method can name the variables its class inherits from an imported
  class (S37).** A script is compiled before its imports run, so `Base
  subclass: #Kid` with `Kid >> peek ^secret` (Base imported, declaring
  `secret`) was a compile error, as were a class built by the message form
  `(m Base) subclass: #Kid instanceVariableNames: 'own'` (even for `own`), an
  extension `Base >> m`, a class or class-instance variable of the imported
  class, and a class whose `uses:` clause is an expression. In a method whose
  class's chain the compiler cannot see, an unresolved name of any spelling
  (`secret`, `_x`, `Y`) is now resolved when the method is installed, against
  the variables the class and its ancestors declare, and becomes the access
  the compiler would have emitted (a capitalised name that is not a variable
  stays a global); a lowercase name the class does not declare signals
  `undeclared variable` there, before the method can run (two new opcodes, `PUSH_LATE_VAR` and
  `STORE_LATE_VAR`, that installing rewrites in place and the engine never
  runs; two installs of the same body at once resolve it once). Such a
  method publishes each instance-variable assignment on its own (STATUS D57).
  Chains the compiler can see, including those that end at a class the
  runtime builds in C++, are checked at compile time as before. The message
  form of `subclass:instanceVariableNames:` records its names (`instVarNames`
  answered none), and redeclaring an inherited instance variable under an
  imported superclass is an `Error` of the declaration (it failed the import
  as a compile error of the imported module). LANGUAGE.md §4.5, §4.10. Tests:
  `11-modules/late-*.st` (13; ten fail on the unfixed build).
- **An integer attribute is always a value.** A primitive was an integer
  attribute, its registry index with bit 62 set (`PrimitiveMarker.h`), so any
  value attribute holding such an integer, 2^62 + k, ran primitive k when a
  send reached it, and `respondsTo:`, `canUnderstand:`, `lookupSelector:` and
  `selectors` reported it as a method. A primitive is now a protoCore method
  cell (see Performance), which no integer can be mistaken for. A call-form
  send with no arguments to a primitive (`3 printString()`) answered the raw
  marker integer instead of running the primitive; it runs it. Tests:
  `tests/unit/test_primitive_methods.cpp` (fails on 83864c9 in five
  assertions), `05-messages/primitive-is-a-native-method.st`.
- **An integer under `__bc_ptr__` is never run as code.** A closure's code
  was its `BytecodeModule`'s address stored as an integer, so any integer
  under that key was dereferenced as a module when the object was sent
  `value` or reached as a method. It is now a protoCore external pointer that
  borrows the module (`src/runtime/BlockCode.h`), and only an external pointer
  is read as code: a forged closure is a value, is not evaluated, and is not
  reported by `respondsTo:` or `canUnderstand:`. The closures over one block
  of a module the runtime owns share one such cell (see Performance). Test
  `tests/unit/test_block_code.cpp`.
- **`BlockClosure new value` crashed the process.** A BlockClosure without
  code re-sent itself `value`, which found the same primitive and recursed
  until the stack overflowed (SIGSEGV on 83864c9). It signals `Error` (`the
  block has no code to run`) when the send would reach BlockClosure's own
  `value` again; a BlockClosure subclass that overrides `value:` is still
  evaluated by its method (`#(1 2 3) collect: MyBlock new`). Test
  `tests/unit/test_block_code.cpp`.
- **The REPL freed a session's modules before its runtime.** `:reset` and the
  end of a session destroyed the modules of the lines run so far while the
  runtime's actor threads could still run their methods. The runtime now owns
  them (`STRuntime::adoptModule`) and frees them after its threads stop.
- **Runtime-private selectors are hidden from reflection and `perform:`.** A
  selector that begins with two underscores is private to the runtime
  (LANGUAGE.md §3.3); `selectors` already left them out, but
  `respondsTo:`, `canUnderstand:` and `lookupSelector:` reported them and
  `perform:` sent them, `__st_send__` (the entry another runtime sends
  through, a method cell since this release) included. They answer false or
  nil, and `perform:` reports MessageNotUnderstood. The test reads the first
  two characters in place: `3 perform: #between:and: with: 1 with: i` costs
  3,569 instructions per iteration against 3,591 on 83864c9. Test
  `05-messages/private-selectors-are-hidden.st`.
- **`Exception >> outer` is Pharo's `outer` (D7).** It behaved as `pass`:
  when the enclosing handler resumed, the protected block continued at the
  `signal` and the inner handler never continued. `outer` now evaluates the
  enclosing handler in place, on top of the handler that sends it; if that
  handler resumes, `outer` answers the resumption value inside the inner
  handler, which continues: `[[Warning signal: 'w'. 'body'] on: Warning do:
  [:e | e outer printNl. 'inner continued']] on: Warning do: [:e | e resume:
  5]` prints `5` and answers `'inner continued'` (it answered `'body'`). If
  the enclosing handler returns, retries or falls off its end, the unwind
  passes through the inner handler. With no enclosing handler a resumable
  exception's default action value is answered (`nil` for a `Warning`); an
  `Error`'s default action ends the activation. For a non-resumable
  exception `outer` is `pass`, as ANSI states. The pattern of protoBaseST's
  `newTransactionDo:` (a catch-all handler that sets a flag, asks `outer`,
  clears it and resumes) now leaves the flag set only when the enclosing
  handler unwinds. Handlers stay per thread: `outer` never crosses an actor
  message. LANGUAGE.md §8.4; tutorial §14.5. Tests: 15 new programs in
  `08-exceptions/` (`outer-*.st`, `pass-runs-enclosing-handler-before-
  unwinding.st`, `nesting-limit-in-outer-resuming-chain.st`).
- **`pass` runs the enclosing handler before unwinding the passing one**, as
  Pharo's `Exception>>pass` does. It unwound the passing handler first, so
  that handler's `ensure:` blocks ran before the enclosing handler instead of
  after it. A resumption still resumes the `signal`, or the `outer` an inner
  handler is waiting in (Pharo's `outerContext`).
- **A class's `isResumable` override is honoured (D54); `resume:` of a
  non-resumable exception signals `IllegalResumeAttempt`.** `resume:` and
  the default action read only the class-derived marker, so
  `MyException >> isResumable ^ false` (the ANSI / Pharo way to declare a
  non-resumable exception) answered false and could still be resumed, and an
  unhandled one resumed with nil. Both now ask the method. A `resume:` that
  is not allowed signals the new kernel class `IllegalResumeAttempt` inside
  the handler, as Pharo does: an `Exception` (not an `Error`), itself not
  resumable, with the text it always had (`cannot resume a non-resumable
  exception`). Through `outer`, an enclosing handler's illegal `resume:` now
  unwinds through the inner handler instead of answering it (protoBaseST's
  `newTransactionDo:` aborts). Tests:
  `08-exceptions/resume-honours-isresumable-override.st`,
  `unhandled-non-resumable-user-exception-aborts.st`; the umd tests catch
  `IllegalResumeAttempt`.
- **`retryUsing:` is Pharo's (D55).** It evaluated the replacement block
  inside the handler, with the handler disabled, and returned its value from
  the `on:do:`, so an exception the replacement signalled went to an
  enclosing handler. The replacement now becomes the protected block of the
  handler's `on:do:` and runs under the same handlers
  (`handlerContext restartWithNewReceiver:`); a later `retry` runs it again.
  Test: `08-exceptions/retry-using-replaces-protected-block.st`.
- **Another actor's message run while an actor waits no longer sees the
  waiting actor's running handlers (S36).** While a waiting actor's thread
  ran another actor's message (`wait` nested in a block), the handler stack
  was disabled but the stack of running handler blocks was not: `resume:`,
  `outer` or `pass` of an exception instance the two actors shared resolved
  to the waiting actor's handler, and the stray resumption rejected the
  helped message's Future with `exception resume: no active signal to
  resume`. One barrier (`HandlerBarrier`, `HandlerStack.h`) now hides both
  for that turn, for a send from a foreign runtime's frame and for a
  debugger evaluation. Test: `cli_helped_message_handler_actions` (one
  worker, so the interleaving is deterministic; in the `tsan` label).
- **A `thenDo:` / `catch:` callback no longer runs under the handlers of the
  code that settles the future (S36).** `resolve:` inside a protected block
  ran the callbacks at once with the settler's handlers visible: the
  settler's `on: Error` handler caught the callback's error, and its
  `return:` was then dropped, so a handler took effect without its unwind; a
  callback's `resume:` of the settler's exception reached the settler's
  running handler. Callbacks now run behind the same `HandlerBarrier`; their
  errors are reported on stderr as callback errors. Tests:
  `cli_future_callback_barrier`,
  `10-actors/future-callback-not-caught-by-settler-handler.st`.
- **The debugger's Uncaught Exceptions breakpoint honours an `isResumable`
  override (D54).** An unhandled non-`Error` exception whose class answers
  false to `isResumable` ends the activation but did not stop; the
  classification now sends `isResumable` in that case. Test:
  `cli_dap_exceptions` (case `uncaught3`).
- **S3 is closed: an allocation-free loop does not stall a collection, and
  a test now proves it.** The park points came with S15 (the loop back-edge,
  engine entry and call entry call `ProtoContext::safepoint()`), but S3 stayed
  open because no protoST loop allocated nothing: about three cells per
  iteration were measured for a SmallInteger loop. Those were the writes to a
  method temporary that an inlined block body used, which then counted as
  captured (each write published a new captured dictionary into protoCore's
  mutable table, 4 cells); since `884778e` inlined bodies do not capture, and
  a 3,000,000-iteration loop over a method temporary, at the top level or a
  `whileTrue:` allocates nothing (counted at `ProtoContext::allocCell`). Test:
  `tests/cli/test_cli_gc_spin_safepoint.sh` (`cli_gc_spin_safepoint`), the
  deadlock shape: the main thread spins on an Atom while an actor churns
  through garbage beyond the heap ceiling and then sets it. It completes, and
  hangs with `PROTOST_NO_GC_SAFEPOINT=1`, while the same program without the
  spinning loop does not.
  The unit case `S3: an allocation-free loop does not stall a collection`
  (`tests/unit/test_gc_cycle.cpp`, with and without the hook) no longer waits
  for an event its program does not guarantee. With the hook the actor
  churns until the main thread stops it (a bounded churn could end, and its
  collections with it, before the spin started counting; the 3.4.0 floor job
  timed out so). Without it the spin waits for a pending collection
  (`gcStarted` or `stwFlag`, not the flag alone), and the request comes from
  a hard ceiling 1,000,000 cells above the heap: with fixed limits protoCore
  asks for a collection at the soft limit only on a refill outside a
  critical section, and on the 3.4.0 runner none came below the ceiling. An
  out-of-memory callback raises the ceiling when the collections after the
  loop reclaim nothing. The fix needs no protoCore newer than 3.4.0, and the
  case runs on every supported release (STATUS S3).
- **The test suite builds with MSVC and its startup budget runs alone.**
  `test_gc_cycle.cpp` read the collector's counters with GCC's
  `__atomic_load_n` (it now uses `std::atomic_ref` where the library has it,
  as `collection_prims.cpp` does), and `test_foreign_frame_context.cpp` and
  `test_k18_reentry.cpp` narrowed `asLong`'s `long long` to `long` (C4244, an error under `/WX`).
  `cli_kernel`, which holds startup to 100 ms of wall-clock time, is
  `RUN_SERIAL`: in the assertions job it overlapped `cli_nested_wait_progress`
  (256 workers, every core busy) and failed at 271 ms, while `protost
  --version` alone took 146 ms there; startup measures about 40 ms run alone.
  `cli_nested_wait_progress` bounds each run with `timeout 120`; under
  ThreadSanitizer the chain of 5000 signalled its deadlock and was then
  killed before it exited (about 6 s in an optimised build), so the TSan
  build raises that bound to 900 s (`NESTED_WAIT_TIMEOUT`), as it already
  does for the conformance programs.
- **`Array new:` with a size the heap can never take signals an Error
  (reviews R3-2, R4-1, R5-1, R6-1, R7-1).** `Array new: 3000000000` (a typo,
  say) built an 8n-byte vector and then the list, and ended in protoCore's
  out-of-memory exit or the system's OOM killer. Before allocating, `new:`
  now refuses a size beyond protoCore's list limit (2^32 - 1), or one whose
  build cannot fit even in an empty heap. protoCore builds an n-element list
  by path-copying appends, about n log2 n cells until a collection
  (measured: under a 400,000-cell limit, 22,500 elements build and 23,000 do
  not; at 4,000,000 cells, 200,000 and 202,000); the estimate, n times the
  bit width of n, stays below that cost, and a size is refused only when it
  exceeds the whole heap ceiling: the limit (`STRuntime::heapCeilingCells`),
  or the heap protoCore already reserved when that is larger, since
  protoCore does not enforce a limit below the 262,144 cells it reserves
  while bootstrapping (review R7-1: `Array new: 8000` was refused under a
  100,000-cell limit and builds). Nothing that fits in an empty heap is
  refused: whether it fits now depends on what is live now, which protoST
  cannot know without a collection. Subtracting the cells handed out before
  the first collection (garbage included), or the live set of the last one
  (structures dropped since included), refused sizes that build (reviews
  R5-1, R6-1). So the check errs only towards letting sizes through: those
  that do not fit still end in protoCore's out-of-memory exit, as before
  (from 202,000 elements up to the refusal at about 222,000 at a
  4,000,000-cell limit, and smaller sizes when other data is live). An exact
  answer is queued as protoCore follow-ups (a query of the cells allocatable
  after a collection, a catchable out-of-memory). A failing C++ allocation
  is an Error too, not a terminate. Pharo signals `OutOfMemory`; protoST has
  no such class and signals `Error`. Tests
  `12-builtins/array-new-unholdable-size-signals.st`,
  `cli_array_new_headroom` (under a small fixed limit and a small adaptive
  budget, and sizes that fit once garbage, or a structure dropped after a
  collection, is reclaimed, and a size that fits the reserved heap under a
  smaller limit).
- **An unhandled error inside an inlined nil-test arm has one frame less in
  its trace.** The arm is no longer a block, so the `at <block>` line is gone
  (tutorial 15 updated).
- **The closure analysis no longer treats a block literal receiving `and:`,
  `or:`, `ifTrue:` and the like as inlined (protoBaseST review L3).** Only
  `whileTrue:` / `whileFalse:` inline their receiver block; for the others
  it is a real closure and is now analysed as one. No program observed the
  difference (its variables were captured through another path), so this
  is a robustness fix. Test, which passes before and after:
  `06-blocks/block-receiver-of-inlined-send-captures.st`.
- **An inlined conditional with a non-Boolean receiver is now the send it
  replaces.** `ifTrue:`, `ifFalse:`, `ifTrue:ifFalse:`, `ifFalse:ifTrue:`
  (since 0.1) and `and:` / `or:` (new in 0.10.0) with literal blocks are
  compiled inline. Until now a receiver that was not a Boolean got
  `doesNotUnderstand:` with a Message that had no arguments: a class that
  defines `ifTrue:` (or `and:`, as three-valued-logic and query-builder
  classes do) was never reached, a forwarding proxy could not forward the
  message, and a resumed `doesNotUnderstand:` was taken as the condition, so
  `[ 3 ifTrue: [ #body ] ] on: MessageNotUnderstood do: [ :e | e resume:
  42 ]` answered `#body`. The receiver now gets the message the source
  wrote, with closures for the block literals: its own method, or
  `doesNotUnderstand:` with the whole Message, whose resumed value is the
  value of the expression. The closures are compiled from the same literals
  without inlining (a second copy of each, used only on this path), and
  they are real closures: the method's temporaries they use move into
  per-scope dictionaries that the frame reaches through forwards left in
  its slots, so a write on either side is seen by the other, `^` in the
  block returns from the method, and a closure the receiver keeps and
  evaluates later, or on another thread, keeps working. Each entry of an
  inlined block with temporaries gets its own variables. A Boolean receiver
  costs what it did: the guard is a new opcode `JUMP_IF_NOT_BOOL` (45) to
  the out-of-line path, which uses three more (`DEOPT_ENTER`,
  `PUSH_DEOPT_BLOCK`, `DEOPT_EXIT`, 46-48; `docs/VM.md` 1.4); `RESET_LOCAL`
  (49) starts the fresh variables of each entry of an inlined block, and
  the accesses of the temporaries a closure may share are
  `PUSH_SHARED_LOCAL` / `STORE_SHARED_LOCAL` (59, 60), so no other local
  access pays for the sharing. Pharo differs here: since Pharo 10 a
  non-Boolean receiver of an inlined conditional signals
  `NonBooleanReceiver` ("proceed for truth") and the receiver's own method
  is not run; Pharo 9 re-sent the expression without inlining
  (`mustBeBooleanDeOptimizeIn:`), which is what protoST does. Tests:
  `08-exceptions/inlined-conditional-non-boolean-like-send.st` (failed
  before: 5 of 11 rows), `inlined-conditional-reaches-receiver-method.st`
  (failed before), `06-blocks/inlined-conditional-kept-block-shares-variables.st`
  (10 rows; a kept closure with or without temporaries, frame writes after
  the send, per-iteration variables, shadowing; until fix round 1 of the
  interpreter-overhead work a kept closure that used a method variable
  signalled an `Error`, and one with temporaries inside an inlined block
  read nil).
- **Runtimes constructed one after another no longer reach each other's
  modules (K1).** protoCore's process-wide module cache, keyed by provider
  GUID and path, handed a runtime constructed after another was destroyed the
  dead runtime's modules, whose methods' bytecode had been freed (a
  heap-use-after-free; it could abort the process with a corrupted heap).
  Each runtime now registers a module provider of its own, named in its
  resolution chain by GUID, and retires it when it is destroyed. Foreign
  callers' `provider:st` is one dispatcher per process that serves the sole
  live runtime and answers its GUID, so it keeps working when another runtime
  was constructed and destroyed meanwhile. The unit-test binary now passes run
  whole in one process, also under ASan. Tests: `K1: a runtime does not reach
  the modules of a runtime destroyed before it` (heap-use-after-free under
  ASan before), `K1: provider:st serves the live runtime after another was
  destroyed`.
- **One rule for a loop condition that is not a Boolean.** The four loop
  forms disagreed: an inlined `whileTrue:` / `whileFalse:` sent
  `doesNotUnderstand: whileTrue:` to the condition's value (which is not the
  receiver of `whileTrue:`), a sent `[3] whileTrue: aBlock` stopped and
  answered nil, a sent `[3] whileFalse: aBlock` ran its body, without end
  unless something else stopped it, and so did `whileTrue` / `whileFalse`.
  Every form now signals `NonBooleanReceiver`, a new resumable `Error` whose
  `object` is the value, and takes the resumed value as true unless it is
  `false`: Pharo's class and rule (`ProtoObject>>mustBeBooleanIn:`). The
  inlined guard is renamed `ASSERT_LOOP_BOOL` (still 38; it was
  `ASSERT_BOOL_OR_DNU`). Test:
  `08-exceptions/loop-non-boolean-condition-one-rule.st` (16 rows, inlined
  and sent forms side by side).
- **`lib/random.st`: `nextInt:` and `between:and:` alternated parity.** Both
  took the generator's state modulo the range. The generator is a 32-bit LCG
  with a power-of-two modulus, in which bit k of the state has period
  2^(k+1): over an even range successive draws alternated between odd and
  even, and `nextInt: 4` repeated with period 4. A draw is now
  `floor(state * size / 2^32)`, decided by the high bits, in exact integer
  arithmetic. `next` and `next:` are unchanged; the integer sequences a seed
  gives change (no protoST or protoBaseST test pinned them: protoBaseST's
  `AvlOps` draws with `next`). The kernel `Random` (Park-Miller, no import)
  already scaled `next` and is unchanged. Found by protoBaseST's review
  (P1). Test: `13-stdlib/random-draws-use-high-bits.st` (failed before:
  0 of 999 successive `nextInt: 2` draws were equal, 517 after).
- **The literal `5e-324` was a compile error (K16).** Every float literal
  whose value is subnormal or underflows (`5e-324`, `2.2e-308`, `1e-400`) was
  refused as *out of range*, so `printString` of such a `Float` did not read
  back. A float literal is now the correctly rounded `Float` over the whole
  range: a subnormal is kept, an underflow is `0.0` / `-0.0`, and only a
  literal beyond the largest `Float` stays an error (STATUS D51, a recorded
  decision; LANGUAGE.md §2.5). The lexer and `String >> asNumber` read the
  digits with `std::from_chars`, which ignores the C locale; a standard
  library without floating-point `from_chars` (Apple's libc++) uses
  `strtod_l` with a "C" locale object (plain `strtod` stopped at the `.`
  under a comma-decimal `LC_NUMERIC`, so every float literal was an error on
  macOS in such a host). Rendering a `Float` no longer copies a comma
  separator from `snprintf` into its digits either (`Float rendering ignores
  LC_NUMERIC`, `tests/unit/test_mnt_c_numbers.cpp`). Tests:
  `02-lexical/float-literal-full-range.st`, `float-literal-round-trip.st`,
  `float-literal-overflow-is-error.st`, and the `[k16]` cases of
  `tests/unit/test_lexer.cpp` (ties to even, 4,000 random doubles' shortest
  forms, a comma-decimal `LC_NUMERIC`).
- **One selector on both sides of a class kept only the later method
  (K14).** `Foo >> x` and `Foo class >> x` wrote one slot of the class object:
  instances got `doesNotUnderstand`, or the class-side method was lost
  silently, and a subclass's class-side method hid an instance method the
  subclass inherits. Every class now has a metaclass (`Foo class`), an object
  of its own holding the class-side methods, and a send to a class looks up
  the metaclass chain only: `Foo class` -> ... -> `Object class` -> `Class` ->
  `Behavior` -> `Object`, as in Pharo (STATUS D52). The same one lookup serves
  `super`, the call form (`Foo class >> make(x)` then `Foo make(1)`),
  `perform:`, the kernel's dynamic sends, foreign sends, actor messages,
  `doesNotUnderstand:` and `respondsTo:`. Tests: the former `XFAIL`
  `04-object-model/class-and-instance-method-same-selector.st` passes; new:
  redefinition of one side, `super` on each side, class-side inheritance and
  override, reflection, `doesNotUnderstand:` on both sides, the class-side
  call form, a class object is not an instance, the metaclass chain, and
  `kernel-class-protocol-not-hidden.st` (`tests/conformance/04-object-model/`).
  The metaclass protocol is Pharo's where the semantics hold: `isMeta`,
  `Foo class soleInstance` (and `instanceClass`) answer `Foo`,
  `lookupSelector:` answers the class or metaclass that holds the method (a
  deviation: Pharo answers the CompiledMethod, STATUS D52),
  `instanceVariableNames:` answers the receiver, `Metaclass new` and
  `Foo class new` signal an Error (a metaclass is made by `subclass:` only),
  so do `Behavior new` and `Class new` (protoST has no anonymous classes),
  and `Foo copy` gets a metaclass of its own, so a class-side method added to
  the copy does not reach `Foo`. Tests: `metaclass-reflection-selectors.st`,
  `class-instance-variable-names.st`, `class-copy-has-own-metaclass.st`,
  `metaclass-new-is-refused.st`, `behavior-and-class-new-are-refused.st`
  (`tests/conformance/04-object-model/`).
- **`isKindOf:` and `inheritsFrom:` ignored mixins that `on:do:` honours.**
  `[MixErr signal] on: Tagged do: [...]` caught an error whose class uses
  `Tagged`, while `MixErr new isKindOf: Tagged` answered false. Both now
  count every ancestor, superclasses and `uses:` / `addBehavior:` mixins
  alike, the set method lookup and handler selection use (LANGUAGE.md
  §4.11); `allSuperclasses` stays the primary superclass chain. Test:
  `04-object-model/is-kind-of-counts-mixins.st`.
- **`perform:` with a selector nothing understands bypassed
  `doesNotUnderstand:`.** It signalled the error directly, so a class with
  its own `doesNotUnderstand:` (a proxy) was not asked. It now sends
  `doesNotUnderstand:` with the Message, as an ordinary send does. Test:
  `05-messages/perform-unknown-selector-goes-through-dnu.st`.
- **An unhandled error caught after its runtime was destroyed crashed the
  embedder (K20).** `try { STRuntime rt; rt.runTopLevel(m); } catch (const
  std::exception&)` died with SIGSEGV: the `proto::ProtoException` pinned its
  value in the space the runtime had just freed. At the embedder boundary of
  a runtime that owns its space the error now leaves as the self-contained
  `protoST::STUncaughtError` (`include/protoST/STUncaughtError.h`: the
  description, the report the binary prints, the trace and the class chain).
  A runtime in a host's space, and every call nested in protoST or another
  runtime's frames, still raise the `proto::ProtoException`. The `protost`
  binary's output is unchanged. Test: `tests/unit/test_k20_embedder_boundary.cpp`.

- **Deeply nested `collect:` (and every other pinning primitive) crashed
  (K15).** A `TransientPin` lived only in a fixed 256-slot scratch region; the
  257th live pin hit `assert(false)` and, in a release build, returned without
  pinning. Nesting reaches that easily: each `collect:` / `select:` /
  `inject:into:` keeps its accumulator pinned while its block runs, and
  protoBaseST's codec walked values 400-509 deep. The unpinned list was freed
  by the next collection and the primitive appended to a recycled cell
  (SIGSEGV in `ProtoList::appendLast`, or "stack smashing detected" when the
  recycled cell's size overflowed appendLast's stack buffer). A pin that finds
  the region full now goes on a per-context overflow chain (one list cell per
  pin, its head in a reserved scratch slot, released without allocating), so
  the number of live pins is bounded only by memory. The chain code is out of
  line, so a pin in the region costs what it did (+0.07 % instructions on a
  pin-heavy loop, cycles unchanged). A chain pin released out of LIFO order
  aborts the process with a message in every build. A `TransientPin` made with
  a null object pointer now claims its place too, so a later
  `TransientPin::reset` roots its object. Not a protoCore bug. Tests:
  `tests/unit/test_transient_pin.cpp` (1000 live pins, deterministic; unwinding,
  two contexts, out-of-order release) and
  `tests/conformance/09-collections/collect-deep-nesting-gc.st` (0.9.0 crashed
  10 runs out of 10).
- **A send or an import into protoST from another runtime's frame context
  wrote into that frame's slots (K18).** `__st_send__` and UMD module imports
  (in protoST's own space, and with protoST a guest in a host's space) ran
  protoST's engine on the caller's context whenever it belonged to protoST's
  space, so the engine grew another runtime's frame context to its own
  geometry and put transient pins and frames at the same indices as the
  frame's locals. Work for a caller now runs on a child context of any context
  that is not protoST's own, with the frame and pin cursors started afresh for
  it; the guard is at every entry that runs protoST code on a caller-supplied
  context (`__st_send__`, `runTopLevel(m, ctx)`, `loadModuleFromFile`,
  `importModuleFile`). Tests: `tests/unit/test_foreign_frame_context.cpp`,
  `tests/unit/test_k18_module_entry.cpp`.
- **A non-local return or a Future yield could leave `__st_send__` through
  the caller's frames (K19).** A caller in protoST's own space skipped the
  runtime boundary; now every `__st_send__` crosses it, and a control-flow
  unwind is reported as an error, as for a caller in another space. Test:
  `tests/unit/test_foreign_frame_context.cpp`.

- **`lib/json.st` crashed on every `\uXXXX` escape (K17).** The parser sent
  `and:ifTrue:` (an unparenthesised `and:` before `ifTrue:`) in its hex-digit
  reader, and the writer concatenated a `Character` when escaping control
  characters. Both are fixed; `\uXXXX` now parses in either hex case, a
  surrogate pair (`\ud83d\ude00`) becomes one code point, and a lone or
  mismatched surrogate or an invalid or truncated hex escape signals the
  library's parse error. Tests: `tests/conformance/13-stdlib/json-*unicode*`,
  `json-*surrogate*`.

### Performance

- **A closure's code costs no allocation, and reading it one table probe.**
  `__bc_ptr__` became a protoCore external pointer (see Fixed): a cell where
  the integer was inline, and two out-of-line calls to read where there was
  one. For a module the runtime owns, the closures over one block share one
  cell, created with the first closure and anchored once in the runtime's
  live registry (the single pinned root); a module an embedder keeps gets a
  cell per closure, so nothing accumulates for a module that may be freed.
  Reads go through a 64-entry per-thread cache of decoded cells, which holds
  only those anchored cells, keyed by cell and runtime serial
  (`src/runtime/BlockCode.h`). The anchor is proven by finalization: the
  shared cell counts its finalizer, and a test shows that no shared cell is
  collected while its runtime lives (with an unanchored external pointer, made
  and dropped the same way, collected as the positive control; without the
  anchor the test fails), and that they are collected once it is gone
  (`tests/unit/test_gc_cycle.cpp`). Instructions per iteration (`perf stat -r 3`)
  against 83864c9: a capturing block created and called per iteration, two
  interleaved runs, 15,692 / 15,529 on 83864c9, 15,902 / 15,761 with a cell
  per closure and no cache, 15,579 / 15,642 now (the benchmark allocates, so
  collections move it by about 150 either way: level with 83864c9 within
  that noise); a user method send 1,477 -> 1,480 (1,489 without the cache).
- **A primitive is a protoCore native method.** `bindPrimitive` installs
  `ProtoContext::fromMethod(nullptr, primitiveMethod<F>)` under the selector
  (no bound receiver, so no cycle with the prototype), and a send that finds a
  method cell calls it directly with the receiver as `self` and a
  `ProtoArguments` over the operand array: one tag test (`asMethod`) where the
  integer marker cost `isInteger`, protoCore's cross-library `Integer::asLong`
  on a LargeInteger and a registry lookup. `primitiveMethod<F>` reaches the
  runtime from the context's space through a per-thread cache over the
  space-to-runtime registry, invalidated by a generation counter (no lock on
  the hit path; `runtimeOf`, `include/protoST/primitives.h`), and refuses
  named arguments. The integer marker, `PrimitiveMarker.h` and
  `PrimitiveRegistry` are gone. Instructions per loop iteration
  (`perf stat -r 3`, 200,000 vs 1,200,000 iterations, 83864c9 -> this
  change): `a at: 1` 1,534 -> 1,437 (-97 per primitive send), `node class
  == k` 2,064 -> 1,986, `node class` 1,979 -> 1,894, a user-method unary
  send 1,478 -> 1,479 (unchanged: a user method is not probed). Whole
  programs: protoBaseST's AVL workload 7.78 -> 7.58 x10^9 instructions
  (-2.5 %), `PBAvl check:` x20 3.92 -> 3.87 x10^9 (-1.2 %), the comparable
  suite -0.1 % to -1.0 %, except `exception_latency` +0.3 %: one template
  instance per primitive adds unwind entries (FDEs), and the C++ unwinder's
  FDE search (`_Unwind_Find_FDE`) grows from 4.3 % to 5.5 % of that
  program's instructions.
- **Interpreter round 3 (driven by the protoBaseST/ProtoBase gap
  analysis).** Per operation, in ns beyond the empty loop (the analysis's
  own `ops.st`, 2x10^6 iterations in a method, minimum of three runs),
  round-3 base -> final, CPython 3.14 in brackets: `i * 2` 129 -> 21
  [26], `i \\ 7` 420 -> 24 [37], `i // 7` 378 -> 23 [24], `bitAnd:` 135 -> 20 [29], `Array at:` 237 -> 133 [~0], `Array new:
  4` 2710 -> 292 [113], send 130 -> 114 [42], `block value:` 116 -> 104
  [29]. `perform:with:` 3800 -> 375 ns per call, loop included
  (`benchmarks/micro/vm_ops.st`, self-checking). An instance-variable write
  did not improve measurably (79 -> 112 in the full `ops.st` order, not
  reproduced alone, where it runs 10 % fewer instructions; it is
  protoCore's `setAttribute` and the collector). The changes:
  - `*`, `\\`, `//`, `bitAnd:`, `bitOr:` on two SmallIntegers are computed
    in the engine (opcodes `BIN_INT_MUL` 53, `BIN_INT_MOD` 54, `BIN_INT_QUO`
    55, `BIN_INT_AND` 57, `BIN_INT_OR` 58; overflow, a non-SmallInteger
    operand and a zero divisor fall back to the send). These are Pharo's
    special selectors, and as there (and as for `+`), a method a program
    adds to `SmallInteger` for them is not reached by a SmallInteger
    receiver. `rem:` is not a special selector in Pharo, so it stays a send
    and such a method is reached (review R3-1; 56 is reserved). Tests
    `12-builtins/integer-fast-paths-match-the-send.st`,
    `04-object-model/smallinteger-rem-override-is-reached.st`.
  - An assignment whose value is discarded compiles without `DUP`/`POP`.
    Test `05-messages/assignment-statement-values.st`.
  - The dispatch core indexes the frame's slots directly (bounds checks
    become debug assertions) and pushes SmallInteger and Symbol constants
    without materialising them. The threaded-dispatch jump table is built
    at compile time instead of being filled (256 stores) on every engine
    entry, which every block a primitive evaluates pays; GCC needs
    `--param=max-goto-duplication-insns=32` on that file to keep one
    indirect jump per handler (review R3-4). Against the round-3 base, in
    cycles: `int_sum_loop` (`inject:into:`, 10^5) 106M -> 89M, the same at
    3x10^6 1.63G -> 1.08G. **Measured regression:** a loop whose body is an
    inlined `true ifTrue: [s := i]` (2x10^7) takes about 8 % more cycles
    (4.8-5.0G -> 5.3-5.5G) with 13 % fewer instructions; its cost is the
    shared loop-head dispatch that `JUMP_BACK` returns through, and no
    layout under protoST's control was found that removes it without giving
    back the gain above.
  - `Array new:` builds its storage in one `newList` call and publishes no
    intermediate mutable object.
  - `perform:` to `perform:with:with:with:` are primitives (they built an
    Array for `perform:withArguments:`). Test
    `05-messages/perform-family-primitives.st`.
  - A send no longer probes an immediate receiver or a primitive marker for
    actor and method attributes, and no object at all for the actor
    attribute until the process has created an actor.
  The protoBaseST AVL workload runs 9.5 % fewer user instructions (10.15G
  -> 9.18G) and 3 % less CPU time; its ratios to ProtoBase moved from
  14-25x to 13-22x per operation in one interleaved run and barely in
  another, because its cycles are mostly protoCore's (allocation,
  sparse-list lookup and update, the collector's sweep), not dispatch. A
  send remains about 3x CPython's: the method lookup in protoCore and the
  frame push.
- **`==` and the nil tests never send (protoBaseST review P4).** As in
  Pharo, `==` is compiled to an identity test (`IDENTICAL`, opcode 52) and
  never looked up (Pharo's `ProtoObject>>==`: "No Lookup. Do not override"),
  and `ifNil:`, `ifNotNil:`, `ifNil:ifNotNil:`, `ifNotNil:ifNil:` with
  literal blocks (the nil arm without arguments, the non-nil arm with none
  or one) are compiled inline (`JUMP_IF_NIL` 50, `JUMP_IF_NOT_NIL` 51) under
  the conditions of Pharo's `RBMessageNode>>isInlineIfNil`. An inlined
  `ifTrue:` after `==` needs no Boolean guard. 10^6 iterations in a method
  (`benchmarks/micro/nil_identity.st`, three runs against 4bae623):
  `x == #a ifTrue:` 247-300 -> 121-192 ms, `ifNil:` 1.80-1.97 ->
  1.12-1.20 s, `ifNotNil: [:v|...]` 1.92-2.22 -> 0.97-1.00 s,
  `ifNil:ifNotNil:` 2.39-2.61 -> 0.96-1.07 s. The protoBaseST AVL workload
  runs 4.6 % fewer instructions than at 4bae623 (8.69G -> 8.30G; this
  includes the startup cost of the de-optimised copies, see Fixed); its
  wall-clock per-operation figures are within noise.
  **Semantic change:** a class's own `==` or `ifNil:` is no longer reached by
  these forms; `perform:` and non-literal blocks still send. No class in
  `lib/` or protoBaseST defines either. `ifNotNil:ifNil:` is now also bound
  as a method (it was listed as a nil test but had none). Tests:
  `06-blocks/inlined-nil-tests-values.st`,
  `04-object-model/identity-and-nil-tests-are-not-looked-up.st`; VM.md
  example 19.
- **Control blocks that declare temporaries are compiled inline too.**
  `ifTrue:`, `ifFalse:`, `ifTrue:ifFalse:`, `ifFalse:ifTrue:`, `and:`,
  `or:`, `whileTrue:`, `whileFalse:`, `to:do:` and the nil tests with a
  literal block that declares `| t |` were real closures evaluated by a
  primitive (a closure, a captured dictionary for the variables the block
  shared with its method, and a nested engine per evaluation). Their
  temporaries are now hidden slots of the enclosing frame, as in Pharo
  (`OCASTTranslator>>visitInlinedBlockNode:`), set to nil on every entry of
  the body: each evaluation of a block still starts with its own
  temporaries nil, also an `ifTrue:` arm inside a loop, which Pharo does not
  reset. A block whose argument or temporary a block inside it captures
  stays a real block, so that closure still sees the binding of its own
  iteration. A `[ k < n ] whileTrue: [ | z | z := k. k := k + 1 ]` loop in a
  method went from 446 to 90 ns per iteration; protoBaseST's
  `PBAvl check:` of a 1000-node tree, twenty times, from 6.58 to
  4.30 x10^9 instructions (the scratch `chk.st`). Tests:
  `06-blocks/inlined-block-temporaries.st` (19 rows, shadowing, per-iteration
  closures, a non-Boolean receiver; passes before and after), unit tests
  `Compiler: control blocks with temporaries are inlined`, `... reset to nil
  on every entry` (both failed before), `... whose temporary a block
  captures is not inlined`, `Debugger: an inlined block's temporary is shown
  by its name inside the block` (failed before). LANGUAGE.md §6.4, VM.md
  "Inlined blocks".
  The temporaries of sibling inlined blocks share their hidden slots (a
  method with sixty one-temporary arms recurses as deep as without them:
  `06-blocks/inlined-block-temporaries-share-slots.st`, which overflowed at
  about 9,050 frames when each arm had its own slot). A traceback no longer
  shows a `[] in` frame for a block that is now inlined: the error is
  reported in the enclosing method, at the block's line.
  At a halt inside an inlined block, the debugger showed a temporary of the
  block that was still nil as the method's captured variable of the same
  name; it now shows nil (unit test `Debugger: a nil temporary does not
  show a captured variable of the same name`, failed before).
- **The collection primitives no longer intern their storage keys on every
  call.** `OrderedCollection`, `Set`, `Dictionary`, `Interval` and
  `Association` primitives looked up `__data__`, `__size__` and the
  interval and association keys through protoCore's symbol table on each
  call (UTF-8 validation, `strlen`, hash, compare); the keys are now
  interned once per runtime in `Bootstrap::sym`, as `Array>>at:` already
  did. `oc addLast: i. oc removeLast` went from 8,374 to 6,251 instructions
  per iteration; the symbol-table probe was about 4 % of `PBAvl check:`. The
  other fixed keys interned per call on hot paths (`=`, `hash`, `<=`,
  `initialize`, `__elementsForIteration`, `__data__` outside the
  collections) now come from `Bootstrap::sym` as well.
- **`and:` and `or:` with a literal block are compiled inline (protoBaseST
  review P2).** Like `ifTrue:`, a zero-argument block without temporaries
  is no longer a closure evaluated by a primitive in a nested engine: its
  body is compiled into the enclosing method. 10^6 iterations of
  `((i > 10) and: [ i < 900000 ]) ifTrue: [...]` in a method went from
  8.2-8.6 s to 0.21 s, `or:` from 9.8-10.4 s to 0.19 s, the cost of the
  nested `ifTrue:` they mean (0.19-0.23 s); `benchmarks/micro/and_or.st`.
  The value is the primitive's: `true and: [3]` is 3, the block's value is
  not checked. A non-Boolean receiver gets the real send (see Fixed); a
  non-literal argument (`x and: aBlock`) is still a send. protoST has no
  `and:and:` / `or:or:`, so there are none to inline. Tests:
  `06-blocks/inlined-and-or-values.st`,
  `07-non-local-return/nonlocal-return-from-inlined-and-or.st`, a debugger
  single-step case in `tests/unit/test_debugger.cpp`; `docs/VM.md` 1.4 and
  the opcode table; vm-examples 03, 05, 14 and 18 regenerated.

- **A block costs a quarter of what it did; `isKindOf:` is a primitive; a
  send does less work (protoBaseST review P3).** Profiled with `perf`:
  - A closure was a *mutable* object written by four `setAttribute` calls,
    four publications into protoCore's mutable table, and most of the
    garbage of every block (the sweep was the top symbol of a block loop).
    `PUSH_BLOCK` now builds an immutable child of `BlockClosure` and writes
    its four attributes as one version (`setAttributes`); nothing writes a
    closure afterwards, and a method, which is a closure, is immutable too.
    Two closures of one literal remain distinct objects (test
    `06-blocks/block-closures-are-distinct-objects.st`). A block has no
    instance variables to set: `aBlock instVarNamed: 'x' put: v`, which
    stored the value on the mutable closure of 0.9.x, now signals
    `ModificationForbidden`; without the check the write would have been
    lost silently (test `06-blocks/block-instvar-write-is-refused.st`).
    Instance-variable assignment in a method refuses an immutable receiver
    the same way (the compiler already rejects it in `BlockClosure`
    methods; the plain `STORE_INSTVAR` handler skipped the check until
    16b940d, the grouped write had it).
  - `isKindOf:` was a kernel method (`self class`, then `or:` with a block,
    then `__hasAncestor:`); it is now one primitive over the same ancestor
    test. It uses the receiver's real class, as Pharo's (where `class` is a
    bytecode): a `class` method that answers another class no longer
    changes it (test `04-object-model/is-kind-of-uses-the-real-class.st`,
    which answered `false` for the first case before).
  - Per send: the block fast path tests for a `value`-family selector
    before it probes the receiver for `__bc_ptr__` (every send to an object
    paid that probe); a keyword selector's argument count is counted once
    when the constant is interned, not on every send; `push` / `pop` /
    `peek` are forced inline into `runLoop` (GCC had left them as calls);
    a new frame clears its header and locals but not its operand stack,
    which is never read above its top (protoCore scans every slot as a
    root, so an old value there cannot dangle).

  10^5 iterations in a method, ns per iteration including the loop
  (`benchmarks/micro/blocks_kindof.st`, 0.9.x -> 0.10.0): create a block
  2,200-2,400 -> 600-650; `[ 1 ] value` 2,050 -> 780-870; a block that
  captures the loop variable 4,500-4,700 -> 1,760-1,990; `at:ifAbsent: [0]`
  4,300 -> 790-830; `[ 1 ] on: Error do: [...]` 12,000-15,000 -> 1,280;
  `isKindOf:` 9,500-14,000 -> 260-400 (the `or:` block was most of it). The
  comparable suite (`perf stat -r 3`, instructions / cycles): `fib` -16 % /
  -12..-20 % (two machines' runs; instructions are the stable figure), `attr_lookup` -11 % / -17 %, `exception_latency` -24 % / -27 %,
  `int_sum_loop` -9 % / -2 %, `list_append` -4 % / -5 %. protoBaseST's
  AVL on 1000-element trees: `posAt:` 209-222 -> 151 us, `keyAt:` 128-154
  -> 85 us, `keyPut:` 1,088-1,167 -> 831-841 us; the rest of that cost is
  the number of sends its code makes, at about 0.15 us each.

### Breaking changes

- **Embedder API: a primitive is a `proto::ProtoMethod`.** `PrimitiveRegistry`,
  `STRuntime::registry()` and `registerPrim` are removed. `bindPrimitive` and
  `bindClassPrimitive` take a `proto::ProtoMethod`; a function with the
  `PrimFn` signature becomes one as `primitiveMethod<F>`
  (`bindPrimitive(rt, proto, "sel", primitiveMethod<prim_X>)`). A primitive
  honours protoCore's calling convention for every caller: a call of its
  method cell through protoCore's `call` that does not come from protoST's
  dispatch -- another runtime, in its own space or sharing protoST's, or
  embedder C++ -- runs behind the boundary `__st_send__` gives
  (docs/INTEROP.md §4.3: protoST's context, the handlers of protoST code above
  it hidden, errors leaving as `ProtoException`). protoScala calls protoST
  primitives this way (`umd/protost-interop`, `tutorial/15`). A primitive
  sent named arguments in a call-form send reports `a primitive method takes
  no named arguments` (was `primitive method 'sel' does not accept named args
  in v1`).
- **Embedders must recompile, not relink.** `STRuntime` gained a data member
  (`serial_`, behind the inline `serial()`), so its layout changed: an object
  compiled against an earlier `STRuntime.h` and linked against this release
  misreads the class (a relinked protoScala test executable crashed). The
  embedder API changes listed here require a rebuild anyway.
- **A ProtoSpace hosts one protoST runtime: constructing a second one on it
  throws `std::logic_error`.** In the ecosystem's recommended setup (one
  ProtoSpace per process, runtimes sharing it), two embedders that each
  construct `STRuntime(hostSpace)` now fail at the second construction; they
  must share one `STRuntime`, which the message says. A primitive finds its
  runtime by its context's space (INTEROP.md §4.1 already stated one protoST
  runtime per process); it used to replace the first runtime in the space's
  registry entry, which also sent the first runtime's imports to the second.
  A runtime whose construction fails is unregistered again. Test
  `tests/unit/test_primitive_methods.cpp`.
- **A runtime under construction is reachable only from the thread
  constructing it.** Its space is reserved first (so a second runtime is
  still refused before anything is installed) and published, with its own
  module provider, once everything but the worker pool is in place. Before,
  another thread could find a runtime whose primitives or kernel were not yet
  installed (a foreign importer would take it for the process's sole
  runtime), and the registry entry named the runtime's provider before
  protoCore owned it. Test `tests/unit/test_cross_runtime_provider.cpp`.
- **A unary or keyword send calls a protoCore method attribute** (what a C++
  module or another runtime exports), as a call-form send already did. A unary
  send answered the method cell itself as a value, and a keyword send
  signalled `the attribute is a value, not a method`. A program that kept the
  cell as a function value holds a block over the receiver, or the selector
  for `perform:`, instead (docs/INTEROP.md §3.2).
- **`outer` no longer behaves as `pass`** (see *Fixed*): a program whose
  enclosing handler resumes now continues in the inner handler after
  `outer`, not at the `signal`. `[[(Warning signal: 'w') + 1] on: Warning do:
  [:e | e outer]] on: Warning do: [:e | e resume: 4]` answers 4 (it answered
  5). Code that wanted the old effect sends `pass`.
- **`pass` runs the enclosing handler before unwinding the passing one**
  (see *Fixed*): the passing handler's `ensure:` and `ifCurtailed:` blocks
  now run after the enclosing handler, not before it.
- **A chain of handlers that pass or `outer` outward reaches the engine
  nesting limit at about half the former depth.** Each enclosing handler
  now runs on top of the one that passes (Pharo nests contexts the same
  way). Measured on a Release build, a chain of `Warning` handlers that each
  pass (or `outer`) to a resuming outermost handler completes up to 497
  levels; f799ab9 completed 995. Past that the limit's catchable `Error`
  arrives once, at the handler that could not start (S23); `Error` chains
  still complete, because the limit `Error` goes to the next `on: Error`
  handler. LANGUAGE.md §8.4.
- **`resume:` of a non-resumable exception signals `IllegalResumeAttempt`,
  which is not an `Error`.** It raised a plain `Error`, so `on: Error do:`
  caught it; catch it with `on: IllegalResumeAttempt do:` or `on: Exception
  do:`. Unhandled, it still ends the program with `cannot resume a
  non-resumable exception`.
- **A class's `isResumable` override decides resumability**, and
  **`retryUsing:` runs the replacement under the same handler** (see
  *Fixed*, D54 and D55).
- **MessagePack nesting depth is 1024 (was 512)**, encode and decode, from
  protoIO 0.5.0's default: msgpack-python 1.2's unpacker limit and the record
  depth ProtoBase format 4 requires every reader to accept since ProtoBase
  v2.0.0rc2 (a value nests up to 1022 containers, the record envelope adds 2).
  A structure 513 to 1024 deep that signalled `Error` now encodes. Test
  `15-binary/msgpack_depth_boundary.st` pins 1024 / 1025.
- **A structure nested too deep signals `MessagePackDepthExceeded`**, a new
  `Error` subclass, on encode and decode (protoIO 0.5.0's
  `Error::Kind::DepthLimit`), where it signalled a plain `Error`. `on: Error
  do:` still catches it; protoBaseST reports ProtoBase's `MAX_VALUE_DEPTH`
  text from the class instead of matching the message.

- **An `Array` of Integers is no longer bytes (D45, ruling R11).** As the
  0.9.0 deprecation warning announced, every write that takes bytes or a
  String refuses an `Array`: `FileReference >> contents:`, `appendContents:`
  and `binaryContents:`, `IOStream >> nextPutAll:` and `nextPutBytes:`
  (standard streams, file streams and sockets, TLS included) and UDP `send:`.
  The `Error` names the selector that was sent, says "an Array is not bytes"
  and names the replacement, `ByteArray withAll: anArray` (or a literal
  `#[1 2 3]`); nothing is written. The warning and its code path are
  gone. Tests: `14-io/files_bytes_array_refused.st` (was
  `files_bytes_array_deprecated.st`), `14-io/net_udp_array_refused.st`;
  `files_bytes_bad_array.st` now expects the Array refusal, and
  `http_chunked_utf8.st` passes a `ByteArray` literal.
- **A class no longer answers its instances' methods (D52, superseding part
  of D5).** Until now a class object reached its own instance-side protocol:
  `Foo greet` ran `Foo >> greet` on the class, `Foo = Foo` ran an
  instance-side `=`, `anInstance new` made a sibling, and `Array at: 1` reached
  the Array primitive. Each of these is now `doesNotUnderstand` (or, for `=`,
  Object's identity), as in Pharo. Code that relied on it must define the
  method on the class side (`Foo class >> greet`). Related changes:
  - The class protocol (`new`, `basicNew`, `newChild`, `subclass:`..., `name`,
    `superclass`, `selectors`, `canUnderstand:`, `addBehavior:`, and the
    `reflection.st` methods `instVarNames`, `inheritsFrom:`, `subclasses`,
    ...) moved from `Object` to the new class `Behavior`; `Class` and
    `Metaclass` are new globals. An instance no longer understands `new`.
  - `canUnderstand:` describes the receiver's instances, as in Pharo
    (`Array canUnderstand: #at:put:` true, `Array class canUnderstand:
    #at:put:` false); `respondsTo:` describes the receiver.
    `Foo class class` is `Metaclass`, `Object class superclass` is `Class`.
  - The built-in constructors are bound on their metaclasses only (the
    double binding of the first K14 fix is gone), and `Exception signal` /
    `signal:` stay class-side messages that build the instance.
  - The kernel's 37 `isClassObject` guards against a class running an
    instance method are removed (`calendar.st`, `decimal.st`, `printing.st`,
    `reflection.st`, `fraction.st`, `string.st`, `character.st`);
    `Random seed:`, `Association key:value:` and `Notification signal:` are
    class-side methods.
  - A send to a class costs one lookup again (the first K14 fix added a
    second).
- **An embedder of a runtime that owns its space catches `STUncaughtError`
  (K20).** `STRuntime()`'s `runTopLevel`, `loadModuleFromFile`,
  `importModuleFile` and `loadModule` called by the embedder raise
  `protoST::STUncaughtError` (a `std::runtime_error`) for an unhandled error
  instead of `UnhandledSTException`; code that caught `proto::ProtoException`
  there must catch `STUncaughtError` (or `std::exception`), and code that
  needs the exception object must run the runtime in its own space
  (`STRuntime(proto::ProtoSpace&)`).

## 0.9.1 — on protoCore 3.6.0 (2026-11-13)

**Built, tested and released against protoCore 3.6.0** (SOVERSION 5,
unchanged; `protoCore.h` changed only in comments). No source change was
needed. The declared minimum for a build from source stays **protoCore
3.4.0**, which CI's floor entry still builds; the `.deb` is built against the
3.6.0 package, so it depends on `protocore (>= 3.6.0)` through protoCore's
shlibs file, besides the declared `protocore (>= 3.4.0), protocore (<<
4.0.0)`. CI pins protoCore tag `v3.6.0` on Linux, macOS, Windows and the
ThreadSanitizer job; protoIO stays pinned to `v0.4.0`.

**What 3.6.0 changes for protoST's lists.** `Array`, `OrderedCollection` and
`Bag` wrap a `ProtoList`, and so do an actor's mailbox batches. In 3.6.0 every
`ProtoList` of more than 5 elements is a relaxed radix balanced (RRB) tree
instead of a persistent AVL tree with one element per node; every operation
is still persistent and O(log n). protoCore's own measurements at 100,000
elements: indexed read, append at the end, `at:put:`, removal from the end
and iteration are faster (random `getAt` 586 ns to 36 ns, `appendLast` 777 ns
to 30 ns); prepend, insertion and removal in the middle, slicing and
concatenation are 1.2x to 2.7x slower, and `extend` up to 4.5x slower at
1,000 elements. In protoST terms, `add:`/`addLast:`, `at:`, `at:put:`,
`removeLast` and `do:` are on the faster side; `addFirst:` is on the slower
side, and so are `add:beforeIndex:` and `removeAt:` (written in Smalltalk,
they rebuild the tail with `addFirst:`), as is the slice a mailbox cursor takes
of the unread part of a batch when a turn ends early. protoCore 3.6.0 also lets
the adaptive heap controller measure the collector's throughput from narrow
sweeps, so a single stalled mutator no longer keeps the soft limit at its
starting value.

Measured against protoST built on protoCore 3.5.2, interleaved
(`benchmarks/compare_builds.py`, median of 5, same output on both sides):
`list_append` -18 %, `parallel_speedup` (pool) -21 %, `saturation_big`
(6 workers) -14 % in wall time; `range_iterate` +8 % slower, a loop that builds
no list, so the cause is not established; the other benchmarks within
±2 %. No benchmark exercises the slower operations (prepend, insertion,
slicing, concatenation) on its own, so their cost in protoST programs is not
measured here.

### Changed

- CI pins protoCore `v3.6.0` (was `v3.5.2`); the floor entry stays on
  `v3.4.0`.
- Version 0.9.1 in the REPL banner, the HTTP client's `User-Agent` and the
  install guide.

### Verification

- `ctest` on Linux (`build_release`, `ctest -j2`), against protoCore 3.6.0
  (the `v3.6.0` tag, built from source; `ldd` resolves `libprotoCore.so.5` to
  that build) and protoIO 0.4.0: 1291 cases, all passing, none skipped (685
  conformance programs, 494 unit tests, 44 examples, 42 CLI tests, 23
  documentation checks, 3 UMD host cases).
- The ThreadSanitizer label was not run locally for this release; CI's gating
  TSan job runs it against a TSan build of protoCore 3.6.0.

## 0.9.0 — bytes, binary files, encodings, MessagePack and timers (2026-11-10)

Released 2026-11-10.

**Requires protoIO 0.4.0** (tag `v0.4.0`; the declared minimum for a build
from source, `PROTOIO_MIN_VERSION`; a 0.3.x checkout is refused at configure
time): the `BinaryFile` end guard is protoIO's `file::EndGuard`. **Built and
tested against protoCore 3.5.2** (SOVERSION 5), which fixes a race in
`ProtoSpace::newThread` that protoST reaches by starting workers from worker
threads (`KNOWN_ISSUES.md` K10). The declared protoCore minimum for a build
from source stays 3.4.0, which CI's floor entry builds; the `.deb` is built
against the 3.5.2 package, so it depends on `protocore (>= 3.5.2)` through
protoCore's shlibs file, besides the declared `protocore (>= 3.4.0),
protocore (<< 4.0.0)`. CI pins protoCore `v3.5.2` and protoIO `v0.4.0` on
Linux, macOS and Windows. Design record:
`docs/superpowers/specs/2026-11-09-bytes-files-timers-design.md`; the language
reference is `docs/LANGUAGE.md` §12.12, the tutorial is chapter 15 (§15.11)
and chapter 10 (§10.12), and the deviations are STATUS D41-D48.

### Breaking changes

- **`binaryContents`, `IOStream >> nextBytes:` and UDP `receiveBytesTimeout:`
  answer a `ByteArray`, not an `Array` of Integers.** A program that compares
  the result with `#(0 1 255)` must compare with `#[0 1 255]`, or call
  `asArray`. `printString` of the result is `#[0 1 255]`.
- **An `Array` of Integers as a binary *argument* is deprecated** (`binaryContents:`,
  `nextPutBytes:`, UDP `send:`): it still works in 0.9.0 and prints one line on
  stderr per process; it is refused from **0.10.0**.
- **`binaryContents: nil` and `binaryContents: 42` now fail** with
  "a String or a ByteArray was expected". They used to write an empty file
  without a word. A non-byte in an Array fails as before.
- **`on:do:on:do:` searches its pairs in written order**, the first pair
  first, as the clauses of a try/catch: `[1/0] on: ZeroDivide do: [:e | 1]
  on: Error do: [:e | 2]` answers `1`; 0.8.1 answered `2` (it searched the
  second pair first). And the two pairs of one construct no longer catch each
  other: an exception signalled, or passed, by one pair's handler goes to an
  enclosing handler; in 0.8.1 the other pair could take it. Pharo has no
  `on:do:on:do:`; this is protoST's extension, now with the order of
  `try`/`except` (LANGUAGE.md §8.3).
- **Indices** (details under *Fixed*):
  - an Integer index out of range signals `SubscriptOutOfBounds` everywhere,
    however large: the indexing methods written in Smalltalk (`Interval`,
    `OrderedCollection>>removeAt:` and `add:beforeIndex:`,
    `ByteArray>>copyReplaceFrom:to:with:`) signalled a plain `Error`, and an
    index of 2^63 or more `ArithmeticError`;
  - a non-Integer index signals `Error` "... the index: an Integer was
    expected": a Float index raised protoCore's `InvalidArgument` (so a
    handler for `InvalidArgument` no longer catches it), and
    `NumericInterval>>at:` accepted one;
  - a `Character` index is refused, as in Pharo; it was read as its code
    point (`#(10 20 30) at: (Character value: 2)` answered `20`).
- **`BinaryFile`**: `truncateTo:` is refused while any `writeAt:bytes:` runs
  on the same object (the end guard covers in-file writes too), and `append:`
  on a file that is not a regular file (a FIFO, a pipe, a device) signals
  `FileSystemError` and writes nothing (details under *Changed*).
- `NUL` is kept in strings now (see below), so a program that relied on text
  being cut at a NUL sees the whole text; diagnostics (the uncaught error, an
  unhandled `Warning`, an unobserved actor error, parse and compile errors)
  print it whole too.
- **A string handed to the OS that contains NUL signals `Error`** ("... must
  not contain NUL", as CPython's `ValueError`): a path, an argv element, a
  shell command line, an environment name or value, a host name, a module
  name. The OS reads such a string only up to the NUL, so `BinaryFile open:
  'victim', NUL, '.evil'` used to create `victim` (`KNOWN_ISSUES.md` K12).

### Added

- **`ByteArray`**: an immutable value with the literal `#[1 2 255]` (also
  nested in `#(...)`), `new:`, `withAll:`, `fromHex:`, `hex`, `,`,
  `copyFrom:to:`, `copyReplaceFrom:to:with:`, `=`, `hash` (usable in `Set` and
  as `Dictionary` key), `readStream`, `writeStream` and `WriteStream on:
  ByteArray new` (`nextPut:`, `nextPutAll:` and `<<` taking a `ByteArray`
  only, `contents`);
  `String >> utf8Encoded` and strict `ByteArray >> utf8Decoded`. Deviations
  from Pharo: D41, D42.
- **Numbers in bytes**: `unsignedByteAt:`, `unsignedShortAt:bigEndian:`,
  `unsignedLongAt:bigEndian:`, `unsignedLong64At:bigEndian:`, the signed
  versions (with `signedByteAt:`), `float32At:bigEndian:`,
  `float64At:bigEndian:`, and on a byte stream `nextPutUnsigned:width:bigEndian:`,
  `nextPutSigned:width:bigEndian:`, `nextPutFloat32:bigEndian:`,
  `nextPutFloat64:bigEndian:`. A value that does not fit signals `Error`
  (D43). All 168 vectors of `protoIO/tests/vectors/packing.json` pass.
- **Checksums and digests**: `crc32`, `crc32Continuing:`, `CRC32 combine:with:length:`,
  `blake2b:`, `blake2b:key:`, `sha256`, `HMAC sha256Key:message:`,
  `base64Encoded`, `base64Decoded` (strict, D44). The vector files of protoIO
  pass in full; the generator is `tests/conformance/15-binary/gen_vectors.py`.
- **`BinaryFile`**: a positionless file with `open:options:`, `append:`,
  `readAt:size:`, `writeAt:bytes:`, `size`, `truncateTo:`, `sync`, `dataSync`,
  `tryLock`, `lock`, `unlock`, `close`; `FileSystem replace:with:` and
  `syncDirectory:`; the new `InternalError`. The lock is the one ProtoBase's
  `OwnerLock` takes. One appender at a time per file: a concurrent `append:`
  signals `Error` (D46, `KNOWN_ISSUES.md` K8).
- **`MessagePack`**, `MessagePackMap`, `MessagePackExt`: `encode:`, `decode:`,
  `decodeFirst:`, `decodeOrdered:`; all 70 vectors pass, and documents are
  exchanged with CPython's `msgpack` in both directions (D47).
- **Future deadlines**: `Future after:`, `within:`, `waitWithin:` and
  `TimeoutError`, on one timer thread per runtime that never runs Smalltalk
  code (D48).
- **A conformance test can be skipped visibly**: a program whose last value
  starts with `SKIP: ` makes the runner exit 77 and CTest report *Skipped*
  (`tests/conformance/README.md`).
- New CLI tests `cli_binary_lock`, `cli_binary_lock_protobase` and
  `cli_binary_interop` (the last two skip visibly without `python3`).

### Fixed

- **Strings keep NUL**: text read from a file or a stream, `Character asString`
  (`(Character value: 0) asString` used to be empty), `,`, `copyFrom:to:`,
  `asUppercase`, `reversed`, `substrings`, `trimBoth`, `copyReplaceAll:with:`,
  `asSymbol`, `perform:` and a string literal that contains a NUL were all
  cut at the first NUL through `c_str()`. They are built with an explicit
  length now. So are the texts of native errors: protoST throws `NativeError`,
  which keeps the whole message, and every site that turns one into a
  Smalltalk error reads it whole (`nativeErrorText`), so `ByteArray fromHex:
  '0', NUL, 'zz'` no longer reports `ByteArray fromHex: '0`. The command line
  and the REPL print diagnostics (the uncaught error, an unhandled
  `Warning`'s text, the unobserved actor error, parse and compile errors,
  REPL commands) and printed values whole as well
  (`KNOWN_ISSUES.md` K7, resolved).
- **Every index handed to a protoCore list goes through `listIndex`**, which
  refuses an index past `INT_MAX` with an `Error`; about 30 sites narrowed it
  with `static_cast<int>`, which would have read or replaced the wrong
  element of a list with more than 2^31 - 1 elements. An index past the int
  range on a small collection (`#(1 2 3) at: (2 raisedTo: 32) + 1`) was
  already refused by the bounds check and still is.
- **One rule for every index: an Integer out of range, however large,
  signals `SubscriptOutOfBounds`; anything else signals `Error`** "... the
  index: an Integer was expected".
  - An index of 2^63 or more (or a negative `LargeInteger`) signals
    `SubscriptOutOfBounds`, with its exact digits; it raised `ArithmeticError`
    ("LargeInteger value exceeds long long range").
  - The primitives read their index through one reader
    (`src/primitives/IndexArg.h`): `at:` of `Array`, `OrderedCollection`,
    `Interval` (the native one, with SmallInteger bounds and an exact
    stride) and `String`; `at:put:` of `Array` and `OrderedCollection`;
    `copyFrom:to:` of `String` and `ByteArray`; `ByteArray at:`; and the
    packed reads of `ByteArray` (`unsignedByteAt:`, `signedByteAt:`, and
    `unsignedShortAt:bigEndian:`, `signedShortAt:bigEndian:`,
    `unsignedLongAt:bigEndian:`, `signedLongAt:bigEndian:`,
    `unsignedLong64At:bigEndian:`, `signedLong64At:bigEndian:`,
    `float32At:bigEndian:`, `float64At:bigEndian:`).
  - The indexing methods written in Smalltalk follow the same rule
    (`Object>>__checkIndex:between:and:for:`): `at:` of every other
    `Interval` (a `NumericInterval`: empty or single-element, an inexact
    stride, Float, Fraction or LargeInteger bounds; and so its `first` and
    `last`), `OrderedCollection>>removeAt:` and `add:beforeIndex:`, and
    `ByteArray>>copyReplaceFrom:to:with:`. They signalled a plain `Error`
    for an index out of range (`(1 to: 0) at: 1` reported "Interval>>at::
    index 1 out of range 1..0", with a doubled colon), and
    `NumericInterval>>at:` accepted a Float index (`(1 to: 5 by: 0.5) at:
    1.0` answered `1.0`). `copyFrom:to:` of `Array`, `OrderedCollection` and
    `Interval` reads its elements with `at:`, so it follows the rule too.
  - **A Character index is refused**, as in Pharo: `asLong` read it as its
    code point, so `#(10 20 30) at: (Character value: 2)` answered `20` and
    `'abcdef' copyFrom: (Character value: 2) to: 3` answered `'bc'`. A
    Float index, refused before by protoCore's `InvalidArgument`, is now
    the same `Error`, so a handler for `InvalidArgument` no longer catches
    a non-Integer index.
- **`STRuntime::enqueueTask` had no consumer**: a task put on the live
  registry's list was never run and the list grew for ever. `drainOne` now runs
  queued tasks first (`runOneTask`); the timer service uses it.
- **A worker at the helping cap no longer starves timers**: a `waitWithin:`
  nested in a block of 200 actors waited for ever, because every worker had
  reached the cap of buried actors and nobody ran the settles. A worker past
  the cap still runs queued tasks.
- **A wait inside a `thenDo:` callback** (no current actor, on a pool worker)
  no longer uses the main thread's single wait slot: it helps other work like
  a nested wait does.
- **An actor error that arrives after a `within:` deadline is reported**:
  `within:` observed its receiver, so such an error reached nobody and was
  never reported as unhandled.
- Argument errors name the selector once ("`Future class>>after: the
  milliseconds is out of range`", not "`Future after:: ...`"), and a
  `LargeInteger` where a `SmallInteger` is needed is "out of range", not "an
  Integer was expected". A descriptor, port, pid or signal beyond a C `int` is
  refused instead of being narrowed silently.
- Iterating a collection while a block replaces its storage kept raw pointers
  across allocation in `forEachElement`, `dictForEachEntry` and
  `dictionaryEntries`; the snapshot is rooted now.
- **A data race in the debugger**, found by the ThreadSanitizer job: two
  threads resuming from a DAP stop at once both wrote the debugger's
  `lastCommand_`, a single debugger-wide copy of the resume command that
  nothing read. The command is applied to the resuming thread's own stepping
  state, so the shared field is gone. Every debugger test (`cli_debugger`,
  `cli_repl` and all `cli_dap*`) now carries the `tsan` label.

### Changed

- `lib/kernel/io.st`'s binary selectors and docs speak of `ByteArray`;
  `docs/STATUS.md:323` ("Binary data is an Array of integers") is corrected.
- Version 0.9.0 in the REPL banner and the HTTP client's `User-Agent`.
- Digests, CRC-32 and base64 over 64 KiB or more run outside the collector's
  quorum, so they never hold up a collection. The decision is one function
  (`runDigest`, `src/primitives/DigestRunner.h`) that every digest primitive
  calls. A unit test calls `runDigest` directly and observes the unmanaged
  state from inside the digest on both sides of the threshold; that each
  primitive calls it, with its input's size, is shown by the code, not by a
  test.
- **The `BinaryFile` end guard is protoIO's** (`file::EndGuard`, protoIO
  0.4.0), and it now covers in-file writes too: `truncateTo:` is refused while
  any `writeAt:bytes:` runs, so a write judged inside the file can no longer
  land past the end of a file a concurrent `truncateTo:` cut (that race was
  the caller's before). The refusals name their selector
  (`BinaryFile>>append:`, `writeAt:bytes:`, `truncateTo:`). A unit test
  holds each use of a `BinaryFile`'s own guard and runs the three primitives
  from Smalltalk, so it shows which use each takes and every refusal text.
  `append:` on a file that is not a
  regular file (a FIFO, a pipe, a device) signals `FileSystemError` and
  writes nothing.

- **ThreadSanitizer build and label.** `-DPROTOST_TSAN=ON` builds protoST,
  and the sibling protoIO, with `-fsanitize=thread`; `ctest -L tsan` runs the
  580 tests that exercise more than one thread, with TSan's reports written
  to files and checked by a fixture at the end (`docs/INSTALLATION.md`,
  "Running the tests under ThreadSanitizer"). CI runs it in a `tsan` job
  that gates, against a TSan build of protoCore 3.5.2 (3.5.0 has a race in
  `newThread`, K10).

### Known limitations (not defects of this release)

K8 to K10 in `KNOWN_ISSUES.md`: what the `BinaryFile` end guard cannot see
(another `BinaryFile` object, another process), timers and exit, what the
tests do not prove (a clean ThreadSanitizer run covers the interleavings it
saw, not all of them; `InternalError` cannot be forced from a program, so its
mapping is tested from C++; the macOS and Windows behaviour of the visible
skip is confirmed only by CI), and K13, a mailbox batch of more than 2^31 - 1 messages, which no program can
reach and which would be lost. K12 (protoIO did not refuse a NUL in an OS
string) is resolved by protoIO 0.4.0, and K11 (no structural list split) by
protoCore 3.5.1. The `Array` argument deprecation ends
in 0.10.0 (D45; it did).

## 0.8.1 — on protoCore 3.5.0 (2026-10-31)

**Built and tested against protoCore 3.5.0** (SOVERSION 5, unchanged from 3.4.0). The declared minimum for a build from source stays **protoCore 3.4.0**, which CI's floor entry still builds; the `.deb` is built against the 3.5.0 package, so it depends on `protocore (>= 3.5.0)` through protoCore's shlibs file, besides the declared `protocore (>= 3.4.0), protocore (<< 4.0.0)`. CI pins protoCore tag `v3.5.0` on Linux, macOS and Windows.

protoCore 3.5.0 changed `ProtoSet` and `ProtoMultiset` (collision buckets, pointer-identity equality, a multiset iterator that returns elements). protoST uses neither: `Set` and `Dictionary` keep a `ProtoMap` through protoCore's hashed-collection helper with Smalltalk's `=` and `hash`, and `Bag` a `ProtoList` with one slot per occurrence. No source change was needed.

### Changed

- Comments and docs no longer claim that a `ProtoMultiset` cannot be iterated to recover its elements, which is false from protoCore 3.5.0; they give the reason that still holds (`ProtoMultiset` and `ProtoSet` compare by pointer, a `Bag` and a `Set` by `=`), and no longer describe `Set` as ProtoSet-backed or `Bag` as ProtoMultiset-backed (#9).
- Version 0.8.1 in the REPL banner, the HTTP client's `User-Agent` and the install guide.

## 0.8.0 — on protoCore 3.4.0 (2026-10-31)

**Requires protoCore 3.4.0** (SOVERSION 5), the declared minimum for a build from source; the `.deb` depends on `protocore (>= 3.4.0)`. protoCore 3.4.0 removed `ProtoContext::pendingRoot`, which changed `ProtoContext`'s layout and so the library's SOVERSION: a protoST built against 3.4.0 does not load an older `libprotoCore`, nor the reverse. protoST needed a rebuild, no source change, for it. CI pins protoCore tag `v3.4.0` on every job; the floor job builds the same commit for now (no older protoCore satisfies SOVERSION 5) and stays on 3.4.0 when the pin moves on. protoIO's floor is 0.2.3.

This release brings a guest mode in another runtime's ProtoSpace, the Debug Adapter Protocol server grown into a usable debugger (exception, conditional, hit-count and log breakpoints, per-thread stops, stepping by call depth, remote launch and path mappings) with VS Code extension 0.5.1, `docs/VM.md` with `protost --disasm`, fixes to five VM bugs and to four defects found while preparing the FAST workshop, `nextLine` reading buffered lines without leaving the collector's quorum, and fewer allocations on the registry and class-rebuild paths.

- **Live registry entries are keyed by an interned symbol.** The pointer key
  of every `registryAdd`, `registryRemove` and startup pin was built as a
  heap string, which protoCore then interned on its slow path (97,508 such
  calls in the test suite); `createSymbol` gives the same key directly, and
  the transient pins around the key are gone.
- **Own attributes are enumerated with `processOwnAttributes`.** `addBehavior:`
  (copying the old class's own attributes onto the rebuilt class) and the
  REPL's snapshot of global names no longer walk `getOwnAttributes` with a
  sparse-list iterator; no iterator cells are allocated.
- **CI: the macOS job runs on `macos-15`** (arm64), since GitHub retires the
  macOS 14 images on 2026-11-02.
- **FAST workshop material** (2026-11-12): slides, guide and exercises under
  `docs/talks/2026-11-12-fas-workshop/` (Spanish; moved to
  `docs/talks/2026-12-03-fas-workshop/` for the 2026-12-03 workshop).

- **Four defects found while preparing the FAST workshop, fixed** (STATUS S32-S35).
  (1) A call-form `name(` needs its `(` right after the name: a method ending in
  `^ y` followed, after a blank line, by a statement starting with `(` took that
  statement as `y(...)`'s arguments inside the method, silently; a unary method
  whose body began with `(` on the next line parsed as a call-form declaration.
  (2) `super` finds the defining class by identity (a `__class_id__` stamped at
  `__installMethod:as:`), not by name: `m Figure subclass: #Figure` made the
  imported `Figure`'s `super` recurse until the stack depth was exceeded.
  (3) `SmallInteger` is protoCore's 54-bit immediate: `maxVal` is 2^53 - 1 (it
  said 2^55 - 1) and `class` reads the tag, so a heap integer between 2^53 and
  2^55 no longer claims to be a `SmallInteger`. (4) `BlockCannotReturn` no
  longer says the home method has returned when the block was sent to another
  actor and its home is waiting: the text names both cases. New conformance
  programs `03-grammar/call-form-paren-must-touch-name`,
  `11-modules/super-resolves-by-identity-not-name`,
  `10-actors/nonlocal-return-to-another-actor`; `integer-bounds-bits-roots`
  updated. The first three fail on 0.7.0. 1,136 of 1,136 tests pass (Windows,
  MSVC).

- **`nextLine` takes a buffered line without leaving the collector's
  quorum.** `__fdReadLine:` (and so `nextLine`, `nextLineMax:`, `linesDo:`,
  `lines` and `Stdio stdin nextLine`) first asks protoIO's
  `readBufferedLine`, which answers only from the read-ahead buffer and never
  reads or waits, and enters `blocking()` (the worker-pool accounting and the
  `UnmanagedScope`) only when a read is needed, as protoClojure's `line-seq`
  does (its M49). Semantics are unchanged: both calls take lines off the same
  buffer. protoIO's floor rises to **0.2.3** (CMakeLists.txt, INSTALLATION.md).
  Measured on a 115 MB, 1,446,319-line log with a grep-shaped script
  (counts verified on every run): `UnmanagedScope` entries per 25,078 lines
  fell from 25,097 to 51 (gdb hit count), but wall time did not move —
  medians of 5 interleaved rounds, stdin 6.25 -> 6.17 s, file 6.56 -> 6.83 s,
  within the rounds' spread — and `perf stat -r 3` shows -1.2 % instructions,
  -0.2 % cycles: protoCore 3.3.1 already made the scope's entry cheap. The
  benchmark suite (`compare_builds.py`, 5 runs) shows no regression. New
  tests: `conformance/14-io/files_lines_buffered.st` (lines across many
  refills with LF and CRLF, a line longer than the buffer, a last line
  without a newline, `nextLine` mixed with `next:`, `atEnd` and `upToEnd`,
  `nextLineMax:` refusing a buffered line) and three stdin cases in
  `cli_io`. 1,134 of 1,134 tests pass, also with
  `PROTOCORE_GC_CONTEXT_THRESHOLD=200`.
- **CI builds against protoCore 3.3.1** (tag `v3.3.1`, `5a8cd7c7`) on
  Linux, macOS and Windows; the floor job stays on 3.0.0.
- **CI builds against protoIO 0.2.3** (`7920332`): reading a line no longer
  moves the rest of protoIO's 64 KiB read buffer to its front, which
  `readLine` / `nextLine` paid once per line. No protoST code changed in
  that step. Full suite: 1,132 of 1,132 tests pass against it (protoCore
  3.3.0, Linux).
- **The five VM bugs found while writing `docs/VM.md`, fixed.** (1) A `super`
  send is now its own instruction: the compiler pushes `self`, the arguments,
  then `SEND_SUPER`, so `super foo: self bar` runs the inherited `foo:` with
  the override's `bar` (it ran the override of `foo:` with the inherited
  `bar`), and every part of a cascade to `super` is a super send (only the
  first was). `PUSH_SUPER` and the frame flag it armed are gone; `super` as a
  value is `PUSH_SELF`, and `super name(...)` is a compile error instead of a
  send to `self`. (2) An inlined `to:do:` evaluates its receiver once (it
  evaluated it again for the value of the expression). (3) An inlined
  `ifTrue:`, `ifTrue:ifFalse:`, `whileTrue:` or `to:do:` body, and a
  call-form default, may be of any length: a jump whose distance does not
  fit in a byte is widened with `EXTEND` prefixes (it was a compile error
  past 255 words). (4) A frame's operand stack is sized from the deepest
  point of its code, floored at the former 48 slots, so expressions nest as
  deeply as written (60 levels failed); an overflow in a hand-built module
  is a catchable `Error`. (5) A keyword message may have any number of
  parts (9 or more failed at run time, past every `on:do:`). Errors the
  engine raised as bare C++ exceptions during a send (a method's arity, a
  value attribute sent a keyword message, an unresolvable `super`) are
  catchable `Error`s now. Removed as dead: the opcodes `NOP`, `PUSH_SUPER`,
  `DUP_RECEIVER` and `HALT` (their numbers stay reserved), the constant
  kinds `BlockRef`, `NilK`, `TrueK`, `FalseK`, and the empty
  `Compiler::patchJumpToHere`; the engine's local-slot check reads the whole
  wide operand. `protost --disasm` prints `stack N (deepest D)`. New
  conformance programs: `05-messages/super-send-argument-is-a-self-send`,
  `super-cascade`, `send-with-many-arguments`,
  `send-many-arguments-not-understood-is-catchable` (replacing
  `send-more-than-8-args-error`), `06-blocks/to-do-receiver-evaluated-once`,
  `inlined-bodies-longer-than-255-words`, `03-grammar/deep-expression-nesting`.

- **`docs/VM.md`: the virtual machine, documented for contributors, and
  `protost --disasm`.** A reading order through the source (parser,
  compiler, bytecode module, engine, primitives); the instruction encoding,
  the frame layout, closures and captured variables, the calling
  conventions, safepoints, exceptions and contexts; all 47 opcodes (43
  emitted, 4 never: `NOP`, `SEND_SUPER`, `DUP_RECEIVER`, `HALT`) with
  operand, stack effect, semantics and the construct that emits them; 18
  worked examples; how to add an opcode and a primitive; and the oddities
  found on the way. `protost --disasm script.st` prints the bytecode of the
  script and of every block and method body, then runs it
  (`src/runtime/Disassembler.cpp`). Every listing in VM.md is real output:
  the sources and golden listings live in `docs/vm-examples/`, and the ctest
  `docs/vm-examples` fails when a listing, or VM.md's copy of it, drifts.
  Five bugs found while writing it are listed in VM.md §6 and not fixed
  here: `super foo: self bar` sends `bar` to the superclass and `foo:`
  normally; an inlined `to:do:` evaluates its receiver twice; an inlined
  body over 255 words is a compile error; expressions nested deeper than the
  48-slot operand stack, and sends of more than 8 arguments, fail with an
  error `on:do:` cannot catch.

- **VS Code extension 0.5.1: integration tests, and two launch fixes they
  found.** `editor-integration/vscode/test/` runs the extension in a real VS
  Code Extension Development Host (`npm install && npm test`; the extension
  README's "Testing the extension"): a local launch with a breakpoint, stack,
  a local and stdout; F5 without a launch.json; the executable lookup; a
  remote launch through WSL with pathMappings; the refusal without them; the
  `raised` exception filter; the launch schema and snippets. CI runs the
  local ones on Linux under xvfb. Fixed: a refused launch (no `program`, a
  bad `remote`, `remote` without `pathMappings`) waited for the user to close
  the error notification, so the launch stayed pending as long as it was not
  dismissed; it now ends at once. A `protost.path` naming a file that does
  not exist is refused with a message naming the setting, instead of a bare
  spawn error. The language's `firstLine` pattern (`^#!.*\bprotost\b`) was
  written with JSON `\b` escapes, which are backspace characters, so a
  `#!...protost` first line never selected the language; it is `\\b` now.
- **Windows: the REPL can be interrupted when it was started with Ctrl-C
  ignored.** A process started in a new process group (ctest, a background
  start, some IDE terminals) inherits "ignore Ctrl-C", and no handler then sees
  it: an endless evaluation in the REPL could not be stopped. The REPL now
  takes Ctrl-C back (`SetConsoleCtrlHandler(nullptr, FALSE)`), as on POSIX its
  SIGINT handler replaces an inherited SIG_IGN; a script keeps the inherited
  disposition on both. `cli_sigint` runs on Windows as
  `test_cli_sigint_windows.py` (a console of its own, GenerateConsoleCtrlEvent:
  a script ends with STATUS_CONTROL_C_EXIT, the REPL is interrupted and goes
  on), and tutorial chapter 15's `env.st` asks the platform's shell in its own
  syntax (`%PUMP_MODE%` in cmd.exe): Windows CI excludes no test.
- **DAP: remote debugging and sources without a local file**
  (docs/debugging.md "Remote debugging", "Sources without a file").
  `launch` takes `pathMappings` ([{localRoot, remoteRoot}], longest prefix,
  either separator, any drive-letter case) and `cwd`; the adapter translates
  every path both ways. A file under no mapping -- the protoST library of a
  remote protost -- comes back as a `sourceReference` served by the new
  `source` request, and breakpoints on it work. Breakpoints now resolve by
  file in every loaded module (kernel, imports; a later import arms them and
  sends a `breakpoint` event) -- before, every source's lines were looked up
  in the program. New `loadedSources` request and `loadedSource` events;
  kernel frames are deemphasized. Test: cli_dap_sources; tried end to end from
  Windows into WSL.
- **VS Code extension 0.5.0**: `remote: {command, path}` launches protost
  through ssh / wsl / docker exec (with `pathMappings`, required);
  configuration snippets "Launch over SSH" and "Launch in WSL";
  `extensionKind: ["workspace"]` for Remote - SSH / WSL / Dev Containers.
  docs/debugging.md also covers JetBrains IDEs through LSP4IJ.
- **DAP: conditions, hit counts and logpoints** (docs/debugging.md).
  The exception filters take a condition (`supportsExceptionFilterOptions`),
  a Smalltalk expression with the exception bound as `ex`
  (`ex isKindOf: ZeroDivide`); line breakpoints take a `condition`, a
  `hitCondition` (`N`, `== N`, `>= N`, `> N`, `< N`, `<= N`, `% N`; anything
  else is unverified) and a `logMessage` with `{expr}` interpolation. They are
  evaluated on the thread that reached the breakpoint, in its frame, with
  every stop suppressed and the program's handlers hidden; a condition that
  fails stops and says why (stop description and Debug Console).
- **DAP: an evaluation no longer reaches the program's handlers.** An error in
  a Watch / Debug Console expression evaluated on a thread stopped inside an
  `on:do:` was caught by that handler, which unwound the program's frames from
  inside the debugger; the thread's handlers are now hidden while it runs. An
  inlined `to:do:`'s counter shows under its block argument's name (`i`), not
  as a hidden compiler slot.
- **DAP: exception breakpoints** (docs/debugging.md). `initialize` advertises
  two `exceptionBreakpointFilters`: `raised` (off by default) stops when an
  exception is signalled, `uncaught` (on by default) when no `on:do:` handler
  on the thread will take it -- both before any handler runs or anything
  unwinds, so the stack, the locals and `evaluate` are intact. The hook is in
  `signal` (`signalInstance`), the one funnel of user signals, primitive
  errors, protoCore's errors and `doesNotUnderstand:`; protoST's control flow
  (block `^`, `on:do:` unwinding, `resume:` / `retry` / `pass`, cooperative
  yields, `halt`) is C++ unwinding and never stops. New requests
  `setExceptionBreakpoints` and `exceptionInfo`.
- **DAP: threads, one-thread stop.** Every thread that runs script code is a
  DAP thread (`main`, `worker N`, named after the actor it is running when it
  stops: `worker 2: actor Counter#1`), with `thread` started / exited events.
  A thread that stops stops alone (`allThreadsStopped: false`); several can be
  stopped at once; `continue` / `next` / `stepIn` / `stepOut` / `pause` act on
  the request's thread. Stepping state is per thread (the debugger's global
  mode is gone), the breakpoint table is safe to rewrite while threads run,
  and `variables` / `evaluate` run on the stopped thread that owns the values.
  New request `pause`.
- **DAP: real step over / step out**, by source line and call depth across
  every engine of the thread; the call stack now includes the frames of the
  blocks primitives run (`[] in Calc>>sumOf:`), and a caller frame shows the
  line of its send. `evaluate` sees the frame's variables (`doubled + n`).
  Locals show `self`, and a temporary shared with a block shows its value
  (it was `nil`) -- a block frame also shows the enclosing temporaries it
  uses; compiler temporaries and unnamed slots are hidden.
- **Breakpoints inside methods and multi-line blocks** stop there: the
  instructions that install a method, and the code around a block literal,
  were tagged with the body's last line and took the breakpoint first.
- VS Code extension 0.4.0 (documentation only).

- **A guest in the host's ProtoSpace** (INTEROP.md §4.0). New constructor
  `STRuntime(proto::ProtoSpace& hostSpace)` runs protoST in a space another
  runtime created -- one ProtoSpace per process, protoCore's recommended model
  -- instead of building its own. The host keeps its primitive prototype slots,
  error factory, heap policy and resolution chain (protoST appends
  `provider:st`); protoST resolves its own sends to primitive values through its
  own prototypes (`methodHolder`), and an import or a send from host code
  crosses the boundary as a foreign one, on the caller's own context, from any
  thread of the space. `STRuntime::ownsSpace()` tells the two shapes apart.
  New test: `Guest: a protoST runtime runs in its host's ProtoSpace`. protoScala's
  interop tests now host protoST this way (one space in the process). CI builds
  against protoCore 3.1.0 (master, 267b9fc9); the declared minimum stays 3.0.0.

## 0.7.0 — on protoCore 3.0.0 (2026-10-22)

**Requires protoCore 3.0.0** (SOVERSION 4), the declared minimum for a build from source; the `.deb` depends on `protocore (>= 3.0.0)`. CI pins protoCore tag `v3.0.0` on every job.

- **Another runtime can send protoST messages** (INTEROP.md §4.3). `STRuntime`
  installs one protoCore method on `Object`, `__st_send__`: `self` is the
  receiver, the first positional argument is the selector, the rest are the
  message's arguments, and the message runs as a SEND (class-side isolation,
  `doesNotUnderstand:`, primitives). A caller in another `ProtoSpace` runs it on
  protoST's current context, from the thread that constructed the runtime only;
  the handlers of protoST code above the send are hidden while it runs, and an
  Error it does not handle leaves as a `proto::ProtoException` carrying the Error.
  protoScala uses it to call protoST objects from Scala. Tests:
  `tests/unit/test_cross_runtime_send.cpp`.

- **protoCore 3.0.0 unified exceptions** (LANGUAGE.md §8.7). Every language
  on protoCore raises `proto::ProtoException` carrying the thrown value and
  selects handlers by the value's prototype chain; protoST now takes part:
  - A `ProtoException` reaching a native boundary (a primitive, a module
    method, a module load) is **signalled with its value unchanged**. A
    module's error type is caught by naming it, `[geo circleArea(-1)] on:
    geo NegativeRadius do: [...]`, and the handler receives the raised
    value. Such a foreign exception is not an `Error` (`on: Error do:` does
    not select it); `on: Exception do:` is the one catch-all form and
    catches every signalled value, including a raised non-exception value
    such as a SmallInteger. A foreign exception is never resumable, answers the Exception protocol
    (`messageText`, `return:`, `retry`, `pass`, ...) while its handler runs,
    and, unhandled, leaves the runtime as the very `ProtoException` raised.
    Before, any `ProtoException` became a plain `Error` with the text
    `native exception`.
  - **protoCore's own errors arrive as protoST classes**, through the error
    factory protoST installs: `DivisionByZero` -> `ZeroDivide`, `Overflow`
    -> `ArithmeticError`, `InvalidArgument` and `TypeMismatch` -> the new
    kernel class `InvalidArgument` (an `Error`), `ArityMismatch` -> `Error`.
    protoST's numeric primitives raise their division by zero the same way
    (`ZeroDivideSignal` is gone).
  - **An unhandled `Error` leaves as a `ProtoException`** carrying the
    exception object: `UnhandledSTException` derives from
    `proto::ProtoException` (it keeps its message, trace and actor flag) and
    is no longer a `std::runtime_error`. Embedders catch
    `const proto::ProtoException&`; `describeUncaught(ctx, e)` formats it.
    The actor `__inflight_exception__` attribute is gone (protoCore pins an
    exception's value while it is in flight).
  - A C++ `std::exception` from a primitive or a module method is still a
    plain `Error` with `what()` as its text.
  - The control-flow carriers `NonLocalReturn`, `UnwindToHandler` and
    `ResumeSignal` pin the value they carry across the unwinding
    (`src/runtime/PinnedValue.h`); `ensure:` blocks that collect can no
    longer reclaim it. They are deliberately not `ProtoException`s.
  - Top levels report any exception instead of terminating: the worker
    loop, the actor drain (`catch (...)` added), Future callbacks, the
    REPL, the debugger, the DAP server, `-e`, `-d` and scripts. A script's
    uncaught exception is reported while the runtime still exists.
- **Call-form sends to protoCore methods.** `geo circleArea(2)` calls a
  `proto::ProtoMethod` a module exports (positional and named arguments)
  through protoCore's array call form; before, it answered
  `doesNotUnderstand`.
- **Tests:** `tests/unit/test_unified_exceptions.cpp` (the rule-14 contract
  from C++, the factory, a module error raised inside its own handler, and
  collections run inside `ensure:` while a `NonLocalReturn`,
  `UnwindToHandler`, `ResumeSignal` or foreign exception is in flight; the
  first three fail with the pin removed), and
  `tests/umd/`, Smalltalk programs that import protoCore's example geometry
  module through `protost_umd_host` (`tests/umd/umd_host.cpp`, which links
  the module's shared library and registers its provider). Built when the
  protoCore build provides `libprotocore_example_geometry`.

- **Built against protoCore 3.0.0** (SOVERSION 4), now the declared minimum:
  protoCore's methods receive their arguments as `ProtoArguments` /
  `ProtoKeywordArguments` descriptors (protoCore
  `docs/CALLING_CONVENTION.md`).  protoST's primitives have their own calling
  convention, so only the three thread entry points (`STRuntime`'s workers,
  the DAP server's thread, a unit test) change signature.  CI pins protoCore
  3.0.0 on every job.

- **Performance: inlined blocks do not capture.** The bodies of `ifTrue:`,
  `whileTrue:` and `to:do:` that the compiler inlines no longer count as
  capture scopes, so the temporaries they use stay in the frame instead of
  the method's mutable captured dictionary. A `to:do:` whose loop variable
  shadows a captured temporary hides it for the body only. Two conformance
  programs pin the semantics; `test_cli_gc_recursion_reclaims` now
  allocates an Array per call, since `fib` itself no longer allocates.
- **Performance: the send path.** Engine markers are read as own
  attributes, interned symbols are not pinned, frame ids come from a
  per-thread block, the bootstrap and debugger are engine members.
- **Measured** (`benchmarks/reports/2026-10-20-send-path-inline-captures.md`,
  protoCore 2.14.8, against 0.6.6 on 2.14.7): geomean ratio to CPython
  3.25× -> 1.92×; `fib` 8.9× -> 2.15×, `attr_lookup` 4.2× -> 1.28×,
  `range_iterate` 2.2× -> 1.03×; `parallel_speedup` 2.05× -> 2.63×.

## 0.6.6 — scripts as commands (2026-10-17)

- **Package:** the `.deb` is built in a clean Ubuntu 24.04 container with
  GCC 13 against protoCore 2.14.6 and protoIO 0.2.2, and declares
  `protocore (>= 2.14.6)`, as 0.6.5 did. `ctest`: 1105 cases (544
  conformance programs, 462 unit tests, 44 examples, 33 CLI tests, 22
  documentation checks), all passing there.
- **Scripts as commands.** A leading `#!` interpreter line is skipped, so a
  script starting with `#!/usr/bin/env protost` and made executable runs as
  a command and chains in pipelines with other commands (`LANGUAGE.md`
  §13.3, tutorial §15.3). The lexer skips the line wherever source is read,
  and keeps its newline, so diagnostics name the file's real line numbers.
  Before, such a file failed to parse (`malformed symbol literal`).
- **Examples:** `examples/unix/column.st` and `sum.st`, two executable
  filters (`printf 'pump-1 12\npump-2 30\n' | ./column.st 2 | ./sum.st`
  prints 42).
- **Tests:** a lexer unit case, and `tests/cli/test_cli_shebang.sh`, which
  runs the two examples as commands in real pipelines (exit statuses, an
  early `head`). The conformance runner reads the directive from the second
  line when the first is `#!`, and runs every program with an empty standard
  input, so a filter never waits on the terminal.

## 0.6.5 — on protoCore 2.14.6 (2026-10-12)

- **The `.deb` requires protoCore 2.14.6** (`protocore (>= 2.14.6)`), so a
  fresh install gets its faster integer arithmetic and its bounded mark work
  list; CI and the cross-platform workflow build against 2.14.6 (tag
  `v2.14.6`, `a6400cd`). Built from source the floor stays at 2.11.0. No
  code change in protoST: the version string and the documents only.
- **Measured** (`benchmarks/reports/2026-10-12-protocore-2.14.6.md`: the
  0.6.4 release binary on the two protoCore release libraries, 14
  interleaved runs each with A/A pairs, `perf stat`, CPython 3.14 alongside):
  the talk's demo 2 runs its one-thread half 45 % faster and its twelve
  actors 35 % faster, so the speedup it prints falls from a median of 4.4×
  to 3.8×; `exception_latency` is 7 % faster and
  `parallel_speedup` with the pool 8 %; the other workloads are unchanged
  within the noise, with 1-3.5 % fewer instructions. Under the fixed 640 MB
  limit, `(1 to: 500000) asArray` peaks at 690 MB of RSS instead of
  1,165 MB (`KNOWN_ISSUES.md` K5).
- **Talk materials and figures** (README "Performance", `docs/STATUS.md`,
  the FAST talk's scripts, notes, hard questions, decks and PDFs) quote that
  report; the hard questions explain why demo 2's ratio is lower.
  `benchmarks/compare_builds.py` gained `--libdir LABEL=DIR` (one binary,
  several protoCore libraries, `ldd` checked before every run).
- Test suite: 1101 cases on Linux, all passing against protoCore 2.14.6 (the
  `.deb`'s build in a clean Ubuntu 24.04 container with GCC 13, no
  warnings); CI green on the release branch on Linux (1100 gating cases,
  also against protoCore 2.11.0), macOS (1100) and Windows (1097)
  (CI 38306148733, cross-platform 38306152297; on `main` at the tag, CI
  38318673607 and cross-platform 38318673623).
- Verified in clean, minimized `ubuntu:24.04` containers: a fresh install
  with the talk checklist's exact commands (GitHub URLs of protoCore 2.14.6
  and protoST 0.6.5) and an upgrade from 0.6.4 with protoCore 2.14.5; `ldd`
  resolves `libprotoCore.so.3` to the installed 2.14.6 in both. Then, with
  `--network none`, a read-only root filesystem and an unprivileged user,
  all four talk demos 10/10 from `/usr/share/protoST/talks/2026-10-15-fas/demos`
  in both, `run_demo.sh`'s version-mismatch message and the missing-kernel
  exit 72. Offered alone on top of protoCore 2.14.5, `dpkg` refuses the
  package (`protost depends on protocore (>= 2.14.6)`). Release:
  https://github.com/gamarino/protoST/releases/tag/v0.6.5 (0.6.4 marked
  superseded).

## 0.6.4 — the talk demos where every installation keeps them (2026-10-12)

- **The talk's runnable material moved to `/usr/share/protoST/talks/`.**
  0.6.3 installed it under `/usr/share/doc/protoST/talks/`, and minimized
  Ubuntu images (the `ubuntu:24.04` Docker image, cloud and minimal server
  images) carry `path-exclude=/usr/share/doc/*` in dpkg's configuration: the
  files were listed by `dpkg -L` but never written. The release verification
  of 0.6.3 in a clean container found it. Standard desktop and WSL
  installations were not affected. The Markdown talk documents stay under
  the documentation directory. No code change: the runtime is 0.6.3's.
- Test suite: 1101 cases on Linux, all passing; CI green on Linux (1100
  gating cases, also against protoCore 2.11.0), macOS (1100) and Windows
  (1097) (CI 38280026970, cross-platform 38280027024). The `.deb` was built
  in a clean Ubuntu 24.04 container with GCC 13 from `eee2708` (no warnings;
  1101/1101 there).
- Verified in clean `ubuntu:24.04` containers (minimized images, the case
  that broke 0.6.3): a fresh install from the GitHub URLs exactly as the talk
  checklist gives them, and an upgrade from 0.6.2; `ldd` resolves
  `libprotoCore.so.3` to the installed protoCore 2.14.5; then, with
  `--network none`, a read-only root filesystem and an unprivileged user, all
  four talk demos 10/10 from `/usr/share/protoST/talks/2026-10-15-fas/demos`
  in both, the version-mismatch message of `run_demo.sh` and the
  missing-kernel exit 72. Release:
  https://github.com/gamarino/protoST/releases/tag/v0.6.4 (0.6.3 and 0.6.2
  marked superseded).

## 0.6.3 — transient pins released, kernel check, demos in the package (2026-10-12)

- **The threaded dispatch did not release transient pins** (found by the
  pre-talk audit through GCC 15's 1081 "jump to label ... does not destroy"
  warnings on `ExecutionEngine.cpp`). A computed goto runs no destructor, and
  23 dispatch points (every SEND, PUSH_BLOCK, the global and class-variable
  accesses) left a `TransientPin` alive that way, so the thread's scratch
  cursor never came back down: the 256 scratch slots were used up while the
  kernel loaded, and from then on `TransientPin` pinned nothing in a Release
  build (its overflow check is an `assert`). It affected the GCC builds, that
  is the Linux packages and Linux CI; Clang and MSVC use the switch dispatch,
  whose `goto` runs destructors. No crash has been traced to it. Those points
  now leave through an ordinary `goto` to the dispatch loop's head
  (`DISPATCH_SCOPED`); the build has no warnings left, so a new instance would
  show. Test: `TransientPin: every instruction releases its pins` (read 255
  against 0 before). Cost: `exception_latency` +13 % wall (+6 % cycles: the
  C++ unwinder searches `runLoop`'s call-site table further; the same
  exceptions are thrown); the other workloads are unchanged within the noise
  in cycles (`benchmarks/reports/2026-10-12-pre-talk-063.md`).
- **protost refuses to start without its kernel.** When the standard
  library directory has no `kernel/00-manifest.txt` (a copied binary, a wrong
  `PROTOST_LIB`), every mode that runs code (`script`, `-e`, `-d`, `-i`,
  `--dap`) now stops with "cannot find the protoST kernel", what was
  searched, and exit status 72; before, it ran with the primitives alone and
  failed later on an undefined `Transcript`. `STRuntime::kernelManifestPath`
  answers the question for embedders, whose runtime still starts without a
  kernel. Test: `cli_kernel` (fails on 0.6.2).
- **The talk demos are in the package**, under
  `/usr/share/doc/protoST/talks/2026-10-15-fas/`: the programs, the demo-4
  feed, the expected outputs, `run_demo.sh` and `check_all.sh` (executable)
  and the slide PDFs. `run_demo.sh` now runs the `protost` on `PATH` first
  and the source tree's `build_release` only when there is none (it picked a
  stale build before), names the binary it picked when the version does not
  match and how to choose another (`PROTOST=`), and writes nothing next to
  itself, so it runs from the read-only installed copy. Demo 2 prints its own
  speedup (`time speedup: N.Nx`).
- **S22 was a test race, now fixed.** Two Track Y unit tests wrote the same
  module file in the shared working directory; when ctest ran them at once,
  one truncated the file while the other loaded it, and the module came back
  without `Counter` (seen on CI on 2026-09-30 and again on 2026-10-12, on the
  protoCore 2.11.0 floor job). Reproduced locally at about 3 % with six
  copies in parallel (0.6.2 and 0.6.3 alike); each process now writes its own
  file, 0/600 after.
- **S19's test gates CI again.** `cli_concurrent_first_call` had been kept
  out of the gate since S19 (fixed in `06e1009`); it passed on the first
  attempt in all 59 CI runs since, and 150 times in a row locally (6,000
  launches, three runs at a time).
- **Measured and documented** (`benchmarks/reports/2026-10-12-pre-talk-063.md`):
  demo 2's lower speedup in an Ubuntu 24.04 container is not the container:
  the one-thread half runs about 10 % faster with glibc 2.39 than with the
  host's 2.43 (malloc, for the temporaries protoCore's integer comparison
  allocates), and the twelve actors take the same time. Under the old fixed
  limit (`PROTOCORE_ADAPTIVE_HEAP=0`) a process peaked at 1.19 GB resident
  with 640 MB of cells: the rest is the collector's mark work list, a vector
  outside the cell heap (K5).
- Docs: README "Performance" rewritten from the 2026-10-12 report (and a CI
  badge); the talk materials (es/en) corrected after the audit: figures and
  their sources, interoperability stated in the one direction that is
  proven, past tense for the 640 MB limit, uncapped peak memory and how to
  cap it, test counts per platform, decks (Spanish source committed as
  `deck.html`) and speaker notes extracted per language.
- Test suite: 1101 cases on Linux, all passing; CI green on Linux (1100 gating cases, also against protoCore 2.11.0), macOS
  (1100) and Windows (1097) (CI 38276967742, cross-platform 38276967598).
  The `.deb` was built in a clean Ubuntu 24.04 container with GCC 13 (no
  warnings; 1101/1101 there).

## 0.6.2 — the adaptive heap controller is the default (2026-10-12)

- **Memory policy: protoCore's adaptive heap controller by default**,
  replacing the fixed limit of 10M cells (640 MB). `STRuntime::configureHeap`
  calls `ProtoSpace::enableAdaptiveHeap()`, as protoPython, protoScala and
  protoClojure do: the budget is 75 % of physical memory or of the process
  memory limit, and a soft limit inside it (128 MB at start) grows only while
  the program waits for the collector. The environment still chooses a fixed
  limit; precedence: `PROTOCORE_ADAPTIVE_HEAP=1` (controller, with
  `PROTOCORE_HEAP_LIMIT_CELLS` as its budget), then
  `PROTOCORE_HEAP_LIMIT_CELLS` (a fixed limit of that size, `0` for none),
  then `PROTOCORE_ADAPTIVE_HEAP=0` (0.6.1's fixed 10M-cell limit), then the
  controller. The out-of-memory message names the limit in force. Documented
  in `KNOWN_ISSUES.md` K5 and `docs/INSTALLATION.md` ("Memory").
  Tests: `HeapPolicy` (five unit cases; the default one failed before) and
  `cli_oom_clean`, which now also runs under the controller.
- **K6: engine slot arrays sized on demand.** protoCore's stop-the-world
  root scan visits every slot of every thread's `automaticLocals`, and protoST
  pre-sized that array to 1 M slots (8 MB) for every thread that ran code, so
  each pause cost 4 ms with one thread and 25-31 ms with twelve workers. The
  fixed limit hid it by rarely collecting; with the controller alone,
  `parallel_speedup` with the full pool ran 14 % slower than on 0.6.1. The
  array now starts at 4,096 slots and doubles on demand up to the same
  maximum (the recursion depth limit is unchanged; the transient-pin scratch
  region moved to the bottom of the array). Longest pause on the benchmark
  suite: 0.27 ms. No protoCore change. Test: `EngineSlots`.
- **Measured** (`benchmarks/reports/2026-10-12-adaptive-heap-default.md`,
  0.6.1 against 0.6.2, same compiler and protoCore, medians of 7
  interleaved runs with A/A pairs, `perf stat` cycles and instructions, and
  collector pauses): faster on every workload but `attr_lookup` (unchanged):
  `parallel_speedup` -27 % with the full pool and -28 % on one worker,
  `message_throughput` -41 %, `saturation_big` -16 % (one worker) to -43 %
  (six), start-up -16 %; a fifth to a half of the memory. The talk's demo 2
  shows a median 4.45x instead of 4.3x. Costs: the collector now runs on
  `fib` and `exception_latency` (+18 % and +8 % CPU, still faster in wall
  time), and peak memory is no longer capped at 640 MB (an allocating
  3M-iteration loop: 0.88-3.5 GB, against 677 MB). `(1 to: 500000) asArray`,
  which ran out of memory under the fixed limit, now succeeds (K5).
- **Three tests fixed that the controller exposed** (none a runtime defect):
  the IvarGroups atomicity test's C++ reader thread spun without reaching a
  safepoint, so the first stop-the-world could never start (it now calls
  `ProtoContext::safepoint()`); the S15 test missed cycles that ran during a
  program and failed once on CI (it now observes every cycle and prints them
  on failure; the CI failure could not be reproduced locally);
  `cli_buried_actor_deadlock` assumed the single worker had started within a
  fixed 100 ms (it now waits for a flag).
- `benchmarks/compare_builds.py` also records user and system CPU time.
- The talk demos run under the default policy (`run_demo.sh` no longer sets
  a 20M-cell limit); the decks state the current test count.
- Test suite: 1100 cases on Linux, all passing; CI green on Linux (also
  against protoCore 2.11.0), macOS and Windows (CI 38259886339,
  cross-platform 38259890608).

## 0.6.1 — a recursion's garbage is reclaimed (2026-10-11)

- **S24: a program that only recurses never had its garbage reclaimed.**
  protoST hands a context's young generation to protoCore's collector at a
  safepoint (S15), which ran only at a loop back-edge and at engine entry. A
  send or block call within the same engine is neither, so the textbook
  `fib` (sends and an inlined `ifTrue:`, no loop) submitted nothing after
  start-up: `fib 29` ran out of memory under the default 640 MB limit ("the
  last collections reclaimed nothing", exit 3, also on 0.5.0 and 0.6.0), and
  under protoCore's adaptive controller `fib.st` took three times as long,
  every cycle walking millions of pinned cells and reclaiming none. Call
  entry is now a safepoint too (right after the callee's frame is pushed,
  every live value is in a traced slot). Cost on `fib.st` under the fixed
  limit: within the A/A noise. Under the controller `fib.st` takes 0.40 s
  instead of 1.19 s and 155 MB instead of 593 MB. Test:
  `cli_gc_recursion_reclaims` (failed before). Report:
  `benchmarks/reports/2026-10-11-fib-under-adaptive-controller.md`. The
  fixed heap limit stays the default (K5); the measurement says the reason
  given for it no longer holds.
- **The 4-6 % actor "regression" of 0.6.0's notes, bisected**
  (`benchmarks/reports/2026-10-11-actor-regression-bisection.md`): on a quiet
  machine, with every compared build made by one compiler, no wall-time
  difference beyond the noise floor (A/A pairs differ by 1-4 %). protoCore
  2.12.0 and later run one more (paced) collection on `saturation_big`, about
  4 % more CPU on the collector's core, which competes with the mutator only
  when every core is busy, as in the original sessions; plausible, not
  proven. No change made.
- `ctest`: 1094 cases on Linux, all passing.

## 0.6.0 — native Windows, write groups, protoCore 2.14.5 (2026-10-11)

What changed since 0.5.0, in brief (the entries below give the detail, newest
first):

- **protoCore 2.11.0 is the floor** (it was 2.6.1); the Linux `.deb` is built
  against protoCore 2.14.5, the release to install with it. A machine with
  the protoCore 2.6.2 package of 0.5.0 must upgrade protoCore too.
- **Native Windows build (MSVC)** and a self-contained Windows ZIP, built and
  tested in CI; the GitHub release attaches only the Linux `.deb`.
- **Runs of instance-variable assignments are published as one version**
  (`setAttributes`): fewer cells per construction, and another thread sees
  all of a run or none of it.
- **I/O moved onto protoIO** (a build-time static library; no behaviour change
  for correct programs, a few stricter edge cases listed below).
- **Fixes:** S23 (a chain of re-signalling handlers at the nesting limit now
  finishes), unwinds no longer re-throw inside a catch clause, `OSProcess
  shell:` hands the command line to the shell verbatim, REPL Ctrl-C cancels
  the line, `venv create` from an installed `protost` writes its activation
  scripts; new: `protost -` and `PROTOST_REPORT_PEAK_RSS`.
- **Performance** against 0.5.0 (report of 2026-10-11): the same instructions
  within 1 % single-threaded, about 12 MB less peak memory on several
  workloads; allocation-heavy actor workloads on one worker were measured
  4-6 % slower, under investigation at release time (see 0.6.1).
- `ctest`: 1093 cases on Linux, all passing; CI green on Linux (including the
  protoCore 2.11.0 floor job), macOS and Windows.

- **Re-measured on protoCore 2.14.5** (`benchmarks/reports/2026-10-11-protocore-2.14.5.md`,
  raw data in `benchmarks/reports/data/2026-10-11/`): 0.5.0 on protoCore 2.6.2,
  the 2026-10-03 build on 2.10.2 and `main` on 2.14.5, interleaved, medians of
  3, synthetic, one notebook-class machine. Single-threaded speed is unchanged
  (the same instructions within 1 %); peak memory is about 12 MB lower on
  several workloads; allocation-heavy actor workloads on one worker are 4-6 %
  slower on `main`, cause not isolated. New `benchmarks/compare_builds.py`
  runs several builds interleaved with every run verified. README
  "Performance", the tutorial timings of chapters 10 and 13 and the FAST talk
  materials use the new figures.
- **Decision: protoST keeps its fixed heap limit and does not enable
  protoCore's adaptive heap controller** (2026-10-04, kept with protoCore
  2.14.5). `STRuntime::configureHeap` still sets a hard limit of 10M cells
  (640 MB, at most a quarter of physical memory; `PROTOCORE_HEAP_LIMIT_CELLS`
  overrides it). Under the controller `fib.st` ran about three times slower:
  protoST's start-up live set (about 1.7 M cells) is just below the
  controller's initial soft limit (2 M cells), so a short program pays a
  collection that finds almost no garbage and another waited for at exit;
  protoCore 2.14.2's live-set floor (adjustment A3) reduced but did not
  remove the gap (protoCore `docs/reports/2026-10-04-final-remeasurement.md`,
  `docs/reports/2026-10-04-collector-adjustments.md`). To be revisited, for
  example with an initial soft limit above the start-up live set. Recorded in
  `docs/STATUS.md` and `KNOWN_ISSUES.md` (K5).
- **Documentation brought up to date with `main`.** `docs/STATUS.md` (test
  suite of 1093 cases, protoCore floor and memory policy, commit SHAs for
  S21, D12b and D10), `KNOWN_ISSUES.md` (K4: the process-global mutable
  table shipped in protoCore 2.6.0), `docs/INTEROP.md`, `docs/ROADMAP.md`,
  `docs/CONFORMANCE.md`, `docs/INSTALLATION.md` and `README.md` (the 0.5.0
  packages against building the current sources).

- **CI builds protoCore 2.14.5.** Every push and pull request job (Linux,
  macOS, Windows) now builds protoCore 2.14.5 (tag `v2.14.5`, `063c6d5`)
  instead of 2.14.2: the controller's out-of-memory rule uses the live set and
  the collector's registries outlive static destruction (2.14.4); an embedder
  exits LeakSanitizer-clean (2.14.5). The floor job stays on 2.11.0 and protoIO
  on 0.2.2. No source change was needed: the suite passes 1093/1093 locally
  against 2.14.5 (ldd-verified).
- **CI builds protoCore 2.14.2.** Every push and pull request job (Linux,
  macOS, Windows) now builds protoCore 2.14.2 (tag `v2.14.2`, `17bc118`)
  instead of 2.14.1: the collector adjustments of 2.14.2 (the multi-cursor
  sweep engages only when it pays; the adaptive controller's live-set floor).
  The floor job stays on 2.11.0 and protoIO on 0.2.2. No source change was
  needed: the suite passes 1093/1093 locally against 2.14.2 (ldd-verified), and CI on the branch is green (CI
  38099981622, cross-platform 38099983373). protoST still does not enable protoCore's adaptive heap: under the
  controller `fib.st` remains about three times slower than under protoST's
  fixed 640 MB limit (protoCore's collector-adjustments report, A3), so the
  fixed limit stays the default.

- **CI builds protoCore 2.14.1.** Every push and pull request job (Linux,
  macOS, Windows) now builds protoCore 2.14.1 (tag `v2.14.1`, `9495155`)
  instead of 2.12.0: the collector's pacing and multi-cursor sweep (2.12.0),
  its control law (2.13.0), the sweep's helper threads (2.14.0) and the
  thread-exit quorum fix (2.14.1). The floor job stays on 2.11.0 and protoIO
  on 0.2.2. No source change was needed: the suite passes 1093/1093 locally
  against 2.14.1 (ldd-verified), and CI on the branch is green (CI
  37169021888, cross-platform 37169023319). protoST does not enable
  protoCore's adaptive heap.

- **Runs of instance-variable assignments are published as one version;
  protoCore 2.11.0 is the floor.** Every assignment to an instance variable
  publishes a new version of `self` into protoCore's mutable table (a new
  snapshot plus a path copy in the table). A run of assignments in a method
  (`x := ax. y := ay. z := 0.`) whose values after the first can neither run
  code nor read a variable the run already assigned is now compiled as one
  group (`IVAR_GROUP` ... `IVAR_GROUP_END`) and published once with
  `ProtoObject::setAttributes` (protoCore 2.11.0): read the current snapshot
  once, derive the new version, one compare-and-swap. The object model and
  the program's meaning are unchanged; another thread now sees all of a run
  or none of it.
  - *What is grouped* (`Compiler::tryEmitInstVarGroup`): two to 16
    consecutive statements assigning instance variables (instance or class
    side); after the first, values may be literals, `self`, temporaries,
    arguments, captured variables, instance and class variables not yet
    assigned in the run, and `+ - < <= > >= =` on them. A send, a global (it
    can be undefined and signal an Error), a block, a nested assignment or a
    read of a variable the run assigned ends the run.
  - *Guards* (`ExecutionEngine.cpp`, "Instance-variable write groups"): with
    a debugger attached (`protost -d`, DAP) every assignment is published on
    its own; a SmallInteger operator that misses its fast path (another kind
    of number, an overflow) writes the run's pending assignments one by one
    before it sends its message, and the rest of the run continues per
    write. If a thread is terminated in the middle of a run, which of its
    assignments survive is indeterminate. `PROTOST_IVAR_GROUPS=off` turns
    runs off.
  - *Measured* (`P5 new setId: i`, five assignments, 50,000 constructions,
    no collection during the measurement; Release, protoCore 2.12.0): 72 to
    74 cells per construction per write, 32 grouped. Statically, 69 of the
    167 instance-variable assignments in `lib/`, `examples/` and
    `benchmarks/` (83 files) fall in 25 runs.
  - *Tests*: `tests/unit/test_instvar_groups.cpp` (17 cases, `[ivargroups]`):
    which runs are formed and what ends them; each program's answer with
    runs and with the per-write path; a `+` that misses and sends a message
    that reads the receiver (fails if the pending writes are not published
    first); an Error in a run's value (fails if a global is allowed in a
    run); cells per construction; and a protoCore thread taking snapshots of
    an object while this thread runs `a := k. b := k. c := k.` 200,000
    times: no torn snapshot with runs, about 13 million of 19 million torn
    per write. Suite: 1093 `ctest` cases on Linux, all passing.
  - CI builds protoCore 2.12.0 (tag `v2.12.0`, `f969d15`); the floor job
    builds 2.11.0 (`69b56af`). The developer fallback (`../protoCore`)
    refuses a tree whose `protoCore.h` has no `setAttributes`.

- **CI builds protoCore 2.10.2.** Every push and pull request job (Linux,
  macOS, Windows) now builds protoCore 2.10.2 (tag `v2.10.2`, `b7f6d82`)
  instead of 2.9.4; the floor job stays on 2.7.0 and protoIO on 0.2.2. No
  source change was needed: the suite passes 1076/1076 locally against
  2.10.2. protoST does not enable protoCore's adaptive heap.

- **CI builds protoCore 2.9.4 and protoIO 0.2.2; protoIO 0.2.2 is the floor.**
  Every push and pull request job (Linux, macOS, Windows) builds protoCore
  2.9.4 (tag `v2.9.4`, `9cb0ef5`); one Linux job, the only floor job, builds
  2.7.0 (`fc5d79d`), the minimum `CMakeLists.txt` declares. protoIO is pinned
  to 0.2.2 (`1611ff9`), and `find_package(protoIO 0.2.2)` (also checked
  against a sibling `../protoIO`) now requires it, as protoScala and
  protoClojure do: its listener on a host-less address is dual-stack.

- **S23: a chain of re-signalling handlers finishes at the engine nesting
  limit.** A handler block runs in a nested engine of its own; at the limit
  (1,000 nested engines) it could not start, and the limit error then
  crossed every primitive boundary below as a raw C++ exception, each one
  translating it into a new `Error` and running again the handlers the
  unwind had already left. The handler runs doubled per level, so a chain of
  about 500 handlers that each signal a new `Error` (or `pass`, `outer`,
  `signal`, `signal:`) did not finish. Now `signal` checks for room before it
  runs a handler; without room it raises the limit's documented `Error`
  ("stack depth exceeded (nested block evaluation)"), unwinds to the
  `on:do:` whose handler catches it (`NestingLimitUnwind`) and runs that
  handler there. Each handler runs at most once; 499 to 10,000 levels finish
  in about 0.1 s. Tests: `08-exceptions/nesting-limit-in-re-signalling-handler-chain`,
  `08-exceptions/nesting-limit-in-passing-handler-chain`;
  `08-exceptions/unwind-through-nested-handler-blocks` is back to 498 levels.
  Suite: 1076 `ctest` cases on Linux (544 conformance programs).

- **The Windows-port review, 2026-10-02.**
  - *protoIO 0.2.1 is the floor* (`find_package(protoIO 0.2.1)`; a sibling
    `../protoIO` is checked against it too). 0.2.0 refuses `.bat`/`.cmd`
    targets in `OSProcess run:` on Windows (an `Error`; cmd.exe would
    re-parse their arguments), answers 128 + signal for a crashed child,
    honours timeouts on console reads and lets open files be deleted or
    renamed; 0.2.1 adds `process::shell`. CI pins protoIO `c97a1ad`.
  - *`OSProcess shell:` and `command:` hand the command line to the shell
    verbatim.* On Windows they ran `cmd.exe /c` with C-runtime argument
    quoting, which cmd does not understand (`echo "a b"` printed
    `\"a b\"`); they now run `cmd.exe /d /s /c "<command>"`. Unchanged on
    POSIX.
  - *An unwind no longer re-throws inside a catch clause anywhere.* The last
    three sites -- the signal loop's handler block, an awaiting actor's
    helped message and a module's top level -- now re-throw after the clause,
    like the rest since the port.
  - *REPL: Ctrl-C at the prompt cancels the line* (and a multi-line form
    being entered) on every platform; before, POSIX kept the line and a
    second Ctrl-C at the prompt killed the session, and Windows ended the
    session. On Windows the console is read with `ReadConsoleW`, so
    non-ASCII input arrives intact (it arrived as NULs with code page 65001
    on the Windows 10 console host). A second Ctrl-C while the first is
    pending ends the process with `STATUS_CONTROL_C_EXIT` on Windows, as
    documented, instead of status 3.
  - *`protost -`* runs a script read from standard input, on every platform.
  - *`PROTOST_REPORT_PEAK_RSS=1`* prints the process's peak resident memory
    (peak working set on Windows) on stderr at exit; `cli_memory_bounded`
    checks the same 1 GB bound with it everywhere, instead of only the
    result on Windows.
  - *venv:* `venv create` writes `activate`, `activate.fish`,
    `Activate.ps1`, `activate.bat` and `deactivate.bat` on every platform,
    from templates compiled into `protost` (an installed `protost` wrote
    empty files: it read them from the source tree).
  - *Windows packages are self-contained:* protoCore's DLL (taken from the
    imported target, whatever its name), the OpenSSL 3 DLLs named exactly
    (no glob) with OpenSSL's Apache-2.0 licence, and the MSVC runtime
    (app-local, `InstallRequiredSystemLibraries`) go next to `protost.exe`;
    NSIS is a CPack generator only when `makensis` is found. CI unpacks the
    ZIP into an empty directory and runs it with only the Windows
    directories on `PATH`.
  - *MSVC:* `/W3` applies to protoST's own targets only, and the Windows CI
    job builds them with `/WX` (`PROTOST_WARNINGS_AS_ERRORS`).
  - `:load` and the DAP launch read files without `ftell` (32 bits on
    Windows); `utf8.manifest` no longer says protoScala.
  - `cli_kernel` takes the process launch off the start-up time on every
    platform, not only under Git Bash. Every remaining Windows difference,
    in behaviour and in the tests, is listed in `docs/INSTALLATION.md`,
    "Windows (MSVC)".
  - New tests: `cli_repl_console`, conformance
    `14-io/os_process_shell_verbatim`, `14-io/os_process_batch_file_refused`,
    `08-exceptions/unwind-through-nested-handler-blocks`,
    `08-exceptions/nesting-limit-through-handlers-is-catchable`,
    `07-non-local-return/nonlocal-return-through-many-handlers`.
  - Found while testing, not fixed: S23 (`docs/STATUS.md`), a handler chain
    that re-signals at the engine nesting limit does not finish.

- **Native Windows build (MSVC), 2026-10-01.** protoST builds with Visual
  Studio 2022 against an installed protoCore and the sibling protoIO; `protost`
  runs scripts, `-e` and the REPL from `cmd.exe` or PowerShell and installs with
  `cmake --install` (or `cpack -G ZIP`). 1065 of the 1067 tests registered on
  Windows 11 pass; the two left are a Git Bash harness limit (`cli_sigint`)
  and a tutorial example written in POSIX shell syntax. What differs there by
  design: binary standard streams and a UTF-8 console and code page, `/` in
  the paths the file primitives answer, `cmd.exe /c` as `OSProcess`'s shell,
  no readline, Ctrl-C ending a script with `STATUS_CONTROL_C_EXIT`. Every
  Windows difference is behind `WIN32` / `_WIN32` / `_MSC_VER` or has the same
  meaning everywhere; on Linux the suite passes 1068/1068 as before. See
  `docs/INSTALLATION.md`, "Windows (MSVC)".
- **protoCore 2.7.0 is the floor.** The sources spell protoCore's 64-bit
  integers `proto::proto_long` / `proto::proto_ulong` (`long` / `unsigned
  long` outside Windows, so nothing changes on Linux and macOS), which first
  exist in 2.7.0. CI pins protoCore 2.7.0 and the protoIO that builds on
  Windows and macOS.
- **An unwind no longer re-throws inside a catch clause.** Exceptions that a
  nested engine, a primitive boundary, `on:do:` or `ensure:` let through are
  re-thrown after the catch clause (`std::rethrow_exception`). Same meaning
  under GCC and Clang; under MSVC the old `throw;` kept every frame below each
  catch clause alive, and a recursion through `do:` blocks that hits the
  nesting limit crashed with a native stack overflow instead of raising its
  catchable `Error`.
- `.gitattributes` keeps `*.st`, `*.sh`, `*.md`, `*.out`, the kernel manifest
  and the venv template LF on every platform: a multi-line string literal
  keeps its line endings, so a CRLF checkout changed what programs and
  expected outputs meant.

- **I/O now built on protoIO 0.1.0.** The POSIX layer behind the I/O
  primitives (buffered descriptors, SIGPIPE handling, TLS, child processes,
  sockets, the chunked-body reader, percent-decoding) moved into
  [protoIO](https://github.com/gamarino/protoIO), a static library shared
  with the other protoCore runtimes, so a defect in it is fixed once for all
  of them. `src/primitives/io_prims.cpp` keeps only the bindings: argument
  conversion, leaving the collector's quorum around each blocking call, and
  mapping protoIO's error kinds onto protoST's error classes. No behaviour
  change for correct programs: every primitive, error class and `.st` file is as
  before, and the whole suite passes unchanged. protoIO is a new build
  requirement (a sibling checkout `../protoIO` or the `protoio-dev` package);
  the installed `protost` does not depend on it. Where protoIO is stricter
  than the old code, in edge cases no test, demo or documented example relies
  on: a line over `nextLineMax:`'s limit never consumes input, even when the
  limit falls on a pending CR; `setenv:to:` with an invalid variable name
  (empty, or containing `=`) raises an `Error` instead of silently doing
  nothing; a port outside 0-65535 raises an `Error` instead of being taken
  modulo 65536 (70000 used to connect to port 4464); and the messages of the
  `OSProcessError`s raised by `waitFor:` and `kill:` now name the process.

## 0.5.0 — input and output (2026-09-29)

Until this release a protoST program could only print. Design:
[`docs/superpowers/specs/2026-09-29-io-design.md`](docs/superpowers/specs/2026-09-29-io-design.md);
tutorial: [chapter 15](docs/tutorial/15-input-and-output.md); reference:
`docs/LANGUAGE.md` §12.11. `ctest`: 1068 cases, all passing (537 conformance
programs, 437 unit tests, 42 examples, 30 CLI tests, 22 documentation
checks).

- **Input and output in the kernel** (`lib/kernel/io.st`, always loaded),
  with Pharo's names where Pharo has them: `Stdio stdin` / `stdout` /
  `stderr` (a program can be a Unix filter); files and directories through
  `FileReference` (`'p' asFileReference`, `/`, `contents`, `contents:`,
  `lines`, `writeStreamDo:`, `children`, `copyTo:`, `deleteAll`, …) and
  `FileSystem temp` / `home` / `workingDirectory`; `Smalltalk arguments`
  (the words after the script path), `getenv:`, `setenv:to:`, `environment`,
  `exit:`; other programs through `OSProcess` (`run:arguments:input:`,
  `shell:`, `command:`, `spawn:`, `waitFor:`, `kill:`). Failures are classed
  errors: `FileDoesNotExist`, `FileAlreadyExists`, `FileSystemError`,
  `ConnectionRefused`, `ConnectionTimedOut`, `NameLookupFailure`,
  `NetworkError`, `OSProcessError`.
- **The `net` module** (`Import from: 'net'`): TCP `Socket` and
  `ServerSocket`, a TLS client with certificate and host-name verification
  (`tlsHost:`, OpenSSL, now a build requirement), and `UDPSocket`.
- **The `http` module** (`Import from: 'http'`): `HTTPClient` for http and
  https, JSON bodies, chunked responses and redirects; `HTTPServer`, which
  handles each connection on its own actor, with `start`,
  `startInBackground` and `stop`. No HTTP/2, WebSockets, keep-alive or TLS
  server.
- **Hardened after a code review, before release.** Actors can share a
  stream: reads and writes are serialised separately, and a descriptor is
  released only when no actor is still blocked on it. A child that exits
  without reading its input, or a peer that disappears, raises an error
  instead of killing the process with SIGPIPE. TLS handshakes, reads and
  writes honour the socket's timeout. The worker pool never holds its lock
  while creating a thread. HTTP refuses control characters in methods, URLs
  and headers; decodes chunked bodies and percent-escapes as UTF-8 bytes (`+`
  is a space only in the query); resolves relative redirects, drops the
  program's headers on a redirect to another origin and refuses https to
  http; and the server bounds request lines, headers and bodies (414, 431,
  400, 413, `maxBodySize:`) and answers handler errors with a plain 500
  reported on standard error. New: `nextLineMax:`, `LineTooLong`,
  `BodyTooLarge`. `fullName` no longer resolves symbolic links.
- **The worker pool grows under blocking I/O.** Every blocking call leaves
  the garbage collector's quorum while it waits. When an actor's worker
  enters one and fewer than the configured number of workers would remain
  free, the runtime starts another worker (up to 256 threads; they stay
  until the program ends), so actors that wait for replies cannot starve the
  actors that would send them, and one actor per connection scales past the
  core count.
- **A subclass of a kernel class sees the instance variables it inherits**
  (S20): `IOStream subclass: #LabelledStream` can read `fd`, a `WriteStream`
  subclass `buffer`; before, both were `undeclared variable`. Test:
  `04-object-model/inherited_kernel_ivars`.
- **Requires protoCore 2.6.1.** Growing the pool creates threads from worker
  threads, and before 2.6.1 protoCore's `newThread` called from a worker left
  the main program's variables unscanned by the collector. The DEB and RPM
  dependency floors are now 2.6.1, which also closes the DEB floor's gap
  with the SONAME (see `docs/INSTALLATION.md`).
- **Talk demo 4**, `docs/talks/2026-10-15-fas/demos/04-connected-twin.st`: a
  twin that reads its sensor feed on standard input (from a Python script),
  serves its state over HTTP while it runs and logs every reading to a file.
- Native Windows is not supported (POSIX I/O, GCC builtins); use WSL2 with
  Ubuntu 24.04 (`docs/INSTALLATION.md`). Streams read whole UTF-8
  characters (`next`, `next:`); `nextByteCount:` counts bytes.

## 0.4.1 — a script prints once (2026-09-29)

- `protost file.st` no longer prints the value of the script's last
  top-level statement after the program (deviation D12b is retired): a script
  shows only what it prints, so a script ending in `x printNl.` prints `x`
  once. `protost --print-last file.st` keeps the old behaviour; `-e` and the
  REPL still show values. The tutorial examples, the programs in `examples/`,
  the benchmark scripts and the talk demos print their results explicitly
  (their output is unchanged). Test: `cli_script_output`.
- K4 (another runtime in the process could not use protoST objects) is fixed
  in protoCore after 2.5.0; the documents now say which protoCore each claim
  needs. The integer workarounds (`IntegerDivision.h`, `wideBitOp`) stay while
  protoST's protoCore floor is 2.5.0: protoCore fixed both defects after it.

## 0.4.0 — the Smalltalk you know, verified (2026-09-29)

0.4.0 is the release prepared for a technical Smalltalk audience: an
adversarial audit (about 1,100 probe programs in two rounds, written the way a Pharo
programmer writes) drove every change below, and each fix of a wrong result,
crash or hang carries a regression test. `ctest` at commit `d3f7235`: 1041
cases, all passing (854 at the start of the audit): 513 conformance
programs, 437 unit tests, 42 examples, 28 CLI tests and 21 documentation
checks. Details of each item are in [`docs/STATUS.md`](docs/STATUS.md) and
[tutorial chapter 14](docs/tutorial/14-for-the-smalltalk-programmer.md).

### Silent wrong results fixed

- A method's instance variable was confused with a same-named file-level
  variable captured by a top-level block (the method wrote the file variable).
- A block parameter or temporary that reused an enclosing name aliased the
  outer variable; a block temporary named like an instance variable wrote the
  instance variable. Every block activation now has its own bindings.
- A method whose last line had no period swallowed the next top-level line.
  A method body now also ends at an unindented line or at the next method
  declaration.
- `(3/2) max: 1`, `(1/2) between: 0 and: 1` and other Fraction operations ran
  integer primitives on the Fraction.
- A class-side method that assigned an instance-variable name wrote it on the
  class, where every instance that had not set its own inherited it.
- `new` on a subclass of a built-in collection answered the built-in class.
- `(1->2) = (1->2)` was false; `#(at:put:)` held two symbols; a long Symbol's
  `asString` answered the Symbol; `respondsTo:` answered true for class-side
  selectors on instances.

### Hangs and crashes fixed

- **S19, the intermittent hang of `cli_concurrent_first_call`:** captured
  with gdb attached to the live hung process (new `PROTOST_ALLOW_PTRACE=1`):
  a worker asleep in `std::counting_semaphore::acquire()` with a permit
  available while `~STRuntime` joined it — a lost wakeup in libstdc++ 13's
  semaphore. Replaced by `protoST::Semaphore`, whose waiters sleep only on a
  zero count and whose every release notifies.
- A cycle of actors waiting on each other (`a` waits on `b`, which waits on
  `a`) signals a catchable "deadlock" `Error` instead of hanging.
- A `wait` inside a block that a primitive evaluates (`do:`, `collect:`,
  `inject:into:`, `ensure:`, `on:do:`) in an actor method ended the loop after
  one element, skipped `ensure:` and escaped handlers. Such a wait now blocks
  its worker, which runs other actors' messages meanwhile.
- `Future whenAny:` waited forever when every future was rejected.
- A negative integer attribute read through a unary send was taken for a
  primitive marker and aborted the interpreter.
- A heap ceiling (10M cells, 640 MB, by default; at most a quarter of the RAM; `PROTOCORE_HEAP_LIMIT_CELLS` raises it and the out-of-memory message says how)
  replaces the unbounded growth that could exhaust the machine; running out
  exits with a clear message. Ctrl-C interrupts a running program cleanly.

### Smalltalk semantics

- `new` sends `initialize`; `Character`; exact `Fraction` division (`3/4`),
  floored `//` and `\\`, `ArithmeticError` / resumable `ZeroDivide`;
  `SubscriptOutOfBounds`, `KeyNotFound`, `NotFound`; `doesNotUnderstand:`
  overrides receive a `Message`; class variables assignable from instance
  methods; class-instance variables; `Transcript`; `printOn:`-based printing
  everywhere; classes print as their names; floats print as Smalltalk
  literals (`1.0e16`).
- Errors inside an actor keep their class across `wait`; an uncaught error
  prints its class, its text and a trace (`at Class>>selector (file:line)`).
- The compiler reports undeclared variables in methods, assignments to
  arguments and pseudo-variables, and duplicated or redeclared instance
  variables. A blank line ends a method body; top-level `| temps |` work.
- Protocol: the collection, string, stream, number (bit operations, `**`,
  `roundTo:`), exception (`retryUsing:`, `isResumable`), reflection
  (`instVarNamed:`, `selectors`, `canUnderstand:`, `subclasses`, `deepCopy`,
  `inspect`) and system (`Time`, `Date`, `Duration`, `Random`,
  `Smalltalk version`) messages a Pharo programmer expects. A `Collection`
  subclass that defines `do:` gets the derived enumeration protocol
  (`groupedBy:` also needs `add:`).

### Tooling and honesty

- Every benchmark verifies its result and the harness fails on a missing or
  wrong value (`bench_harness_selftest`); CPython twins run the same N.
- Interop claims narrowed to what a two-runtime process shows
  ([`docs/INTEROP.md`](docs/INTEROP.md) §0, `KNOWN_ISSUES.md` K4).
- The version comes from one place; `ctest` no longer needs stdin redirected.

### Earlier changes in this release (after v0.3.0)

### Language

- **Call-form sends and method declarations** (commit `2af8c5c`).
  `recv name(p1, p2, k1 = v1)` sends and `Class >> name(p1, k1 = default)`
  declarations follow the protoCore method convention (positional arguments
  plus named arguments). They are designed so that methods exposed by other
  protoCore runtimes could be called without selector mangling; that is not
  implemented: a call-form send reaches protoST methods only
  ([`docs/INTEROP.md`](docs/INTEROP.md) §0). Named-argument defaults are
  evaluated at call time. A class cannot host both a unary `>> bar` and a
  call-form `>> bar(...)`; actor receivers do not accept call-form sends yet.
- **Class variables** (commit `6b3cf39`). A non-empty
  `classVariableNames:` clause is honoured: each name is installed on the
  class and readable from instance and class methods, including in
  subclasses. (At that commit assignment was allowed only from class-side
  methods; 0.4.0 lifts that restriction — see above.)

### Collections

- **`Set` and `Dictionary` share one mechanism: protoCore's `ProtoMap` and its
  hashed-collection helper** (Track S). A `Set` used to store a protoCore
  `ProtoSet`, keyed by protoCore's hash with no collision handling; a
  `Dictionary` used to store a hand-rolled hash-to-bucket `ProtoSparseList`.
  Both now store a `ProtoMap` — a `Set` being the map that holds each element
  under itself — reached only through `hashedPut` / `hashedGet` /
  `hashedRemove` / `hashedForEach`, with protoST supplying the equality and the
  hash. One hash, one equality, one collision policy, shared with protoScala
  and protoClojure.
- **Hashed collections decide membership with `=`** — closes **D32**, which had
  been open on a language decision nobody had taken. A `Set` holding `1` now
  includes `1.0`, a `Dictionary` keyed by `1` answers for `1.0`, and `Bag` is
  unchanged because that is already what it did. A NaN is found only by
  identity, which is what §12.2's `Float nan = Float nan` being false requires,
  so a `Set` holding one NaN no longer includes a different NaN object — the
  one behaviour change that is not a strict widening. `LANGUAGE.md` §9.6-9.8
  now state the rule, and also state that iteration order is unspecified; the
  decision, its argument and the cost of reversing it are in `docs/STATUS.md`,
  marked `[agent, pending review]`.

### Actors

- **Actor mailboxes are protoCore `ProtoMPSCQueue`s** (Track S). A send used
  to be a compare-and-swap retry loop that rebuilt the actor's whole mailbox
  `ProtoList` and republished it under `__mailbox__`; a pop rebuilt it again.
  The mailbox is now a lock-free multi-producer / single-consumer queue whose
  contents the garbage collector traces, the queue object's identity never
  changes, and a send is one `push` — O(1), one cell, no retry. A turn takes a
  whole batch with `takeAll` and parks anything it has not processed in a new
  `__pending__` attribute, which is read ahead of the queue on the next turn,
  so per-actor FIFO order is unchanged and a batch interrupted by a
  `FutureYield` is neither lost nor reordered.

  The old representation was quadratic in the depth of an undrained mailbox,
  in time and in memory. Measured on this machine (`benchmarks/reports/2026-09-24-mailbox-protompscqueue.md`): a single-producer send falls from
  1256 ns to 788 ns (and from 63.6 us to 3.5 us with `PROTOST_WORKERS=1`,
  where producers and sink share one thread), and the drain of a 2000-message
  backlog from 1.585 s to 4.1 ms; 200 000 undrained messages, which the old
  mailbox could not reach at all — 10 000 was already killed by the OOM reaper
  at over 10 GB resident — now enqueue in 510 ms and drain in 1.75 s.

  Requires protoCore 2.1.0, so protoST's version floor moves from 2.0 to 2.1.
- **Three priority bands** (commit `3efb31d`). `asHighPriorityActor` and
  `asLowPriorityActor` join `asActor` (Medium, the default). Workers drain
  strictly by priority — High, then Medium, then Low — with the
  single-method invariant unchanged in every band. There is no starvation
  guard. See `docs/tutorial/10-actors-and-futures.md` §10.11 and
  `examples/actors/05_priority_bands.st`.

### Interop

- **`provider:st` serves a caller in another runtime's `ProtoSpace`** (commit
  `e82682b`, S17). A cross-runtime import of a protoST module now resolves:
  protoScala's `import st.<module>` loads the module, its members bind by name,
  and the values are the protoST objects themselves — the same cell address and
  the same `getHash` read from either runtime, printed by
  `tests/unit/test_cross_runtime_provider.cpp`.

  `ModuleProvider::tryLoad(path, ctx)` receives the **caller's** context, and
  `STModuleProvider` resolved its runtime from `ctx->space` — a space protoST
  does not own when the caller is a co-resident runtime, so the lookup missed and
  a module that was there was reported as absent. The fix is in the provider and
  **protoCore is unchanged**: a `ModuleProvider` is an object with its own state,
  so it takes its runtime from that state (`soleSTRuntime()`) and uses `ctx` only
  to allocate the result in the caller's context.

  Two consequences worth knowing if you write a provider. The load runs in
  protoST's **own** space, because running a module's top level on a foreign
  context interns its literals in the foreign symbol table and leaves protoST's
  own later lookups missing. And the module **namespace** is rebuilt with keys
  interned in the **caller's** space, because an attribute key is an interned
  symbol's address and protoCore interns per `ProtoSpace`; only the mapping is
  rebuilt, never the values. protoCore embeds a short string in the pointer word,
  so a 5-byte member name matched across spaces by accident and a 7-byte one
  missed silently.

  `STRuntime::isOwnerThread()` is new. A cross-runtime load runs on protoST's
  root context, which only the constructing thread may allocate on (D26), so an
  import from any other thread is refused with a message rather than raced; a
  process holding two `STRuntime`s is refused as ambiguous. What this does **not**
  deliver — a foreign runtime *calling* a protoST method, imports from more than
  one thread, more than one runtime, a namespace that changes after import — is
  listed in [`docs/INTEROP.md`](docs/INTEROP.md) §4.2.

### Runtime

- **Blocking OS calls run inside `ProtoContext::UnmanagedScope`** (commit
  `481a413`): `Object>>sleep:`, REPL input and `:load` file reads, the DAP
  server's message read and the CLI debugger prompt. A garbage-collector
  stop-the-world phase no longer waits for a thread blocked in these calls.
- **`doesNotUnderstand:` errors name the receiver's class** (commit
  `0075449`), e.g. `doesNotUnderstand: fooBar (receiver class: SmallInteger)`.

### Performance

- The compiler inlines `ifTrue:`, `ifFalse:`, `ifTrue:ifFalse:` and
  `whileTrue:` with literal blocks (commit `0d396ca`), and
  `start to: end do: [:i | body]` with a literal one-argument block (commit
  `ea5c952`).
- SmallInteger fast-path opcodes for `+ - <= < >= > =` (commit `b623448`).
- Dictionary key hashes are canonicalised through the symbol table, which
  enables the rope-aware `,` concatenation fast path (commit `8dd93f2`).
- Cheaper frame setup (commits `ac1e8b4`, `2c0ca61`), a single-guard fast
  path for `on:do:` (commit `f6a1aa2`) and cached attribute-key symbols in
  the exception primitives (commit `dad27b9`).
- Dated reports for this work are in `benchmarks/reports/` (2026-05-24).

### Fixes

- **An actor mailbox batch could be collected in the middle of the turn that
  was processing it** (S16). `MailboxCursor::adopt` re-pinned the batch with
  `pin_.reset(new TransientPin(...))` on a `std::unique_ptr`, and
  `std::unique_ptr::reset` builds the replacement before destroying what it
  replaces — so a turn that adopted twice (a `__pending__` tail then a queue
  batch, or two non-empty `takeAll`s) released a scratch pin slot above one
  still in use, and the next `TransientPin` on that thread overwrote the live
  one. The batch then had no GC root at all: a collection freed the messages
  the turn had not reached and `next()` read a freed cell, segfaulting about
  two runs in five. The cursor now holds one pin for its lifetime and
  re-points it with `TransientPin::reset`. Introduced by the mailbox migration
  and invisible until S15 was fixed — a runtime that reclaims nothing cannot
  expose a lost root. Found by `cli_actor_payload_gc` on its first run.
- **protoST reclaimed nothing** (S15). A collection cycle
  never returned a cell to the heap: measured on the pre-fix build, four runs
  of a 20,000-iteration allocating loop left 2,748,398 cells in the root
  context's young generation, cycles ran and every one reclaimed exactly 0,
  and the heap grew monotonically. protoCore chains every cell a context
  allocates onto that context's young generation and treats the chain as a GC
  root until the context submits it — which happens when the context is
  destroyed, or from `ProtoContext::safepoint()` past a per-context
  threshold. protoST creates no `ProtoContext` of its own (a program runs on
  the runtime's root context, an actor turn on its worker's) and the
  interpreter called `safepoint()` nowhere at all, so every cell a program
  ever allocated stayed live by definition. `ExecutionEngine::gcSafepoint`
  now calls it at the loop back-edge and at engine entry, the two points
  where every live object is in a traced slot rather than a C++ local. After
  the fix the same workload holds the heap flat at 1,048,576 cells and
  reclaims about 730,000 cells per cycle, against a heap that grew to
  3,866,624 cells and reclaimed nothing before it. The same call is also
  protoCore's park point, so it very probably closes **S3** too — but that
  could not be proved, because no protoST loop is actually allocation-free
  (every shape measured allocates about three cells per iteration), so S3
  stays open. Cost, worst case, on a 20,000,000-iteration integer loop that
  does nothing but add: +2.7 % instructions, +4 % cycles.
  `PROTOST_NO_GC_SAFEPOINT=1` disables the hook. Regression tests: one `[gc]`
  unit case, `cli_gc_reclaims` (which also requires the hook-disabled run to
  fail) and `cli_actor_payload_gc`.
- **Heap corruption when several workers ran a method for the first time at
  the same moment** (D25). The per-module caches of interned selector
  symbols, instance-variable keys and parsed call-form descriptors were
  filled lazily without synchronisation; two threads could both reallocate a
  cache and one wrote into the buffer the other had freed. It showed up as
  intermittent `malloc(): unaligned tcache chunk detected` /
  `tcache_thread_shutdown()` aborts (for example in
  `examples/programs/traffic_intersection.st`), crashes, or an instance
  variable reading as `nil`. The caches are now fixed-size tables published
  once with a compare-and-swap and filled through atomics; call descriptors
  are published immutably. Regression tests: `cli_concurrent_first_call`
  and two `[bytecode][concurrency]` unit tests.
- **Memory corruption when an actor method contained a string literal longer
  than six bytes or a Float literal** (D26). Literals were allocated on the
  main thread's context whichever thread ran the method, so worker threads
  took cells from the main thread's unsynchronised free list; every run of
  such a program crashed, hung or printed garbled text. Literals are now
  allocated on the calling thread's context. `STRuntime::materialize` takes
  that context, and a module loaded through `loadModuleFromFile` runs on the
  caller's context through the new `runTopLevel(module, ctx)` overload.
  Regression tests: `conformance/10-actors/literal-string-in-actor-method.st`
  and `literal-float-in-actor-method.st`.
- **Use-after-free and ABA hazard in the scheduler's lock-free ready queue**
  (D27). `ReadyStack` freed a node on every pop, so a concurrent pop could
  read the successor of a node another worker had already freed, and an ABA
  interleaving (glibc's tcache hands a freed node straight back to the next
  allocation) could install a freed node as the queue head, losing actors and
  double-freeing memory. The old comment claiming glibc does not recycle freed
  pointers quickly was wrong. The stack now keeps its nodes in a type-stable
  pool with a lock-free free list and tags each head with a 32-bit generation
  counter, so a stale compare-and-swap always fails; it also no longer calls
  malloc/free per message. It moved to `src/runtime/ReadyStack.h`. Regression
  tests: two `[scheduler][readystack]` unit tests.
- **`Import from:` inside an actor method answered `module not found`** (S6).
  The module provider found its runtime through a thread-local pointer set
  only on the thread that constructed the runtime, so imports failed on every
  worker thread (and on the DAP debuggee thread). The provider now resolves
  the runtime from the calling context's `ProtoSpace`. Imports from several
  threads also exposed a race: actors importing the same not-yet-loaded module
  each ran its top level and received distinct module objects. The new
  `STRuntime::importModuleFile` runs a module's top level once per runtime;
  concurrent importers wait for that load and receive the same module object,
  a failed load is not cached, and an import cycle raises
  `cyclic module import: <path>` instead of waiting forever. Regression
  tests: `conformance/11-modules/import-from-actor-method.st`,
  `import-concurrent-runs-once.st`, `import-cycle-errors.st` and
  `import-cycle-concurrent.st`.
- **An error raised by an imported module's top level reached the importer's
  handler twice** (D28). The module's top level ran through the entry point
  meant for a script's own top level, which turns an unwind that escapes it
  into a new error: the importer's handler ran once with the module's error
  and again with `exception unwind: no matching on:do: handler activation`,
  and `return:`, `retry` and `pass` in that handler misbehaved the same way.
  A module's top level now runs without that conversion, so the unwind
  reaches the importer's frames: the handler runs once with the original
  error, handler actions behave as for any other error, and a nested import
  failure crosses both modules. A failed load is still not cached. The same
  path also freed a failed module's compiled code while classes it had
  already declared stayed global, so calling one of their methods crashed;
  the code is now retained whether or not the load completes. Regression
  tests: the `import-error-*.st` and `import-warning-resume.st` tests in
  `conformance/11-modules/`.
- `--help` and engine errors no longer show internal milestone labels such
  as "(F7)", "— F2" or "F2 limit". A send with more than 8 arguments now
  reports "send of #<selector> has <n> arguments; at most 8 are supported per
  send", and a non-unary send to a value attribute reports "#<selector>: the
  attribute is a value, not a method; only unary sends read value
  attributes".
- Inlined conditionals and loops reject non-Boolean receivers with
  `doesNotUnderstand:`, as the non-inlined sends do, through the new
  `ASSERT_BOOL_OR_DNU` opcode (commit `cf2ebc3`).
- **The compiler crashed on block literals in inlined `to:do:` bodies**
  (D29). A program such as `1 to: 2 do: [ :i | [ 1 ] value ]` or the nested
  loop `1 to: 2 do: [ :i | #(1 2) do: [ :x | s := s + x ] ]`, at top level or
  in a method, died before running (segmentation fault or floating-point
  exception), or on some heap layouts compiled silently through freed memory.
  The inlined loop held a reference into the compiler's scope stack while it
  compiled the body, and the scope pushed for any block literal could move
  that stack. The scope stack no longer moves its entries. A second defect
  in the same inlining is fixed too: when the enclosing method or module
  captured a variable with the same name as the loop variable, the loop body
  read that captured variable (`i := 5. b := [ i ]. s := 0. 1 to: 3 do:
  [ :i | s := s + i ]` summed to 15, not 6). Such a loop is now compiled as
  a real block send. Regression tests: the `to-do-*.st` and
  `inlined-control-nests-blocks.st` tests in `conformance/06-blocks/`, two
  tests in `conformance/07-non-local-return/` and two `on-do-inside-to-do-*`
  tests in `conformance/08-exceptions/`.
- **A stop-the-world phase could start while a thread still ran** (S4).
  protoST removed a blocked thread from protoCore's running-thread count
  (`GcSafeBlocking.h`) while its REPL, `sleep:`, DAP and debugger reads used
  protoCore's unmanaged regions, which count the thread as parked; a thread
  counted both ways let the collector's quorum complete early. The DAP
  debuggee also ran on a plain `std::thread` sharing the adapter thread's
  context, so an `evaluate` while stopped overwrote the debuggee's frame
  slots (`doesNotUnderstand: do: (receiver: nil)`). Every blocking wait —
  idle and paused workers, `Future>>wait` outside actors, a concurrent
  import's wait, the shutdown join, a debugger stop — now runs in an
  unmanaged region on the blocked thread's own context, and the runtime no
  longer writes protoCore's thread counters. The debuggee is a protoCore
  thread with its own context; the CLI debugger prompt and `print` use the
  halted thread's context. `GcSafeBlocking.h`, `GcSafeMutex.h` and the unused
  per-actor lock were removed. An idle worker submits its young generation
  before sleeping; a thread waiting outside an actor does so only when no
  primitive-created engine is below the wait. Regression tests: two `[s4]`
  unit tests, `cli_gc_shutdown_stress` and `cli_dap_gc`.
- **Comparisons with NaN answered true** (D31). The numeric comparison
  primitives, `min:`, `max:`, `between:and:` and the element and key equality
  of `OrderedCollection`, `Bag` and `Dictionary` used protoCore's `compare`,
  a total order that reports a NaN as equal to every number:
  `Float nan = Float nan`, `Float nan = 1`, `Float nan <= 1` and
  `1 = Float nan` were true, `Float nan min: 1` answered NaN, a `Bag` holding
  only a NaN included 7, a `Dictionary` keyed by one NaN answered its value
  for another NaN, and `remove: 2.5` removed a NaN. They now use protoCore's
  `partialCompare`, which follows IEEE 754: a NaN is unordered with every
  number, so every ordering and `=` are false and `~=` is true; `min:` and
  `max:` answer the argument; these collections find a NaN only by identity.
  Comparisons of other numbers are unchanged. `Set` membership was not
  affected by this change; it was fixed separately (D32, above). Regression
  tests: `conformance/12-builtins/float-nan-comparison.st` and
  `conformance/09-collections/nan-elements.st`.
- **In the REPL, a block assigning a session variable declared a new block
  variable instead** (S10). After `s := 0.`, the input
  `#(1 2) do: [ :x | s := s + x ]` failed with
  `doesNotUnderstand: + (receiver: nil)` and `[ s := 7 ] value` left `s` at 0:
  the compiler turned an assignment inside a block into a block-local
  declaration whenever it was not at module scope, although a read of the
  same name resolved to the session global. In REPL mode an assignment in a
  block of module-level code to a name that no enclosing scope binds now
  updates the global; block temporaries and arguments still shadow it, and
  method bodies and scripts are unchanged. Regression test: new cases in
  `tests/cli/test_cli_repl.sh`.
- **An actor suspended in `wait` could resume before the awaited future
  settled** (S13). Any scheduler wakeup of a suspended actor resumed its
  method: a message sent to it while it waited, or one that arrived during
  the turn in which it suspended, made `wait` answer `nil`
  (`nil + 1` → `doesNotUnderstand:`). The unit test "F6 v3 E3: cooperative
  chain survives aggressive GC on 4 workers" failed intermittently for this
  reason (4 runs in 300 on this tree, 12 in 300 on the build before S4). A
  wakeup now resumes the method only when the awaited future has settled;
  otherwise the actor stays suspended, its queued messages wait for the
  method to finish, and the future's settlement reschedules it. Regression
  test: `conformance/10-actors/resume-waits-for-awaited-future.st`.

### Build

- **protoCore 2.0.0** (soname `libprotoCore.so.2`). protoST builds and passes
  its whole suite against it unchanged — no source change was needed. The ABI
  bump means every protoST build directory must be recreated from clean; a
  stale object now fails to load with a missing-soname error instead of
  linking against an incompatible layout. Of the four behaviour changes
  2.0.0 lists for embedders, only one is observable here, and only in
  documentation: see "Documentation" below. protoST calls no `setParents` and
  no `isInstanceOf`; its single `hasParent` call (`HandlerStack`, exception
  guard matching) keeps its semantics and is now allocation-free.
- **A fresh configure could link a stale protoCore** (S14). `CMakeLists.txt`
  searched `../protoCore/build` before `../protoCore/build_release`, so a
  leftover `build/` from an older checkout shadowed the library the ecosystem
  rebuilds (here a June build was picked over the current one). The search
  order is now `build_release`, `build`, `build_check`, as in protoClojure, and
  the not-found message suggests `build_release`. The README documents the
  order and how to override it.

### Documentation

- **The `addBehavior:` rationale claimed something protoCore 2.0.0 makes
  false.** `docs/STATUS.md` D21, `docs/LANGUAGE.md` §4.12, the tutorial
  (§11.3, §14.4), `src/primitives/object_prims.cpp` and
  `tests/unit/test_t3c_addbehavior.cpp` all stated that a direct
  `addParent`/`setParents` on a live class is invisible to **all** of that
  class's instances, past *and* future — "verified by direct probing" under
  protoCore 1.x, where `newChild` copied the prototype's birth-state chain.
  protoCore 2.0.0 copies the prototype's *current* chain, so instances created
  **after** such a mutation do see it; only instances that already exist do
  not. Re-probed directly against 2.0.0 and corrected everywhere. **D21 itself
  is unchanged** — its subject is pre-existing instances, and `addBehavior:`
  still has "future instances only" semantics — but the rebuild is no longer
  the only route to those semantics, which is now recorded where the rebuild
  is justified.

### Known issues

- The large-rope garbage-collector issue (K2) is fixed in protoCore; see
  [`KNOWN_ISSUES.md`](KNOWN_ISSUES.md).
- A thread running an allocation-free loop never reaches a garbage-collector
  park point, so a requested collection waits for its loop to end (S3, open).
  The S15 fix adds `ProtoContext::safepoint()` at every loop back-edge, which
  is that park point, but the close is unproved: no protoST loop allocates
  nothing, so S3 cannot be exhibited. See `docs/STATUS.md`.

### Tests

- **CLI tests no longer fail intermittently on SIGPIPE** (S11).
  `tests/cli/test_cli_help.sh` failed about 4 runs in 1000 with
  `--help missing 'Usage:'` although the text was there: under
  `set -o pipefail`, `protost --help | grep -q …` let `grep` exit at the
  first match and close the pipe while `protost` was still writing, so
  `protost` died of SIGPIPE (exit 141) and the pipeline failed. Every CLI
  test script now captures a command's output before searching it
  (`out=$(…)` then `grep … <<< "$out"`), which also removes the latent
  `echo "$out" | grep -q` form (46 checks in 6 scripts) that can fail the same
  way once the output exceeds a pipe buffer.
- 753 → 833 `ctest` cases (352 conformance, 42 examples, 12 CLI, 427 unit).

## 0.3.0 — yieldable iteration (2026-05-23)

Adds `doYielding:` — the compiler-recognised yieldable counterpart of
`do:`. Lifts the old "no `wait` inside a `do:` block of an actor
method" limitation that blocked driver-actor multi-producer patterns.

### New language feature

- **`coll doYielding: [ :elem | body ]`** — when the compiler sees
  this exact shape (literal block, one formal parameter), it emits a
  bytecode loop using `at:` + `value:` instead of dispatching the
  primitive `doYielding:`. The block's `value:` send uses the
  engine's inline block-frame fast path (yieldable), so a `wait`
  inside the block parks cooperatively without losing iteration state.
  See `docs/tutorial/10-actors-and-futures.md` §10.8 for a worked
  example.
- **Limit**: only `SequenceableCollection`s (Array, OrderedCollection,
  Interval, String) support it — receivers without `at:` / `size`
  raise `doesNotUnderstand: doYielding:` at runtime. `do:` itself is
  unchanged.
- **Limit**: the integer `to:do:` and `whileTrue:` primitives are
  still non-yieldable. For a counted loop with `wait` inside, build
  an index list first and iterate with `doYielding:`.

### Runtime fixes

- **`finishDrain` stale-wakeup must respect `suspended`** (commit
  `7637e4f`). The 2026-05-23 stale-wakeup optimisation released the
  actor whenever schedState==2 with an empty mailbox, even when the
  drain exited via `FutureYield` (`suspended=true`). That LOST
  WAKEUPS for an actor whose awaited future had already settled by
  the time the engine tried to register it as a waiter:
  `appendFutureWaiter` returned `parked=0`, the handler called
  `schedule()` to mark state 1→2 ("re-schedule me to consume the
  value"), and finishDrain interpreted the 2 as stale and unanchored.
  The actor was left with `__suspended_frame__` set but no one to
  schedule it. Symptom: `doYielding:` in an actor method, w >= 2,
  N >= 3 iterations deadlocked. Fix: re-enqueue when `suspended=true
  || mailboxHasWork`.

### New runtime opcode

- `Op::JUMP_BACK` — backward complement of the existing forward
  `JUMP`. Used by the `doYielding:` desugar to close the loop. Five
  lines in `ExecutionEngine.cpp`; no other call sites.

### New benchmarks

- `benchmarks/actors/multi_producer.st` — rewritten to use
  `doYielding:` (was blocked by the limitation). Each of 8 driver
  actors fan-outs to 12 private sinks over 1000 rounds (96 000 ping
  messages, summing settle counts to 48 048 000). The benchmark
  RUNS and produces the correct answer; **throughput is comparable
  to `mt100a`, NOT the 10× the design speculated** — each driver
  pays a yield-resume cycle on every fan-out element, more expensive
  than main's blocking wait. The real value of `doYielding:` is
  correctness + composability, not aggregate throughput. The
  honest performance number remains the 0.2.0 figure
  (mt100a w=2 ~ 67-72 K msg/s on the 5500U notebook).

### Test count

751 → 753: two new conformance tests — `tests/conformance/do_yielding.st`
for the `doYielding:` desugar, and `tests/conformance/do_yielding_actor.st`
for the race fix (3 sinks × driver-actor with `doYielding:` containing
`wait`, multi-worker stable).

## 0.2.0 — Performance pass (2026-05-23)

An optimisation pass on the actor dispatch path.
Headline: `mt100a` (the round-trip throughput benchmark) moves from
**~ 30 K msg/s** to **71.9 K msg/s** on the Ryzen 5 5500U notebook — a
**+143 %** improvement. The report projects, without measuring, about
135–150 K msg/s on a Ryzen 7 7700X / Intel i9-13900K.

Three concurrent-runtime bug fixes also landed alongside the
optimisations — each was a real correctness improvement uncovered by
the performance investigation, not a tuning knob.

### Throughput (best of 3, AMD Ryzen 5 5500U, 6 physical cores)

| benchmark | before (0.1.0) | after (0.2.0) | factor |
|---|---|---|---|
| `mt100k` w=1  | ~ 20.6 K msg/s | 36.6 K        | +78 %  |
| `mt100a` w=1  | ~ 29.6 K       | 68.5 K        | +131 % |
| `mt100a` w=2  | — (not optimal) | **71.9 K**    | peak |
| `mt100a` w=4  | regression       | 71.9 K (no regression) | fixed |
| `saturation_big` w=6 scaling | regression at w=8 | **3.88×** at w=6 | fixed |

Full report and projections to other hardware:
[`benchmarks/reports/2026-05-23-performance.md`](benchmarks/reports/2026-05-23-performance.md).

### Bug fixes (correctness)

- **`finishDrain` spurious re-enqueue.** Pre-fix, every actor with
  multiple pending sends would be processed TWICE — once for real,
  once with an empty mailbox. Per-worker stats made the pattern
  visible (one worker accumulating 27 parks while others sat at 2-3).
  Fix: CAS the schedState transition first, THEN check the mailbox;
  if empty, release without re-enqueue.
- **Nested-engine cooperative-yield snapshot.** A `Future>>wait` from
  inside a block invoked by a primitive (`ifTrue:`, `whileTrue:`,
  `do:` etc.) only saved the outermost engine's frame stack; the
  inner block frame was silently dropped. Single-block patterns
  (`x ifTrue: [ ... wait ]`) now round-trip correctly. Iteration
  primitives (`coll do: [ ... wait ]`) get partial coverage — the
  full lift is documented as open work.
- **`WorkerPool` pause-and-load.** New runtime API
  (`WorkerPool stopProcessing` / `startProcessing`) that lets a
  benchmark pre-fill every actor mailbox before releasing the
  workers — needed to measure pool drain capacity in isolation
  from main's SEND rate.

### Performance optimisations

- **`createSymbol` on the SEND-* hot path replaced by Bootstrap
  cache.** Per-SEND `createSymbol("__class_name__")` +
  `createSymbol("__class_side__")` were ~ 45 % of CPU in `perf
  record` on saturation w=8, hammering the SymbolTable shard
  mutex. Both keys cached on Bootstrap; ~ 10× speedup at w=4.
- **`newFuture` reduced to one `setAttribute`.** Each new Future
  used to stamp three attributes (state, value, error); only
  `__state__` is load-bearing for the settle CAS. Saves ~ 6 cells
  per future, ~ 600 K cells on a 100 K-msg run.
- **SEND envelope built immutable.** The message envelope is read
  by the worker exactly once and never mutated; building it
  immutable saves the mutable shard-root CAS on every send.
- **Worker spin-before-park.** Workers now spin a few µs checking
  the ready stack before parking on the futex. Catches bursty
  SENDs from main in-flight and skips the futex entirely.
  `mt100a` parks dropped from 100 001 to 8 923 at w=1 (-91 %).

### protoCore changes (companion)

Companion protoCore commits (`ea2c17f4`, `ed38a499`, `90aade34`):

- **GC no longer triggers on freelist exhaustion when no heap cap
  is set.** Pre-fix, every freelist refill woke the GC unconditionally
  — and with no STW safepoint in protoST's bytecode dispatch, the GC
  parked waiting for the workers and never ran until the program
  ended. Now the GC runs only when a soft/hard heap cap is configured,
  the public `triggerGC()` API is called, or on shutdown.
- **`Cell::internalSetNextRaw` and `mutableRoot[shard].root` reads
  relaxed.** Both were `seq_cst` / `acquire`; x86 TSO already
  provides the necessary ordering and the operations have no
  cross-thread synchronisation contract.

### Operational guidance

- Use `PROTOST_WORKERS=N` with N = **physical core count** for
  CPU-bound workloads. Above that, SMT contention regresses the
  result (10-15 % slower per SMT pair active).
- For producer-bounded benchmarks (anything where main is the sole
  thread issuing SENDs), the sweet spot is **w=2**. Beyond that
  the workers compete for work that does not exist.
- The new `PROTOST_WORKER_STATS=1` env var prints per-worker drain
  + park counters on shutdown — useful for fairness diagnosis.

## 0.1.0 — Initial release (2026-05-22)

The first public release of **protoST** — an actor-native Smalltalk runtime
built on the [protoCore](https://github.com/numaes/protoCore) kernel.

### Language

- Lexer, parser and a non-recursive bytecode VM; closures with capture;
  classes, instances, methods and instance variables; `self` / `super`.
- Non-local return and the full Smalltalk exception protocol
  (`on:do:`, `signal`, `ensure:`, `ifCurtailed:`, resumable / retry).
- A real collection hierarchy and the iteration protocol.
- A standard library (Stream, Math, Random, JSON, Time) and a file-based
  module system integrated with protoCore's UMD module discovery.
- Advanced object model — multiple inheritance, mixins (`uses:`), runtime
  behaviour composition (`addBehavior:`).

### Actors and concurrency

- A first-class, language-embedded actor model: `asActor`, asynchronous
  message sends returning `Future`s, one-message-at-a-time per actor, a
  parallel worker-pool scheduler, and cooperative yield/resume.
- **Lock-free actor mailbox and Future** — no per-actor or per-future mutex;
  both run on protoCore's atomic attribute compare-and-swap.
- **`Atom`** — a shared mutable cell with optimistic-concurrency CAS
  (`value:ifCurrent:`, `swap:`), plus `Object>>setInstVar:from:to:` — the raw
  CAS on any instance variable.

### Tooling

- An interactive REPL, a Debug Adapter Protocol debugger (VS Code), native
  installers (CPack), a dual-audience tutorial, ~40 runnable examples and a
  benchmark suite.

### Tests

- 751 tests pass via `ctest` (the conformance suite, the unit suite, the
  examples and the CLI stress tests), each run in its own process.

### Known issues

Recorded honestly, with bounds, in [`KNOWN_ISSUES.md`](KNOWN_ISSUES.md):
one `STRuntime` per process (K1), very large ropes (K2), no `%` string
formatting (K3). None affects the shipped CLI configuration.
