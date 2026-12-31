# protoST: explicit state II (value classes, value collections, fewer hidden mutables)

Status: **draft for review** (2026-12-30). Implementation authorized by the
maintainer; target release **protoST 0.20.0**. Author: Gustavo Marino, with
Claude. This is a design addendum only: nothing here is implemented yet.

This document is an addendum to
`docs/superpowers/specs/2026-11-23-explicit-state-design.md` (called "the
parent spec" below). The parent spec's §5 (value classes) is approved and is
the **binding** design for value classes; this addendum does not change it.
It fills the points §5 and §16 leave open, and it adds two new parts:
immutable collection values exposed to the language (Part B), and the
mutables protoST makes behind the program's back that can be born immutable
(Part C).

Read first: the parent spec §1–§5, §10.5, §11–§16; LANGUAGE.md §4.4
(instances and templates), §4.13 (modifiers), §9 (collections, in particular
§9.10, mutability), §10.9 (one pattern from the attribute to the commit).

Bare section numbers (§B.4) refer to this addendum; "parent §5.3" refers to
the parent spec; "LANGUAGE.md §n" to the language reference.

Markers:
- **(parent §n)**: binding text of the approved parent spec, restated.
- ***Proposed***: a decision this addendum makes to fill a gap. §12 lists them.

## 1. Intent and evidence

The proto family keeps state in immutable values and uses mutables only where
they are truly needed. protoST does not yet let a program say "this is a
value":

- every instance of a class with instance variables is a protoCore **mutable**
  object: an entry in protoCore's global mutable table (256 shards, each an
  immutable AVL `ProtoSparseList` published by compare-and-swap);
- every collection (`Array`, `OrderedCollection`, `Dictionary`, `Set`, `Bag`)
  is a mutable wrapper over an immutable protoCore primitive (LANGUAGE.md
  §9.10).

protoBaseST builds persistent AVL trees. Each node (`PBNode`,
`src/protobase/avl.st`) and each node's per-record slots `Array` is a protoST
object, so every tree write creates about 2·depth fresh mutables that are
written once and dropped. The phase-5 runtime report
(`../protoBaseST/.superpowers/sdd/2026-12-27-phase5-semantic-writes/f1-runtime-report.md`)
measured what that pattern does to a long process, in pure protoST
(`scratch/fix-wave/rt3.st`, `rt5.st` there):

| Repeated 1.8 million times, then 200 000 `Array new: 4` timed every 100 rounds | ms, round 100 to 600 |
|---|---|
| nothing | 79, 85, 67, 53, 54, 53 (flat) |
| `Array new: 2`, dropped | 81, 52, 52, 54, 53, 52 (flat) |
| `Box new`, dropped | 79, 51, 53, 50, 52, 53 (flat) |
| `box a: k`, one live instance written again and again | 80, 53, 50, 56, 56, 59 (flat) |
| `(Array new: 2) at: 1 put: k`, a write into a fresh mutable, dropped | 60, 81, 82, 92, 98, 105 (grows) |
| `Array with: k with: k`, the same through the library | 65, 83, 91, 104, 102, 100 (grows) |

What grows is **a write into a freshly created mutable object that then
dies**. The profile moves to the collector's sweep and to the release of
finalized mutable entries (`releaseFinalizedMutableEntries`,
`ProtoMutableObjectCell::finalize`), and the `ProtoSparseList` constructor
(the shard path copies) grows from below 1 % to 2.9 %. That mechanism is a
reading of the profile, not a proof (the report says so).

### 1.1 What a mutable costs, birth by birth (verified in source)

The protoBaseST inventory
(`../protoBaseST/.superpowers/sdd/2026-12-30-values-not-mutables/mutable-inventory.md`)
counted calls of protoCore's `generate_mutable_ref` and reported "a
mutable-table entry is created when an object is born". The source refines
that statement; the refinement decides which births matter most.

- **At birth** (`ProtoObject::newChild(ctx, true)`, `newClone(ctx, true)`,
  `clone(ctx, true)`, `ProtoContext::newObject(true)`;
  `core/object/ObjectInheritance.cpp`, `core/space/ProtoContext.cpp`):
  protoCore draws a **mutable reference** (`generate_mutable_ref`: one
  increment of the space-wide atomic `ProtoSpace::nextMutableRef`, shared by
  every thread) and allocates a `ProtoMutableObjectCell` handle, plus, for a
  clone, a second cell holding the initial state. **No table entry yet**: the
  handle reads its `initialState` while the table has nothing under its
  reference.
- **At the first write** (`setAttribute` / `setAttributes` on the handle,
  `core/object/ObjectAttributes.cpp`): the state is published into the
  object's shard with `ProtoSparseList::setAt` and a compare-and-swap. This is
  the **table entry**, and every later write path-copies the shard again.
- **At death**, written or not, the handle's finalizer queues its reference
  (`ProtoMutableObjectCell::finalize`), and `releaseFinalizedMutableEntries`
  sorts the queue by shard and removes the run in one pass per shard
  (`core/space/SpaceCollector.cpp`). A never-written reference is looked up and
  found absent; a written one path-copies the shard once more.

So every mutable birth costs a contended atomic, one or two cells instead of
the one an immutable object needs, a finalizer and a removal lookup; a birth
**followed by a write** adds a shard publication and a shard removal, the
pattern F1 measured growing. A value avoids all of it.

**Which protoST births draw a reference, and why** (source of the 0.19.3
worktree; counts measured with `gdb_count.py` against `/usr/bin/protost`,
1000 iterations each, probes under
`../protoBaseST/.superpowers/sdd/2026-12-30-values-not-mutables/scratch-protost/`):

| Birth | Where | Written right after birth? | References per operation |
|---|---|---|---|
| An instance (`basicNew`, `new`, the frame-free `new`) | `InstanceTemplate.cpp` `newInstance`: `template->newClone(ctx, true)` | by `initialize`, if it assigns | 1 |
| An `Array` (`#(…)`, `{…}`, `new:`, `with:`, `asArray`, `substrings`) | `makeArrayInstance`: `arrayTemplate->setAttribute(data)` (immutable) then `born->clone(ctx, true)`; `splitToArray`, `prim_Array_classNew` | no (`at:put:` later writes) | 1 |
| A literal `#(…)` | the same `MAKE_ARRAY` as a brace: **every evaluation** builds a fresh mutable `Array` (a `#(1 2) do:` in a method is one reference per call, probe3 phase c) | no | 1 |
| `->` and `Association key:value:` | `makeAssociation`: `associationProto->newChild(ctx, true)` then two `setAttribute` | **yes** (key, value) | 1 |
| A captured-variable environment | `MAKE_CAPTURED` (`ExecutionEngine.cpp`): `parent->newChild(ctx, true)`, once per activation of a method, or of a block, that declares a name an inner block captures | **yes** (`DEFINE_CAPTURED` per name in the prologue) | 1 per activation |
| `collect:`, `select:`, `reject:`, `,` | `makeInstanceOfSpecies`: `newChild(ctx, true)` of the species | yes (`__data__`, `__size__`) | 1 (the inventory's 2 for `collect:` is the literal receiver in its probe plus the result, probe3 phase d) |
| `copy`, `shallowCopy` | `prim_Object_shallowCopy`: `parent->newChild(ctx, true)` | yes (the copied attributes) | 1 |
| `OrderedCollection new`, `Dictionary new`, `Set new` | `makeInstanceOfSpecies`, `prim_Dict_classNew`, `makeSetInstance` | yes | 1 |
| An integer `Interval` (`1 to: n`, not inlined) | `makeIntervalInstance`: `intervalProto->newChild(ctx, true)` then three `setAttribute` | **yes** (start, stop, step) | 1 |
| A signaled exception | `exception_prims.cpp`: `cls->newChild(ctx, true)` | yes (`messageText`, signal state) | 1 (probe2 phase f) |
| `on:do:`, `ensure:`, `ifCurtailed:` themselves | `exception_prims.cpp`: a C++ `try` around `invokeBlock`; **no object** | — | **0** (probe2 phases c, d: protected blocks without captures) |
| Writing an instance variable or `at:put:` of an existing object | — | — | 0 |

The inventory's "every `ensure:` / `on:do:` handler registers one" is the
captured environment of the method that passes a capturing block to them, not
the handler: the handler itself creates nothing.

**Where a typical commit's references come from.** The inventory's bench
transaction (`scratch-inventory/count_mutables.st`, 20 warm-up commits, 2
measured) was re-run with a stack-attributing script
(`scratch-protost/gdb_origin2.py`; raw output and summary in
`scratch-protost/origins/`). 5,824 references per transaction (the inventory
measured 5,835):

| Origin | References per transaction | Share | Written at birth |
|---|---|---|---|
| captured-variable environments (`MAKE_CAPTURED`) | 1,971 | 33.8 % | yes |
| `MAKE_ARRAY` (literal `#(…)` and brace `{…}`; the split is not measured) | 976 | 16.8 % | no |
| instances (template clones) | 810 | 13.9 % | by `initialize` |
| `asArray` results | 627 | 10.8 % | no |
| `Association`s | 328 | 5.6 % | yes |
| `OrderedCollection new` | 316 | 5.4 % | yes |
| `copy` / `shallowCopy` | 206 | 3.5 % | yes |
| `collect:` / `select:` / `reject:` / `,` results | 194 | 3.3 % | yes |
| `substrings` / split results | 181 | 3.1 % | no |
| `Dictionary new` / `Set new` | 76 | 1.3 % | yes |
| other `Array`s (`new:`, `with:`) | 72 | 1.2 % | no |
| integer `Interval`s | 62 | 1.1 % | yes |

The largest single source, a third of the total, is not an object the program
names at all: it is the environment protoST makes for a closure. Part C (§5)
designs the births that can be values without a value class.

The maintainer ruled, in the same report, that every mutable's state lives in
the global mutable table and that no fix may bypass it. This addendum does not
bypass it: it gives the program a way to **not create mutables** where none is
needed. A value is an immutable protoCore object. It has no mutable reference, no
table entry, no shard compare-and-swap, no superseded state, and it is freed in the cycle that
finds it dead (parent §10.5).

**The goal:** protoBaseST can express transaction-confined objects (tree
nodes, record slots, path copies) as values with **no mutable birth**, protoST
stops making mutables for objects that are never written after birth
(closure environments of read-only captures, literal arrays, `Association`s,
`Interval`s), and the rt5-style churn, rewritten with values, stays flat.

## 2. Scope, release and constraints

**In 0.20.0:**
- Part A: value classes, exactly per parent §5, and the parent §15 row
  "explicit state II" (including the removal of `setInstVar:from:to:`).
- Part B: three value collections, `ValueSequence`, `ValueMap` and
  `ValueSet`.
- Part C: protoST's own births that need no mutable (§5): sealed closure
  environments, read-only literal arrays, immutable `Association`s and
  `Interval`s, and the `#{…}` value literal.
- Two diagnostic counters, mutable births and mutable-table entries, so the
  acceptance (§6) is measured, never assumed.

**Constraints** (parent §3, unchanged, restated where they bite):
- **No protoCore change.** Public API of protoCore only
  (`headers/protoCore.h`); never `proto_internal.h`. The floor stays protoCore
  3.6.1, below 4.0. Every protoCore facility this addendum uses exists in
  3.6.1 (§10).
- **No `ProtoTuple`** for fields or collection data: every tuple is interned
  forever.
- **Late binding.** Value-ness is recorded on the class object when the
  declaration runs; the compiler uses it when it can see the class, install
  time otherwise.
- **No new root sets, no edit of the collector loop.** Transients are rooted on
  the operand stack, in frame slots or under `TransientPin`.
- **The plain fast paths gain no work:** `PUSH_INSTVAR`, `STORE_INSTVAR`,
  `PUSH_OWN_INSTVAR`, `IVAR_GROUP*`, `MAKE_ARRAY`, `PUSH_CAPTURED`,
  `STORE_CAPTURED`, `DEFINE_CAPTURED`, and the read primitives of `Array` /
  `OrderedCollection` / `Dictionary` / `Set` keep their instruction sequence.
  New checks sit on new opcodes, new primitives or install time. The one
  exception is Part C2: a collection write primitive compares the answer of
  its write with the receiver (one pointer comparison), so a read-only literal
  refuses the write instead of losing it.
- ProtoThreads only; no lock, no mutex across an allocation, no pending-error
  flag in any new path. A refused write is a C++ exception surfaced as a
  Smalltalk exception.

## 3. Part A: value classes

### 3.1 The binding design

Parent §5.1–§5.8 is the design: `valueSubclass:` and `derivedNames:`; the
generated constructor, readers, `withX:`, `withAll:`, `=` and `hash`; birth
complete from the constructor with pre-birth `initialize` run root first
(`self` and `super` refused); no freeze; shallow immutability; V1–V17 with the
texts of parent §12; conformance 1–46, 86 and 103; concurrency tests T3 and
T6. Nothing in this section changes any of it. The points below are those §5
and §16 leave open.

### 3.2 Open points and their resolutions

**A1. Where the marks live.** ***Proposed.*** Attributes of the class object,
as the 0.17.0 modifiers are kept (plan 0170 D-a):
- `__value_class__`: `true` on a value class (own attribute; read with
  `getAttribute`, so a subclass sees it through its chain, and
  `getOwnAttributeDirect` tells "declared here" apart);
- `__value_fields__`: a String of the class's **own** non-derived field names,
  in declaration order;
- `__value_derived__`: a String of its own derived names;
- `__value_constructor__`: the Symbol of the class's generated constructor;
- `__prebirth_initializer__`: the compiled pre-birth `initialize` of this class
  (A6), or absent.

`__instvar_names__` keeps every field (non-derived then derived) in source
order, as today, so `instVarNames`, `allInstVarNames`, `instVarAt:` and the
instance template (LANGUAGE.md §4.4) work unchanged.

**A2. Field layout.** ***Proposed.*** Per class, the non-derived fields in
`instanceVariableNames:` order, then the derived fields in `derivedNames:`
order; classes root first. So the fields of a class are always a prefix of the
fields of its subclasses, which A6 relies on. The constructor's keywords are
the non-derived fields in that order (parent §5.2).

**A3. Birth.** ***Proposed.*** The class's instance template is already an
immutable child of the class whose shape names every field, all unset
(`InstanceTemplate.h`). Birth is **one** `setAttributes` on that immutable
template with the non-nil fields (parent §16: nil fields are not written). On
an immutable receiver `setAttributes` answers a new immutable object that
shares the template's parent link and `ProtoShape`: that object is the value.
A value class with no non-derived field answers `new`; with no field at all,
`new` answers `template->newClone(ctx, false)`, a distinct immutable sibling
(conformance 21). No birth path creates a mutable object, a `MAKE_ARRAY`
Array or an `Association`.

**A4. The generated constructor.** ***Proposed.*** One shared C++ primitive,
`prim_Value_construct`, bound on the class's metaclass under the constructor
selector (`x:y:`). It reads the receiver class's records (A1, cached per
layout epoch as `ConstantConstructor.cpp` caches its lists), so it needs no
per-class bytecode and builds no argument Array. V6 (an inherited constructor
sent to a value subclass) is detected by arity: the receiver's own
constructor takes as many arguments as it has non-derived fields, and a
subclass whose arity is the same has the same selector (it adds only derived
fields), so a primitive called with a different argument count was reached
through an ancestor's selector. The V6 text names both selectors.

**A5. The other generated methods.** ***Proposed.***
- `withX:` is hand-built bytecode, one per non-derived field
  (`PUSH_SELF; PUSH_CONST #x; PUSH_LOCAL 1; SEND_KEYWORD #__withField:value:;
  RETURN_TOP`), because a primitive cannot know its selector (plan 0170 D-d).
  The primitive `__withField:value:` reads the receiver's raw fields (never
  the overridable readers), applies the identity rule (parent §5.4), and calls
  the construction path of A4 for the receiver's class.
- `withAll:`, `=` and `hash` are shared primitives over the records.
- Readers are hand-built bytecode (`PUSH_OWN_INSTVAR x; RETURN_TOP`).
- **Placement.** The non-redefinable methods (constructor, `withX:`,
  `withAll:`) are installed on the class and its metaclass, and
  `__installMethod:as:` / `__installClassMethod:as:` refuse a user method under
  those selectors (V8), as M9 does today. The overridable ones (readers, `=`,
  `hash`) are installed on a **hidden parent** of the class, the way 0.17.0
  holds the checked `new` on a hidden parent of the metaclass (STATUS D60). So
  a user method on the class wins whatever the order of declaration and
  definition, and a REPL redeclaration never overwrites a user override.
- `=`: same class (`==`) and every non-derived field `=`; derived fields are
  not compared (they are functions of the others). `hash`: the class's
  identity hash folded with each non-derived field's `hash` through the
  existing `__hashMix:`; deterministic within a run (parent §5.2).

**A6. Pre-birth `initialize`.** ***Proposed*** (parent §16, "pre-birth
compilation"):
- **Compilation.** In a value class the compiler compiles `initialize` as a
  method whose arguments are the class's fields in layout order (A2), copied
  into assignable temporaries; reads and assignments of a field compile to
  `PUSH_LOCAL` / `STORE_LOCAL`. Every exit of the method goes through one
  epilogue: `PUSH_LOCAL` of every field, then a new opcode
  **`RETURN_FIELDS n`**, which answers the n values as an immutable
  `ProtoList` (never a Smalltalk-visible object: no send can reach this
  method, see the next point). A `^ expr` compiles to: evaluate `expr`, `POP`,
  jump to the epilogue (parent §5.3: the value is ignored). A non-local return
  from a real block whose home is this `initialize` lands on its frame, which
  is marked pre-birth and continues at the epilogue instead of returning.
- **Storage.** The compiled method is stored as `__prebirth_initializer__` on
  the class, not under a selector. The selector `initialize` is bound on the
  class to a stub that signals V11, so
  `Span includesSelector: #initialize` is true (parent §5.3) and no send runs
  the pre-birth code on a born value.
- **Chaining.** The construction path collects, root first, the value classes
  of the receiver's chain that hold an own `__prebirth_initializer__` (cached
  per layout epoch). Each is run in a nested engine with the prefix of the
  pending fields that its class has, and its `RETURN_FIELDS` list replaces
  that prefix. The list is pinned until birth.
- **Errors.** `self`, `super` and `thisContext` in pre-birth `initialize` are
  V10 at compile time (`thisContext` would expose the pre-birth frame; parent
  V10 names `self` and `super` only, so `thisContext` is ***Proposed***). A
  `wait` blocks the worker, which helps (parent §5.3). An exception or a
  non-local return to an outer home propagates and nothing is born.
- **Cost note.** A real block in `initialize` that captures a field makes the
  field a captured variable, which today is a mutable cell (`MAKE_CAPTURED`).
  That is the block's cost, paid only by such an `initialize`; inlined
  conditionals (`ifTrue:`, `and:`) capture nothing. §6 states the acceptance
  for an `initialize` without capturing blocks.

**A7. How the compiler knows a class is a value class.** The textual
`valueSubclass:` declaration, and the message form with a literal class name
(parent §5.1, Proposed there). The compiler's class registry (`ClassInfo`)
gains `isValue`, the own non-derived fields and the own derived fields, and
carries them through `knownClasses_` and the shared registry snapshot, so a
value class declared in one REPL input or module is seen by a later one (the
0.17.0 review focus 4, again). A method installed late on a value class
(LANGUAGE.md §4.10) gets V12 for a field assignment, and V9 if it is an
`initialize`.

**A8. Every other way to make an instance is refused (V5).** `new` (with
non-derived fields), `new:`, `basicNew`, `basicNew:` and `newChild`, on the
class and through `instantiateAs`. The refusals are stubs bound on the value
class's metaclass. The 0.19.3 frame-free `new` path in the engine fires only
when the send resolves to the standard constructor; the stubs resolve first,
so that path never builds a value. A test pins it (plan Task 4).

**A9. Which superclasses are allowed.** Parent V1 allows a superclass without
instance variables. Kernel classes whose instances have a native
representation (`Array`, `OrderedCollection`, `Set`, `Dictionary`, `Bag`,
`Interval`, `String`, `Symbol`, `ByteArray`, `Number` and its subclasses,
`Character`, `Boolean`, `UndefinedObject`, `BlockClosure`, `Future`, `Atom`,
`ScopedValue`, `Exception` and its subclasses, `Actor`, and the value
collections of Part B) declare no instance variables, yet `basicNew` cannot
make them. ***Proposed:*** they are refused as superclasses of a value class
with **V18**, except the value collections of Part B, which are refused with
the more specific **VC2** (§4.9). A user class without instance variables and
`Object` stay allowed.

**A10. `derivedNames:` outside `valueSubclass:`.** The grammar of parent §5.1
marks the clause "valueSubclass: only" without an error id. ***Proposed:***
**V19**.

**A11. Redeclaration.** ***Proposed:*** a class keeps its kind. Redeclaring a
value class with `subclass:`, or a mutable class with `valueSubclass:`,
signals **V20** (the counterpart of M11). Redeclaring a value class with other
fields regenerates its methods; a subclass whose generated constructor is
stale detects it when called and signals the error `ConstantConstructor.cpp`
already uses (it names the class to redeclare). Values born before the
redeclaration keep their old fields.

**A12. Reflection.** `isValueClass` is understood by every class and answers
whether `__value_class__` is set. `instVarModifierOf:` answers `#field` for
non-derived and derived fields alike (parent §11). `instVarNamed:` and
`instVarAt:` read; their `put:` forms signal V13. `instVarIsSet:` follows
conformance 103. The DAP shows frame locals only (STATUS D70), so it needs no
change; STATUS records "not applicable" as for D70.

**A13. `withAll:` arguments.** Parent §5.4 accepts a collection of
`Association`s or a `Dictionary`. ***Proposed:*** it also accepts a
`ValueMap` (Part B), whose keys and values are taken as the `Dictionary`'s
are. A `withAll:` with a brace literal of associations creates a mutable
`Array` and mutable `Association`s; a `ValueMap` argument built with
`withAt:put:` creates none. LANGUAGE.md says so.

**A14. `setInstVar:from:to:`** is removed, as parent §13.1 and §15 rule for
the release that brings values: a send is `MessageNotUnderstood`. Conformance
86 replaces 85; `cli_setinstvar_deprecation` and the W1 flag are retired;
STATUS D63 moves to closed. protoBaseST has no call left (it migrated in
0.5.0).

**A15. Values as actors.** `aValue asActor` is allowed (parent §5.6); the
actor holds the value and adds nothing.

## 4. Part B: value collections

### 4.1 What and why

A value class gives a program immutable records. Records hold sequences and
maps, and today the only sequences and maps are mutable wrappers, so a value
whose field holds an `Array` is immutable only in its binding (parent §5.6,
shallow) and costs one mutable per collection. protoBaseST's per-record slots
`Array` is exactly that.

protoCore already has the immutable primitives, and protoST already holds
them: the `__data__` of an `Array` is an immutable `ProtoList`, the `__data__`
of a `Dictionary` or `Set` an immutable `ProtoMap` reached through protoCore's
hashed helper (`hashedPut` / `hashedGet` / `hashedRemove` / `hashedForEach`
with protoST's `KeySemantics`). Part B exposes those snapshots as values, with
an update protocol that answers a new value.

### 4.2 Names

| Class | Holds | Superclass |
|---|---|---|
| **`ValueSequence`** | an ordered, 1-indexed sequence | `SequenceableCollection` |
| **`ValueMap`** | a key → value map, keys compared by `=` | `HashedCollection` |
| **`ValueSet`** | distinct elements, compared by `=` | `HashedCollection` |

***Proposed***, by the maintainer's rule that clarity beats familiar names:
- The `Value` prefix ties the three to `valueSubclass:`, `isValueClass` and
  the parent spec's vocabulary: a reader learns one word for one model.
- Not `Array`, `List`, `Map`, `Vector` or `Dictionary` alone: in Pharo, Java
  and C++ those names promise `at:put:` and `add:`.
- Not `Persistent…`: "persistent data structure" is the technical term, but in
  this ecosystem "persistent" means protoBaseST's storage, and the confusion
  would land exactly on protoBaseST's users.
- Not `Immutable…` or `ReadOnly…`: a name by negation invites the reading
  "an Array that refuses writes", which is Pharo's reversible read-only object
  (parent §1.2) and not this model.
- Not `Tuple`: `ProtoTuple` is interned forever (§2), and the name would
  teach the wrong cost.

**Why a set.** A `ValueMap` can stand in for a set only with a dummy value,
and membership by `=` with deduplication is what protoBaseST's set-valued
fields need. A `ValueSet` is a `ValueMap` that stores each element under
itself, as `Set` is today, so it shares the code, and its cost over the map is
one class and its protocol. A `Bag` value is a non-goal (§9).

### 4.3 Representation

***Proposed.*** Each value collection is an **immutable** protoCore object, a
clone of a per-class immutable template (Bootstrap), as the `Array` template
is today:
- `ValueSequence`: one own attribute, `__data__`, holding a `ProtoList`. The
  birth is the `born` object `makeArrayInstance` already builds (an immutable
  `arrayTemplate` child with `__data__` set), but from the `ValueSequence`
  template and without the final `clone(ctx, true)`.
- `ValueMap`, `ValueSet`: `__data__` holding a `ProtoMap` used only through
  the hashed helper with `stKeySemantics()`, and `__size__` holding the entry
  count (`ProtoMap::getSize` counts slots, not entries; the reason is in
  `collection_prims.cpp`). Both set in one `setAttributes`.

Because a mutable collection's `__data__` is already an immutable snapshot,
conversion either way **shares** it: `anArray asValueSequence` is one
immutable object over the same `ProtoList`, and `aValueSequence asArray` one
mutable `Array` over it. A later `at:put:` on the `Array` replaces the
`Array`'s `__data__` and never touches the value. Both conversions are O(1)
cells and copy no element.

Raw protoCore words (a bare `ProtoList` bound through the space's
`listPrototype`, as `String` is bound through `stringPrototype`) were
considered and rejected: a guest space does not bind protoST's slots
(`Bootstrap.cpp`, `bindSpaceSlots`), a map needs its entry count beside the
`ProtoMap`, other runtimes' lists in a shared space would change class, and
protoST's own internal lists would become reachable as language values.

### 4.4 Construction

| Class side | Answers |
|---|---|
| `ValueSequence new` | the empty sequence |
| `ValueSequence new: n` / `new: n withAll: x` | n elements, nil / x |
| `ValueSequence with: a` … up to eight `with:` keywords | those elements |
| `ValueSequence withAll: aCollection` | the elements of any collection, in its iteration order |
| `ValueMap new` | the empty map |
| `ValueMap withAll: x` | from a `Dictionary`, a `ValueMap`, or a collection of `Association`s (a later key replaces an earlier one, as `Dictionary at:put:` does) |
| `ValueSet new`, `ValueSet with: a` …, `ValueSet withAll: aCollection` | the distinct elements |

- Eight `with:` keywords (***Proposed***; `Array` has four, LANGUAGE.md §9.3)
  cover protoBaseST's widest record (seven slots) without a brace literal,
  which would create a mutable `Array` first.
- The literal `#{ e1. e2 }` answers a `ValueSequence` (§5.6); a brace
  `{…}` still answers a mutable `Array`.
- `new` answers a fresh object each time; values are not interned (parent
  §5.6). Whether two empty values are `==` is not promised.

### 4.5 The update protocol: every update answers a new value

The receiver never changes. Each update answers a new value of the
receiver's class.

**Identity rule** (***Proposed***, after parent §5.4): an update that changes
nothing answers **the receiver**, and allocates nothing: `withAt: i put: x`
where the element is already `==` to `x`; `ValueSet with: x` where an `=`
element is present; `ValueMap withAt: k put: v` where the value at an `=` key
is already `==` to `v`; `without:` / `withoutKey:` of an absent element or
key; `withAll:` of an empty collection.

**`ValueSequence`** (indices are 1-based; an index out of range signals
`SubscriptOutOfBounds`, as `Array at:` does):

| Selector | Answers | protoCore operation |
|---|---|---|
| `with: x` | the receiver with `x` appended | `appendLast` |
| `withFirst: x` / `withLast: x` | `x` prepended / appended | `appendFirst` / `appendLast` |
| `withAt: i put: x` | element `i` replaced by `x` | `setAt` |
| `withAt: i insert: x` | `x` inserted before element `i`; `i` may be `size + 1` | `insertAt` |
| `withoutAt: i` | element `i` removed | `removeAt` |
| `withoutFirst` / `withoutLast` | the first / last element removed | `removeFirst` / `removeLast` |
| `withoutFrom: i to: j` | elements `i`..`j` removed | `removeSlice` |
| `without: x` | every element `=` to `x` removed (Pharo `copyWithout:`) | rebuild, O(n) |
| `withAll: aCollection` | the receiver with every element of `aCollection` appended | `extend` when the argument is list-backed, else append each |
| `, aCollection` | as `withAll:` (the inherited `,`, answered in the receiver's species) | `extend` |
| `copyFrom: i to: j` | elements `i`..`j` (Pharo's name: its meaning holds) | `getSlice` |

`withoutFirst` and `withoutLast` on an empty sequence signal
`SubscriptOutOfBounds` (***Proposed***: there is no element to remove, and an
answer of the receiver would hide the mistake).

**`ValueMap`:**

| Selector | Answers |
|---|---|
| `withAt: key put: value` | the map with that entry added or replaced (an `=` key already present keeps the stored key, as `Dictionary` does) |
| `withoutKey: key` | the map without that key; the receiver when absent |
| `withAll: x` | the map with every entry of `x` (a `Dictionary`, a `ValueMap` or `Association`s) put, in order |

**`ValueSet`:**

| Selector | Answers |
|---|---|
| `with: x` | the set including `x` |
| `without: x` | the set without `x`; the receiver when absent |
| `withAll: aCollection` | the set including every element |
| `union:` / `intersection:` / `difference:` | the set operations, as `ValueSet`s |

**Mutators are refused.** Every selector that changes a collection in place
(`at:put:`, `add:`, `addAll:`, `addFirst:`, `addLast:`, `remove:`,
`remove:ifAbsent:`, `removeFirst`, `removeLast`, `removeKey:`,
`removeKey:ifAbsent:`, `at:ifAbsentPut:`, `removeAll:`, `sort`, `sort:`, and
any other mutator a kernel collection class defines) signals
`ModificationForbidden` with a text that names the alternative (**VC1**, §7),
as `String >> at:put:` does (D34). A refusal is never a silent no-op.

### 4.6 Reads, iteration, species

- **Reads.** `ValueSequence`: `at:`, `first`, `last`, `size`, `isEmpty`,
  `notEmpty`, `includes:`, `indexOf:`. `ValueMap`: `at:` (`KeyNotFound` when
  absent), `at:ifAbsent:`, `at:ifPresent:`, `includesKey:`, `keys`, `values`
  (both `ValueSequence`s, order unspecified), `associations`, `size`.
  `ValueSet`: `includes:`, `size`.
- **Iteration** is the shared protocol of LANGUAGE.md §9.2 (`do:`,
  `collect:`, `select:`, `inject:into:`, `detect:` …). A value is never
  changed by a block, so iteration walks the receiver's own snapshot.
  `ValueMap >> do:` visits values, `keysDo:`, `valuesDo:`,
  `keysAndValuesDo:` and `associationsDo:` are as for `Dictionary`; hashed
  iteration order is unspecified (LANGUAGE.md §9.6).
- **Species.** `collect:`, `select:`, `reject:` and `,` answer a
  `ValueSequence` from a `ValueSequence`, a `ValueSet` from a `ValueSet`, and
  a `ValueSequence` of values from a `ValueMap` (as a `Dictionary` answers an
  `Array` of its values today, `speciesProtoOf` in `collection_prims.cpp`). Each result is born once,
  from the accumulated list, through `makeInstanceOfSpecies`.
- `associations` and `associationsDo:` make `Association`s, which are mutable
  objects; `keysAndValuesDo:` makes none. LANGUAGE.md says so.

### 4.7 Equality and hash

- `ValueSequence` inherits `SequenceableCollection >> =` and `hash`
  (`lib/kernel/collection.st`): same species, same size, elements `=` in
  order; the hash folds the size and the first eight elements. So
  `(ValueSequence withAll: #(1 2)) = #(1 2)` is false, as
  `#(1 2) = (OrderedCollection withAll: #(1 2))` is today.
- `ValueMap >> =`: the other is a `ValueMap` (or a subclass: there is none,
  §4.9), same size, and for every key the other holds an `=` key with an `=`
  value. `ValueSet >> =`: a `ValueSet` of the same size including every
  element.
- `ValueMap >> hash` and `ValueSet >> hash` (***Proposed***): the size folded
  with the **slot words** of the first eight slots of the `ProtoMap` in its
  ascending order, and, for a map, each of those slots' values' hashes summed
  within the slot. A slot word is derived from the key's `hash`, so `=`
  collections have the same slots whatever their insertion history; the
  order inside a colliding slot can differ, and the sum inside a slot is
  order-free. The hash is therefore bounded work, agrees with `=`, and is
  better spread than the `size` that `Set >> hash` and `Dictionary >> hash`
  answer (those are unchanged).
- Membership in a hashed collection follows LANGUAGE.md §9.6 (identity, then
  `=`; numbers across the tower), through the same `stKeySemantics()`.
- Immutability is shallow, as for values (parent §5.6): a `ValueSequence`
  holding an `OrderedCollection` can change its `=` and `hash` when that
  collection changes. Value collections that hold only values are immutable
  all the way down: the recommended form.

### 4.8 Conversion

| Message | Receiver | Answers | Cost |
|---|---|---|---|
| `asValueSequence` | `Array`, `OrderedCollection` (and subclasses, `SortedCollection` included) | a `ValueSequence` sharing the snapshot | O(1) |
| `asValueSequence` | any other collection (`Interval`, `Bag`, `Set`, a `String` …) | its elements in iteration order | O(n) |
| `asValueMap` | `Dictionary` | a `ValueMap` sharing the map and count | O(1) |
| `asValueMap` | a collection of `Association`s | built | O(n log n) |
| `asValueSet` | `Set` | a `ValueSet` sharing the map and count | O(1) |
| `asValueSet` | any other collection | built, deduplicated | O(n log n) |
| `asArray`, `asOrderedCollection` | `ValueSequence` | a new mutable collection sharing the snapshot | O(1) |
| `asDictionary` | `ValueMap` | a new `Dictionary` sharing the map and count | O(1) |
| `asSet` | `ValueSet` | a new `Set` sharing the map and count | O(1) |
| `asValueSequence` / `asValueMap` / `asValueSet` | a value of that class | the receiver | 0 |

A conversion is a **new object**, as `asArray` and `asString` are: the mutable
original stays mutable and keeps its identity. That is why it is not the
freeze parent §5.8 rejects: no reference to the original becomes immutable,
and no half-built object escapes, because the value is born complete from a
snapshot.

### 4.9 Subclassing, printing, concurrency, interop

- **Subclassing.** ***Proposed:*** the three classes cannot be subclassed:
  `subclass:` and `valueSubclass:` on them signal **VC2**. A program that
  wants a named kind of sequence composes: a value class with a field holding
  a `ValueSequence`.
- **Printing.** `a ValueSequence(1 2 3)`, `a ValueMap('a'->1 'b'->2)` and
  `a ValueSet(1 2)`, in the style of `OrderedCollection` and `Dictionary`
  (`lib/kernel/printing.st`). *(Corrected in implementation, Task 17: a
  `ValueMap` prints exactly as a `Dictionary` does, with no separator after
  the last entry, and a short Symbol key prints as the equal String (STATUS
  D35); the earlier example `a ValueMap(#a->1 #b->2 )` was not what either
  prints. STATUS D75.)*
- **Concurrency.** A value collection may be sent to, held by and read from
  any actor or thread without a proxy or a lock (parent §5.6, §10.1). The
  parent §8.1 pattern applies unchanged: a `ValueMap` in an atomic variable,
  updated with `update:with:` over `withAt:put:`.
- **MessagePack.** ***Proposed:*** `MessagePack encode:` accepts a
  `ValueSequence` as an array and a `ValueMap` as a map, exactly as it encodes
  `Array` and `Dictionary`; decoding still answers `Array` and `Dictionary`
  (unchanged). protoBaseST's encoders need the first half.
- **Other runtimes** see the immutable protoCore object; cross-runtime
  conversion is unchanged and out of scope (§9).

### 4.10 Cost in cells per operation

Let **W** be the birth of one value-collection object from its template (one
immutable object cell with its attribute slots; expected 1 to 2 cells,
measured by plan Task 10 and reported). n is the size. protoCore's
`ProtoList` keeps at most 5 elements inline in one cell and a longer list as a
balanced tree (`protoCore.h`).

| Operation | Value collection | Mutable collection today |
|---|---|---|
| birth, n ≤ 5 | W + 1 | the same cells, plus a mutable handle cell, a mutable reference (one space-wide atomic increment), a finalizer and a removal lookup at death (§1.1); the table entry comes with the first write |
| `withAt:put:` / `at:put:` | W + O(log n) list cells | O(log n) list cells, plus a new state in the shard: a path copy of the shard's AVL tree (O(log m) cells, m the mutables in that shard) and a compare-and-swap; the superseded state is retired by the collector |
| `with:` / `add:` | W + O(log n) | the same, plus the shard path copy |
| `withoutAt:` / `removeAt:` | W + O(log n) | the same, plus the shard path copy |
| `withAll:` / `,` of a list-backed argument (size m) | W + O(log n + log m) | the same, plus the shard path copy |
| `ValueMap withAt:put:` / `Dictionary at:put:` | W + O(log n) map cells + 1 bucket list cell | the same, plus the shard path copy |
| an update that changes nothing (identity rule) | **0** | the shard path copy (a write of the same value still publishes) |
| conversion sharing a snapshot (§4.8) | W | W + a mutable handle and reference (§1.1) |
| reading (`at:`, `includesKey:`, iteration) | 0 | 0 (plus the resolution of the current state) |

The asymptotic data cost is the same: both are path copies of a persistent
structure. The difference is what the mutable path adds on every write and at
death: a table entry, a shard path copy, a compare-and-swap, a superseded
state and a finalization. A value has none of them, which is the cost the F1
profile points at (§1). The W figures and the per-operation figures for n =
2, 5, 100 and 10 000 are measured with `ProtoContext::allocatedCellsCount` and
reported in the release notes, not assumed.

## 5. Part C: births that need no value class

### 5.1 The rule

§1.1 lists the mutables protoST makes for the program. For each kind this part
asks one question: **is the object ever written after its birth in a way a
program relies on?** If not, it is born immutable (an immutable protoCore
object: `newChild(ctx, false)`, or `setAttributes` on an immutable template,
answering a new object), and it creates no mutable reference. If it is, it
stays mutable and stays in the table. Nothing is hidden from protoCore's
mutable table: an object that can change is a mutable and is registered as
one; the change is to stop making mutables of objects that never change
(the maintainer's rule).

How a refused write is detected is unchanged (§10, gap 4): protoCore's
`setAttribute` on an immutable receiver answers another object, and every
write site that can meet an immutable receiver compares the answer with the
receiver and signals `ModificationForbidden` when they differ, as
`storeInstVar` does today.

The kinds, in the order of references saved per typical transaction (§1.1):

| | Kind | Verdict | References saved per transaction (upper bound) | Semantic change |
|---|---|---|---|---|
| C1 | captured-variable environments whose names are never assigned after capture | **born immutable** | up to 1,971 (the share of read-only captures is not measured; plan Task 12 measures it) | none |
| C2 | literal arrays `#(…)` | **born immutable** (read-only literals) | the literal share of 976 | yes, D76 |
| C3 | `Association`s (`->`, `key:value:`, `associations`, `associationsDo:`) | **born immutable** | 328 | yes, D77 |
| C4 | integer `Interval`s | **born immutable** | 62 | none |
| C5 | brace arrays `{…}` | **stay mutable**; an opt-in value literal `#{…}` answers a `ValueSequence` | the brace share of 976, plus the 627 `asArray` results, once protoBaseST migrates | none for `{…}` |
| C6 | results of `collect:`, `select:`, `reject:`, `,`, `copy` | **follow the receiver's species**: values for value receivers (Part B), mutable for mutable and for read-only-literal receivers | 400 once protoBaseST's receivers are values | none |
| C7 | `on:do:`, `ensure:`, `ifCurtailed:` | **nothing to change**: they create no object (§1.1) | 0 | none |
| C8 | signaled exceptions | **stay mutable** | 0 (none in the transaction) | — |
| C9 | instances, `OrderedCollection new`, `Dictionary new`, `Set new`, `copy` of a mutable | **stay mutable**; values are the program's choice (Parts A, B) | up to 1,202 (instances, `OrderedCollection`, `Dictionary`, `Set`) once protoBaseST migrates | — |

### 5.2 C1: closure environments of read-only captures

**What happens today.** When an inner block captures a name, the scope that
declares it (a method, or a block whose parameter or temporary an inner block
reads) allocates a mutable environment per activation (`MAKE_CAPTURED`), binds
each declared captured name in it (`DEFINE_CAPTURED`: a write right after
birth), and every later access goes through it (`PUSH_CAPTURED`,
`STORE_CAPTURED`). The environment is a mutable because a captured variable is
a variable: a block made earlier must see a later assignment, and an
assignment inside a block must be seen by the method.

**When the mutable is not needed.** If no assignment to any name of the
environment can run after the first closure that captures it is made, no
closure can observe a change, and the environment can be built, once, with its
final values, as an immutable object. This is the common case:

- **arguments** of methods and blocks are read-only in protoST (the compiler
  refuses `x := …` on an argument: "arguments are read-only"), so a captured
  argument is never assigned after capture. `detect: [:e | e = x]`,
  `do: [:e | out add: (e at: key)]`, `[:tr | tr … aName …]` are of this form;
- **temporaries** whose every assignment precedes, in execution order, every
  closure that captures them (`| s | s := tr semanticSession. ^ items collect:
  [:e | s … e]`).

**The compile-time rule** (***Proposed***, conservative). A captured name `n`
declared in scope `S` is *sealable* when:

1. `n` is an argument of `S`; or
2. `n` is a temporary of `S` and every assignment to `n`
   a. is in `S`'s own body, not inside any real (non-inlined) block, and
   b. textually precedes the first real block of `S` (at any depth of inlined
      blocks) that references `n`, and
   c. is not inside an inlined loop (`whileTrue:`, `whileFalse:`, `to:do:`,
      `to:by:do:`, `timesRepeat:`, `repeat`) whose body also contains a real
      block that references `n`.

An environment is **sealed** (born immutable) when every name it binds is
sealable; otherwise it is exactly today's mutable environment. Partial
sealing (an immutable parent for the sealable names, a mutable child for the
others) still makes one mutable per activation and saves nothing; it is not
done.

A name the rule cannot prove sealable stays a mutable binding: the rule only
ever errs towards today's behaviour.
In a pre-birth `initialize` (Part A, A6) the fields are temporaries bound
before the body runs; they are sealable under rule 2 like any temporary, so a
validating block that reads a field the initializer does not reassign after
the block makes no mutable.

**Code.** For a sealed scope the compiler emits no `MAKE_CAPTURED` /
`DEFINE_CAPTURED` prologue. Its sealable names are ordinary frame locals
(`PUSH_LOCAL` / `STORE_LOCAL`, the fast path). Before each real block that
captures one of them it emits a new instruction,
`SEAL_CAPTURED k` (opcode 67): if the activation's sealed environment is not
made yet (a hidden local of the scope, `__sealed__`, still nil), it builds it
in one step, `parent->newChild(ctx, false)` followed by one `setAttributes`
from the locals listed in the module's seal table entry `k`, stores it in the
hidden local and in frame slot 0 (`setCaptured`); otherwise it does nothing.
`parent` is the environment the activation inherited (slot 0) for a block, or
`objectProto` for a method, as `MAKE_CAPTURED` uses today. `PUSH_BLOCK` then
captures it as today, inner blocks read the names with `PUSH_CAPTURED` through
the parent chain as today, and the declaring scope keeps reading its locals.
Because rule 2 forbids assignments after the first capturing block, the
values sealed at the first `SEAL_CAPTURED` are the values every closure of
the activation must see.

**What does not change.** Blocks stay immutable objects; `PUSH_CAPTURED`,
`STORE_CAPTURED` and `DEFINE_CAPTURED` keep their code; a scope with an
assigned-after-capture name compiles exactly as today. The de-optimised copy
of an inlined block (`deoptEnter`, used when an inlined block must become
real) keeps its mutable scope dictionaries: it is a rare path and its
dictionaries are written after birth by design.

**Edge cases.**
- `thisContext` and the debugger read a sealed name from the frame local in
  the declaring scope and from the environment in inner blocks: the same
  value. The DAP server has no "set variable" request (STATUS.md D70), so no
  debugger write can reach a sealed environment; if one is added, it must
  refuse a write to a sealed capture, and D70's note says so.
- An exception or non-local return between assignments and the first
  `SEAL_CAPTURED` leaves the environment unmade, which no closure can observe
  (none was made).
- A block that is defined but never evaluated still seals at its `PUSH_BLOCK`
  site; the cost is one immutable object, the same count as today's mutable
  one but without a reference.
- Statically, the rule is per scope and per name; no runtime check is added to
  `STORE_LOCAL`.

**Cost.** Today: one handle cell, one write publication per declared name
(each a shard path copy), a finalizer and a removal. Sealed: one immutable
child cell and one `setAttributes` (one object cell for up to four names, its
attribute storage beyond), no reference, no shard traffic.

### 5.3 C2: literal arrays are read-only

**Today** `#(1 2 3)` is built by `MAKE_ARRAY` **at every evaluation**, as a
fresh mutable `Array`, like a brace. A program can write into it, and the
write is lost at the next evaluation, which rebuilds it.

**Proposed:** a literal array is born **immutable**, as an `Array` that refuses
mutators, the behaviour Pharo adopted for literals (read-only literals,
`ModificationForbidden`). The compiler emits a new instruction for
`ArrayLit` nodes, `MAKE_LITERAL_ARRAY n` (opcode 68), whose handler builds the
same immutable `born` object `makeArrayInstance` already builds and pushes it
without the final `clone(ctx, true)`. Nested literal arrays are read-only too.
`{…}` keeps `MAKE_ARRAY`.

- `#(1 2) class == Array`, `isArray`, `=`, `hash`, `printString`, iteration and
  every read are unchanged; `#(1 2) = {1. 2}` stays true.
- **Mutators refuse** (`at:put:`, `sort`, `sort:`, `replaceFrom:to:with:`
  and `replaceFrom:to:with:startingAt:`, the `Array` writers protoST has,
  the last two added by Task 13a; any primitive that writes `__data__`; list
  corrected in implementation, Task 17): `ModificationForbidden`, text
  `a literal Array is read-only: at:put: cannot change it; send copy for a writable Array`.
  The `Array` write sites (`setData`, `setHashedData`, the sort primitive and
  the other `__data__` writes of `collection_prims.cpp`) compare the answer of the write with the
  receiver: one pointer comparison on the write path, no work on reads.
- `copy`, `shallowCopy`, `collect:`, `select:`, `,` on a literal answer
  **mutable** `Array`s, as they do for any `Array` (species `Array`).
- **Compatibility risk.** Code that writes into a literal (`buf := #(0 0 0).
  buf at: 1 put: x`) now signals. Plan Task 13 runs every conformance test, the
  examples, the tutorial listings and protoBaseST's suite against the change
  and lists every hit; each is fixed with `copy` or a brace. D76 records the
  deviation from Blue Book Smalltalk (where literals were writable, but shared)
  and the agreement with Pharo.

### 5.4 C3: `Association`s are values

**Today** `->` makes a mutable child of the `Association` prototype and writes
its key and value right after birth (the F1 pattern). `key:` and `value:`
write it later. protoST's `Dictionary` does not hold `Association`s (it holds
a `ProtoMap`); `associations` and `associationsDo:` make fresh ones, so a
write into one of them never reached the dictionary: the mutability was
already disconnected from any collection.

**Proposed:** an `Association` made by `->`, `Association key:value:`,
`Association new`, `associations`, `associationsDo:`, the MessagePack decoder
and the other kernel sites (`makeAssociation`) is born immutable, with both
attributes in one `setAttributes` on an immutable association template.
- `key`, `value`, `=`, `hash`, printing, `Dictionary add:`, `addAll:`,
  `withAll:` are unchanged.
- `key:`, `value:` and `key:value:` (instance side) refuse on an immutable
  association: `ModificationForbidden`,
  `an Association is a value: value: cannot change it; answer a new one with withValue:`.
  New `withKey:` and `withValue:` answer a new association.
- An instance of a **user subclass** of `Association` made with `basicNew` /
  `new` through its own class stays an ordinary mutable instance: the refusal
  is by representation (the write answers another object), not by class, so
  such a subclass keeps working.
- D77 records the deviation (Pharo's `Association` is mutable, and Pharo's
  dictionaries hold their associations, which protoST's never did).

### 5.5 C4: integer `Interval`s

`makeIntervalInstance` makes a mutable child and writes start, stop and step.
The language cannot write an `Interval` (LANGUAGE.md §9, "lazy and read-only";
the bounds are written only by this C++ constructor). **Proposed:** one
`setAttributes` of the three bounds on `intervalProto->newChild(ctx, false)`.
No visible change. `NumericInterval` (non-integer bounds, `setFrom:to:by:`)
is a Smalltalk class and stays as it is (a later value-class candidate, §9).

*Note, 2026-12-31: 0.20.1 changes this (maintainer decision 3b on the 0.20.0
open items). `NumericInterval` is born immutable, and its `size` over integer
bounds divides with `//`, so it no longer makes a `Fraction`.*

### 5.6 C5: brace arrays stay mutable; `#{…}` is a value literal

A brace `{a. b}` is an `Array` the program may write into (`args := {nil.
nil}. args at: 1 put: x` is ordinary Smalltalk), and an `Array` that escapes
into a callee cannot be proved unwritten. It **stays mutable**.

**Proposed:** a new literal, `#{ e1. e2. … }`, evaluates its expressions like a
brace and answers a `ValueSequence` (§4) in one immutable birth (instruction
`MAKE_VALUE_SEQUENCE n`, opcode 69). `#{` is free in protoST's lexer today (a
malformed-symbol error). This makes the value form as short as the brace,
which matters for protoBaseST's pervasive
`PBFrozenDict withAssociations: { 'k' -> v. … }` (a brace plus immutable
associations, C3, becomes `#{ 'k' -> v. … }` with no mutable at all). It
replaces the non-goal "no literal syntax" of the earlier draft. GNU Smalltalk
uses `#{Name}` for binding literals; protoST has no binding literals, and the
document says so.

### 5.7 C6: derived collections follow the receiver's species

`collect:`, `select:`, `reject:`, `,`, `copyFrom:to:`, `copyWith:`, `reverse`
and `copy` answer an object of the receiver's species. For a value collection
the species is the value class, so the result is born immutable (Part B,
§4.6). For a mutable collection, and for a read-only literal (C2, species
`Array`), the result is a fresh mutable collection, because Smalltalk code
relies on writing into the result of `copy` and `collect:`. No rule makes an
`Array` result immutable because its receiver was.

### 5.8 C7 and C8: protected blocks and exceptions

- `on:do:`, `ensure:` and `ifCurtailed:` are C++ `try` blocks around
  `invokeBlock`; they make no object, mutable or not (probe2, phases c and d).
  What the inventory attributed to them is the capturing environment of the
  enclosing method (C1).
- A **signaled exception** stays mutable: `messageText:`, `signal:`, `retry`,
  `resume:`, `return:`, `pass`, `outer` and `signalerContext` write or read
  state that changes after birth, and handlers rely on it. It does not occur in
  the measured transaction.

### 5.9 What stays as it is

- **Strings, Symbols and `ByteArray`s** are already immutable values (D34).
- **Blocks** are already immutable objects.
- **`Array`, `OrderedCollection`, `Dictionary`, `Set`, `Bag`** made by the
  program (`new`, `new:`, `with:`, braces, `asArray`, `copy`) keep their
  representation and their fast paths; the only change on their path is C2's
  pointer comparison after a write.
- Instances of classes declared with `subclass:` stay mutables (C9).

## 6. Acceptance: measured, never assumed

### 6.1 The instruments

Two counts, both read through `headers/protoCore.h`, both exact:

- **Mutable births:** `ProtoSpace::nextMutableRef`, the space's next mutable
  reference, a public atomic data member of `ProtoSpace` (present in 3.6.1).
  Every mutable birth, written or not, increments it once (§1.1), and nothing
  else does. Reading it costs one relaxed atomic load, so the difference of two
  reads is the number of mutables born in between, on every thread of the
  space. It is the primary instrument: "no mutable" means a delta of zero.
  It is a data member, not a function; the gap is recorded in §10 (gap 1), and
  the wrapper is the only protoST code that reads it.
- **Mutable-table entries:** `ProtoSpace::findMutableCycles(ctx).handles`,
  "entries in the mutables table" (`MutableGraphReport`). It walks the live
  mutable graph and stalls the collector while it runs, so it belongs in tests
  and diagnostics only. It counts **written** live mutables: a mutable that
  was never written has no entry (§1.1).

- **C++:** `protoST::mutableBirthCount(ctx)` and
  `protoST::mutableHandleCount(ctx)` in `src/primitives/state_prims.cpp`
  (declared in `state_prims.h`), thin wrappers.
- **Language:** private diagnostics, `Smalltalk __mutableBirthCount` and
  `Smalltalk __mutableHandleCount`, documented in `docs/debugging.md` (not in
  LANGUAGE.md: they are not part of the language). Each answers an Integer.

Properties that make timing-free assertions possible:
- the birth count only grows, by exactly one per mutable birth, so a loop of
  N mutable births raises it by at least N, and a loop that makes no mutable
  raises it only by what other code of the process makes meanwhile (nothing,
  in a test that runs no actor and no timer);
- a written live mutable has an entry, so N live written mutables give a
  handle count of at least N, whatever the collector has done; a program that
  writes no fresh mutable cannot raise the handle count.

So each value assertion is `births after - births before <= 16` (a slack for
the fixed objects the measured code may create once, such as a first
materialised literal; measured in Task 2 and written in the test; the
expected value is 0), with the same bound on handles, and each control
assertion is `>= N`. Both hold or fail deterministically.

### 6.2 Criteria

1. **A value instance creates no mutable.** With `N = 10000` values kept
   alive in one `ValueSequence` (built with `with:`), born from the generated
   constructor of a value class whose `initialize` validates and derives (with
   or without a block that captures an argument, which C1 seals), the birth
   and handle counts rise by at most the slack. The same holds for `withX:`
   and `withAll:` with a `ValueMap` argument. The control (the same loop with
   a `subclass:` class whose `initialize` assigns) raises both by at least N.
2. **An update of an immutable collection creates no mutable.** The same
   bound for N `with:`, `withAt:put:`, `withoutAt:` on a `ValueSequence`, N
   `withAt:put:` and `withoutKey:` on a `ValueMap`, N `with:` / `without:` on
   a `ValueSet`, and N sharing conversions from one live `Array`.
3. **rt5-style loops rewritten with values stay flat.** A benchmark
   (`benchmarks/micro/value_churn.st`, plan Task 18) runs rt5's shape: rounds
   of churn, each followed by the same timed allocation phase (10 × 200 000
   `Array new: 4`). Modes: `put` (rt5's mutable churn, the baseline), `seq`
   (`(ValueSequence new: 2) withAt: 1 put: k`), `value` (a two-field value
   class, `Pair a: k b: k`), `withx` (`p withA: k`) and `map`
   (`ValueMap new withAt: k put: k`). Each run self-reports the writes done
   (`VERIFIED <rounds × per>`) and the birth and handle counts before and
   after.
   - **Deterministic part (gate):** every value mode's birth and handle deltas
     are within the slack.
   - **Timing part (release gate, serial, quiet machine, fresh library copy per
     run):** for each value mode, the mean of the last two rounds' times is at
     most **1.25 ×** the first round's. The `put` baseline's ratio is
     reported beside them. If the baseline does not reproduce the F1 growth
     (ratio below 1.3), flatness is **not demonstrated** on that machine, and
     the report says so instead of claiming it. A breach of 1.25, or an
     undemonstrated result, blocks the release until the maintainer accepts
     it, as parent §14.1 does for its gate.
4. **The plain path does not slow down.** `perf stat -r 3 -e cycles` of the
   existing benchmarks (`benchmarks/compare_builds.py`, `micro/instances.st`,
   `micro/vm_ops.st`, `comparable/attr_lookup.st`), 0.19.3 against the 0.20.0
   candidate, fresh copies. A slowdown above noise is reported and explained,
   not hidden.
5. **Part C creates no mutable where it says so.** Births stay within the
   slack for N evaluations each of: a method whose block captures only an
   argument (`#(1 2) detect: [:e | e = x] ifNone: [nil]` with a non-literal
   receiver held in a variable), a block whose inner block captures the outer
   block's parameter, a temporary assigned once before its capturing block,
   a literal `#(1 2 3)`, `k -> k`, `Association key: k value: k`,
   `d associations` of a one-entry `Dictionary`, `(1 to: k)` not inlined, and
   `#{ k. k }`. Controls raise births by at least N: a temporary assigned
   inside its capturing block (`t := 0. coll do: [:e | t := t + e]`), a
   temporary assigned after the capturing block, a brace `{k. k}`, and
   `Array new: 2`. The transaction of §1.1 (`count_mutables.st`, 20 warm-up
   and 2 measured commits) is re-measured with `gdb_origin2.py` before and
   after Part C and both tables are written in the release report; the
   expected drop is reported as measured, never estimated.

   *Maintainer note, 2026-12-31 (decision 2a on the 0.20.0 open items): read
   this criterion as "no mutable per `Association`". `associations` answers a
   mutable `Array`, as every derived `Array` does, so `d associations` makes
   one mutable per call (the `Array`) and none per `Association`;
   `associationsDo:` is the mutable-free route and makes none.*
6. **Cells are reported.** The W figure, a value-class birth (2 and 6
   fields), `withX:`, and §4.10's rows at n = 2, 5, 100, 10 000, measured with
   `allocatedCellsCount` in a unit test that prints them (`WARN`) and asserts
   only loose upper bounds.

No test asserts a wall-clock time; criterion 3's timing part is a release
gate run by a script, never a `ctest` case.

## 7. Errors and their texts

Parent §12 V1–V17 are unchanged. New ids:

| Id | When | Class | Text |
|---|---|---|---|
| V18 | a kernel class with a native representation as the superclass of a value class (A9) | `Error` | `the value class Ids cannot inherit from Array: its instances have a native representation; hold one in a field instead` |
| V19 | `derivedNames:` with `subclass:` (A10) | `Error` | `derivedNames: is a clause of valueSubclass: only; Account is declared with subclass:` |
| V20 | redeclaring a class with the other kind (A11) | `Error` | `Point is already declared as a value class; a class keeps the kind it was declared with` (and `… as a mutable class; …`) |
| VC1 | a mutator sent to a value collection (§4.5) | `ModificationForbidden` | `a ValueSequence is a value: at:put: cannot change it; answer a new one with withAt:put:` (the class, the selector and the alternative vary; a mutator without a direct alternative ends `; build a new one with the with… messages`) |
| VC2 | `subclass:` or `valueSubclass:` on a value collection class (§4.9) | `Error` | `ValueSequence cannot be subclassed; hold one in a field of a value class instead` |
| VC3 | `ValueMap withAll:` / `asValueMap` given an element that is not an `Association`, or an argument that is not a collection | `InvalidArgument` | `withAll: expects key -> value Associations, not 3` (the selector varies: it names the message sent, `withAll:`, `asValueMap` or `ValueMap with:`; noted in implementation, Task 9) |
| VC4 | a mutator sent to a read-only literal `Array` (§5.3) | `ModificationForbidden` | `a literal Array is read-only: at:put: cannot change it; send copy for a writable Array` (the selector varies: it names the message sent, `at:put:`, `sort`, `sort:`, `replaceFrom:to:with:` or `replaceFrom:to:with:startingAt:`; noted in implementation, Task 17) |
| VC5 | `key:`, `value:` or `key:value:` sent to an immutable `Association` (§5.4) | `ModificationForbidden` | `an Association is a value: value: cannot change it; answer a new one with withValue:` (`withKey:` for `key:`; `key:value:` names `->`) |
| VC6 (added in implementation, Task 8) | `asValueSequence`, `withAll:` or `,` reading a collection without a native store (a program's `Collection` subclass, walkable only through a `do:` that gathers into a mutable), or an argument that is not a collection (§4.8) | `InvalidArgument` | `asValueSequence expects a collection with a native store, not a Stack; send it asArray first` (the selector and the class vary; a non-collection: `withAll: expects a collection, not 3`) |
| V12, derived field (added in implementation, Task 5) | assigning a derived field outside `initialize`; a derived field has no `withX:` (parent §5.5) | compile/install error | `cannot assign to the field 'area' of the value class Rect: a value is complete at birth; initialize derives it (line N)` |
| V8, updates (added in implementation, Task 6) | defining a generated `withX:` or `withAll:` on a value class (parent §5.2; parent §12 gives only the constructor's text) | compile/install error | `withX: is a generated update of the value class Pt and cannot be redefined; give your method another name (line N)` (`withAll:` alike) |
| V21 (added in implementation, Task 5) | a value class constructed after it was redeclared with other fields while it kept an `initialize` compiled for the old ones (a later REPL input or module) | `Error` | `the initialize of the value class Pt was compiled for other fields than it has now; define it again` |

Index and key errors are the existing ones: `SubscriptOutOfBounds` (as
`Array at:`), `KeyNotFound` (as `Dictionary at:`). Pinned phrases (for
conformance): *is a value*, *cannot change it*, *answer a new one with*,
*native representation*, *valueSubclass: only*, *keeps the kind*, *cannot be
subclassed*, *is read-only*, *send copy*, *initialize derives it*, *was
compiled for other fields than it has now*, *generated update*, plus the parent's pinned phrases.

## 8. Migration, compatibility and documentation

### 8.1 Existing protoST code

- **Nothing changes** for a program that uses none of the new forms, with
  these exceptions, each recorded in CHANGELOG and STATUS:
  - `setInstVar:from:to:` is removed (A14);
  - three new globals, `ValueSequence`, `ValueMap` and `ValueSet`. A program
    that declares a class of one of those names now redeclares a kernel class.
    `Object subclass: #ValueMap …` on a kernel value collection signals VC2;
    the CHANGELOG names the three and the remedy (rename);
  - a **write into a literal array** signals VC4 (§5.3); the remedy is `copy`
    or a brace;
  - `key:`, `value:` and `key:value:` on an `Association` made by `->` or by
    the kernel signal VC5 (§5.4); the remedy is `withKey:` / `withValue:` or a
    new `->`.
  Sealed closure environments (C1) and immutable `Interval`s (C4) are not
  visible to a program.
- **New deviations** (next free ids), with the reason column:
  - **D74** value classes (syntax, birth, pre-birth `initialize` with
    automatic chaining, `withAll:`, no freeze, shallow immutability);
  - **D75** the value collections and their names (not Pharo classes),
    mutators refused on them, `ValueMap` and `ValueSet` hash over slot words,
    `collect:` on a `ValueMap` answering a `ValueSequence`;
  - **D76** literal arrays are read-only (Pharo's behaviour, not the Blue
    Book's);
  - **D77** `Association`s made by the kernel are values (Pharo's are
    mutable and held by dictionaries; protoST's dictionaries never held them);
  - **D78** the `#{…}` value literal (no Smalltalk dialect has it; GNU
    Smalltalk's `#{Name}` binding literal does not exist in protoST);
  - D63 closed: `setInstVar:from:to:` removed.
- **Kernel values** that hand-roll immutability (`UUID`, the calendar classes,
  `Decimal`, `Point`) may become value classes later, one measured change each
  (parent §13.1); not in 0.20.0.

### 8.2 protoBaseST (its own release, after 0.20.0)

What 0.20.0 makes possible, without deciding protoBaseST's design:
- **The slots `Array` becomes a `ValueSequence`.** `_unsavedWithSlots:`,
  `_installSlots:memo:`, `_copyWithSlots:` and `slotsPadded:` build the slots
  with `#{…}` (§5.6), `ValueSequence with:…` (up to eight) or `new:withAll:`
  plus `withAt:put:`, never through a brace literal. That removes one of the two
  mutables per path node. `stateAt:`-style reads are `at:`, unchanged.
- **The node.** `PBNode` is a `PBAtom`, whose `oid`, `saved` and `memo` are
  write-once fields filled after creation (an unsaved atom draws its oid on
  first need; the save sets `saved`). A value's fields are fixed at birth
  (parent §5), so a `PBAtom` cannot be a value class as it stands. Two ways
  are open to protoBaseST:
  1. keep the nodes a transaction builds as values (a value class holding the
     slots `ValueSequence` and the order key), and make the `PBAtom`, the one
     mutable, only for a node the commit saves;
  2. a post-birth write-once field on values, which this addendum does not
     design (§9, §11, open question 1).
- **The brace-of-associations idiom.** `PBFrozenDict withAssociations: {
  'k' -> v. … }` (dozens of sites) becomes `#{ 'k' -> v. … }` (zero mutables
  with C3), and `asArray` results that are only read become
  `asValueSequence` (627 references per transaction today, §1.1).
- **Evidence.** The F1 probes (`probe8.st` to `probe13.st`, `rt3.st`,
  `rt5.st`) are re-run after the migration, and the figures reported.
- `PBFrozenDict` may become a `ValueMap` (or hold one); `PBOrderKey`,
  `PBLabeledRoot` and the other hand-rolled values become value classes (parent
  §13.2, unchanged).

### 8.3 Documentation to update

- LANGUAGE.md: §3.2 (grammar: `valueSubclass:`, `derivedNames:`); a new §4.14
  "Value classes"; §4.4 (other ways to make an instance refused for values);
  §4.13.5 (the write table gains the value-field column); §8.1 (no new
  exception class; `ModificationForbidden`'s uses gain values); §9 (hierarchy
  diagram), §9.10 (mutability, rewritten around "mutable wrappers and
  values"), a new §9.11 "Value collections"; §10.9 (the pattern table's
  invariant row with `withAll:` and a `ValueMap`); §12.1 (`isValueClass`), §12.8
  (collection selectors); §14 (deviation summary).
- Tutorial: chapter 11 gains "Values, versions and retries" (parent §15);
  chapter 8 gains "Value collections"; chapters 10 and 14 drop
  `setInstVar:from:to:`.
- `docs/VM.md` and `docs/vm-examples/21-value-class.st` / `.txt`: the
  pre-birth `initialize` listing with `RETURN_FIELDS`.
- `docs/debugging.md`: `Smalltalk __mutableBirthCount` and
  `Smalltalk __mutableHandleCount`.
- LANGUAGE.md for Part C: §2.9 (literal arrays are read-only; the `#{…}`
  literal), §2.10 (the `#{` token), §4.5 or the closures section (a captured
  variable that is never assigned after capture is sealed: invisible, stated
  for the reader of `VM.md`), §9.9 (`Association` is a value; `withKey:`,
  `withValue:`), §9 `Interval` (born immutable, no visible change).
- `docs/VM.md`: `SEAL_CAPTURED`, `MAKE_LITERAL_ARRAY`, `MAKE_VALUE_SEQUENCE`,
  with `docs/vm-examples/22-sealed-capture.st` / `.txt`.
- `docs/STATUS.md` (D74+, D63 closed, test counts), `docs/ROADMAP.md` (explicit
  state II shipped), `CHANGELOG.md`, `README.md` (feature list),
  `KNOWN_ISSUES.md` if an item is opened, `tests/conformance/README.md` (the
  new folder).

## 9. Non-goals

- **Post-birth write-once fields on values** (lazy fields), the protoBaseST
  `oid` / `saved` case. protoCore's lazy object (`newLazyChild`: one value
  computed at most once, published by compare-and-set, no table entry) could
  back one such field per object; designing it is a maintainer decision (§11).
- A literal syntax for `ValueMap` and `ValueSet`, and any compile-time
  folding of `#(…) asValueSequence` (late binding: `asValueSequence` can be
  redefined). `#{…}` (§5.6) is the one value literal.
- Making brace arrays, signaled exceptions, or the results of `copy` /
  `collect:` on mutable or literal receivers immutable (§5.6–§5.8).
- Partial sealing of a closure environment that binds an assigned-after-
  capture name (§5.2), and any runtime check on `STORE_LOCAL`.
- Caching a literal array across evaluations (one object per literal):
  protoST materialises literals per evaluation on the running thread (D26);
  C2 changes mutability, not identity.
- A **`ValueBag`**, a sorted value collection, a value `Interval`, value
  strings beyond `String`.
- **Subclassing** the value collections (VC2).
- Changing the representation of `Array`, `OrderedCollection`, `Dictionary`,
  `Set`, `Bag` or blocks (§5.9).
- Converting kernel values (`Point`, `UUID`, calendar, `Decimal`) to value
  classes.
- Cross-runtime conversion of value collections (protoPython, protoJS).
- Deep-immutability checks (parent Q3: shallow).
- A conditional multi-attribute publish in protoCore (parent §20).
- Any protoCore change, and any mutable structure that bypasses the global
  mutable table.

## 10. protoCore: what is used, and the gaps

**Used, all public and present in 3.6.1:**
- `ProtoObject::newChild(ctx, false)`, `newClone(ctx, false)`,
  `setAttribute` / `setAttributes` on an immutable receiver (answer a new
  object), `getOwnAttributeDirect`, `getAttribute`;
- `ProtoList` (`appendFirst`, `appendLast`, `setAt`, `insertAt`, `removeAt`,
  `removeFirst`, `removeLast`, `removeSlice`, `getSlice`, `extend`, `getAt`,
  `getSize`), `ProtoContext::newList`;
- `ProtoMap` with `hashedPut`, `hashedGet`, `hashedRemove`, `hashedForEach`
  and protoST's `KeySemantics`, and `ProtoMap::getIterator` / `nextKey` for
  the slot words of §4.7;
- `ProtoSpace::nextMutableRef` (read only), `ProtoSpace::findMutableCycles(ctx).handles`
  and `ProtoContext::allocatedCellsCount` for the acceptance.

**Gaps, designed around; nothing is asked of protoCore:**
1. **No accessor for mutable births or table entries.** Births are read from
   the public data member `ProtoSpace::nextMutableRef` (one relaxed load, its
   low 40 bits are the sequence); a protoCore accessor
   (`ProtoSpace::mutableBirthCount()`) would make that a function contract,
   and is the one small addition worth asking for, not a requirement. Table
   entries need `findMutableCycles`, which walks the graph and stalls the
   collector; it is used only by tests and the diagnostic (§6.1).
2. **`ProtoMap::getSize` counts slots, not entries.** Value maps and sets store
   their count, as `Dictionary` and `Set` do.
3. **`ProtoList::getHash` and `ProtoMap::getHash` are structural**, not the
   language's `=` (`1 = 1.0`, equal ropes). Hashes are computed in protoST
   (§4.7).
4. **No public predicate "is this object mutable".** protoST does not need
   one: value-ness is a class mark, and a refused write is detected as today
   (`setAttribute` answers another object).
5. **An immutable object can carry at most one post-birth value** (the lazy
   slot of `newLazyChild`). This bounds any future lazy-field design (§9).
6. **Every mutable birth increments one space-wide atomic**
   (`nextMutableRef`), shared by all threads: Part C removes births, so it
   also lowers traffic on that cache line (not measured); nothing is asked of protoCore.

## 11. Open questions for the maintainer

1. **Post-birth write-once fields on values.** Without them a `PBAtom` (lazy
   oid, `saved`, `memo`) cannot be a value class, and protoBaseST must take
   way 1 of §8.2 (values inside the transaction, an atom per saved node).
   Should a later release design `lazyNames:` on value classes, bounded by
   protoCore's one lazy slot per object, or is way 1 the intended shape?
2. **The names** `ValueSequence`, `ValueMap` and `ValueSet` (§4.2). They are
   cheap to change before Task 8 starts and expensive after the release.
3. **Read-only literal arrays (D76).** They follow Pharo and remove one
   mutable per literal evaluation, but code that writes into a literal
   breaks (plan Task 13 lists every hit before the change is kept). Approve, or
   keep literals writable (C2 is then dropped and its share of the 976 brace
   and literal references stays).
4. **Immutable `Association`s (D77).** `value:` on an association answered by
   `->` stops working; protoST's dictionaries never held associations, so no
   dictionary changes. Approve, or keep them mutable (C3 dropped, 328
   references per transaction stay, each written at birth).
5. **The `#{…}` value literal (D78)**, its spelling, and whether it belongs
   in 0.20.0 or later.
6. **A protoCore accessor for mutable births** (§10, gap 1): reading
   `nextMutableRef` directly is public but undocumented as a contract.

**Answers (maintainer, 2026-12-30).**
1. No post-birth write-once fields on values: a value is fixed at birth, with
   no `lazyNames:`. protoBaseST draws each atom's oid at construction (byte
   parity with rc6 allows it) and keeps the saved state and the memo in a
   commit-level or space-level map, so its atoms can be value classes.
2. The names `ValueSequence`, `ValueMap` and `ValueSet` are approved.
3. D76 is approved: literal arrays are read-only.
4. D77 is approved: `Association`s are values.
5. D78 is approved as specified (`#{…}`), in 0.20.0.
6. Reading the public `ProtoSpace::nextMutableRef` field is sufficient; no
   protoCore accessor (protoCore stays unchanged).

Everything else is decided in this addendum (§12) and can be revised in
review.

## 12. Decisions this addendum makes (***Proposed***)

Part A: A1 marks; A2 layout; A3 birth on the template; A4 shared constructor
primitive and V6 by arity; A5 placement of generated methods (hidden parent for
the overridable ones); A6 pre-birth compilation with `RETURN_FIELDS`,
`^` and non-local returns through the epilogue, `thisContext` under V10; A7
registry; A8 the V5 list and the frame-free `new` path; A9 native kernel
superclasses refused (V18); A10 V19; A11 a class keeps its kind (V20); A12
reflection; A13 `withAll:` takes a `ValueMap`; A15.

Part B: the three names; representation as immutable template clones with
shared snapshots; eight `with:` keywords; the identity rule for updates; the
update selectors of §4.5; mutators refused with VC1; species; hashed hash over
slot words; conversions sharing snapshots; no subclassing (VC2); printing;
MessagePack encoding; the private `Smalltalk __mutableBirthCount` and
`Smalltalk __mutableHandleCount`; the acceptance bounds (slack 16, ratio 1.25,
baseline 1.3).

Part C: C1 the sealable-name rule, all-or-nothing sealing per scope,
`SEAL_CAPTURED` (67) with a hidden `__sealed__` local and one `setAttributes`;
C2 read-only literals through `MAKE_LITERAL_ARRAY` (68) and the pointer
comparison at the collection write sites (VC4); C3 immutable kernel
associations, `withKey:` / `withValue:`, refusal by representation so mutable
subclasses keep working (VC5); C4 immutable integer intervals; C5 braces stay
mutable and `#{…}` answers a `ValueSequence` through `MAKE_VALUE_SEQUENCE`
(69); C6 species decides derived results; C7, C8 nothing to change; the
deviation ids D74–D78.
