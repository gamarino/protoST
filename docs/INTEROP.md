# protoST — Cross-Language Interop Strategy

**Track 5 (see [`docs/ROADMAP.md`](ROADMAP.md)). Sub-slice T5-a complete.**

This document describes how protoST consumes objects and modules produced by
another protoCore runtime — protoJS, protoPython, or any registered
`proto::ModuleProvider` — and the type-mapping rules that make that work. It
also specifies the cross-repository follow-up: the live tri-runtime process
that the protoST repo alone cannot deliver.

---

## 0. What is verified, and what is not (2026-09-29)

Read this section before the rest. The later sections describe the design. This
one records what has actually been run with a **real** second runtime in the
same process, protoScala, and what has been run only against a provider that
the test harness simulates. The evidence is protoScala's test
`umd/protost-interop` and the reproducer in
[`tests/interop/`](../tests/interop/README.md), which links protoST and
protoScala into one executable.

| Claim | Status | Evidence |
|-------|--------|----------|
| protoST registers `provider:st`, and it is reachable with protoScala in the process | Verified with a real runtime | `umd/protost-interop`, `BothProvidersAreReachableInOneProcess` |
| A protoScala program's `import st.counter_lib` resolves and `import st.counter_lib.Counter` binds | Verified with a real runtime | `umd/protost-interop`; the program prints the value as `<object>` |
| The value protoScala receives is the protoST cell itself (same address, same `getHash`) | Verified with a real runtime | `umd/protost-interop` `NO-COPY PROOF`; `test_cross_runtime_provider.cpp` with a bare `ProtoSpace` |
| The imported class survives a GC cycle in each space | Verified with a real runtime | `umd/protost-interop`, `AForeignValueSurvivesACollectionOnBothSides` |
| protoScala can read the imported protoST object's attributes | **Works with protoCore 2.6.0 or later; did not with 2.5.0** | protoCore 2.5.0 kept one table of mutable states per space, so through protoScala's context `Counter` had no `__class_name__` (K4). protoCore 2.6.0 (2026-09-29) made that table process-global, which fixes it: protoScala's `ProtoSTInterop.AForeignObjectsStateIsReadThroughTheCallersContext` reads `__class_name__` and writes an attribute protoST then reads. The 0.4.0 package depended on protoCore 2.5.0; 0.5.0 required 2.6.1, and 0.17.5 requires 3.6.1, so both include the fix. |
| A foreign runtime calls a protoST method | **Does not work** | By design (§4.2): a protoST method is not a `proto::ProtoMethod`. |
| protoST imports a module from a real foreign runtime | **Does not work** | `.scala` via `provider:scala`: `module not found`. That provider finds its host from `ctx->space`. `.so` via `provider:compiled`: the import resolves, then `doesNotUnderstand: add#2`. |
| protoST calls a protoCore method (`proto::ProtoMethod`) exported by a module | Verified with a C++ module (2026-10-21); not with another runtime | A call-form send calls it (§3.5). `tests/umd/` imports protoCore's example geometry module, a provider in its own shared library, and catches the error types it defines by name. |
| protoST consumes a foreign module: import, unary/keyword dispatch, immediates, collections, blocks | Tested with a simulated provider only | `tests/unit/test_t5a_interop.cpp`. Its "foreign" objects are built in protoST's own space, with a primitive registered in protoST's own table. |
| The installed `protost` / `protoscala` binaries interoperate | **No** | Neither binary links the other runtime. `protoscala` answers `no provider registered for 'st'`. `protost` has no option to add a provider to its chain. |
| protoJS, protoPython, protoClojure | Untested | They register no provider that protoST can reach. |

**Why objects were not readable across runtimes (protoCore 2.5.0 and earlier).** Each runtime owns its own
`ProtoSpace`. Up to 2.5.0, protoCore resolved a mutable object's current state through
`context->space->mutableRoot`, keyed by the object's `mutable_ref`
(`protoCore/core/ProtoObject.cpp`). An object read through a context of the
other space therefore resolved in the wrong table; since protoCore 2.6.0 the
table is process-global. What the probe shows about
symbols is narrow: the symbol `add` was the same pointer in both runtimes, but
`add` is 3 bytes, and protoCore stores strings of up to 6 bytes inline in the
pointer word, so that says nothing about longer keys. Longer keys are
interned in a symbol table; protoCore's CHANGELOG (2.2.0) makes that table
process-wide, but this probe did not compare a longer key across the two
runtimes. The two symptoms measured:

- the read finds nothing, which is the case for the protoST class read from
  protoScala;
- the read returns **another object's data without any error**. Through
  protoST's context, a protoScala module object answered
  `__class_name__ = 'Number'`, the name of a protoST class.

The second symptom is consistent with each space numbering its `mutable_ref`s
independently, but that explanation has not been confirmed.

---

## 1. Why interop is structurally cheap

Every protoCore runtime — protoCore itself, protoJS, protoPython, protoST —
represents *all* of its values as `proto::ProtoObject`s built from the same
64-byte cell. There is no per-language object representation. A Python object,
a JavaScript object, and a protoST object are the *same kind of thing* at the
kernel level: a cell with a prototype chain and a sparse-list of attributes.

Consequences, which are the whole point of the shared kernel:

- A "foreign" object **is** a `ProtoObject`. protoST needs no wrapper type, no
  proxy, no FFI marshalling layer to hold one.
- A foreign object's *methods* are just *attributes* — a method is a value
  stored on the object (or on a prototype in its chain) under a selector key.
- A protoST message send `obj selector` resolves by walking `obj`'s prototype
  chain with `getAttribute(selectorSymbol)` — exactly the same walk protoCore
  uses for every runtime. So sending a message to a foreign object is not a
  special path; it is the *ordinary* path.

This holds when both runtimes read an object through a context of the
`ProtoSpace` that owns it. Each runtime owns a separate space today, and a
mutable object's state is resolved per space. Across two real runtimes the
ordinary path therefore does **not** reach the other runtime's objects (§0).
The consequences listed above are the design; §0 records what is verified.

---

## 2. How protoST consumes a foreign UMD module

### 2.1 The module-resolution chain

protoCore's Universal Module Discovery (UMD) resolves an `Import` through a
**resolution chain** held on the `ProtoSpace`. The chain is a `ProtoList` of
`ProtoString` specs. Each spec is either:

- `provider:<alias>` or `provider:<guid>` — delegate to a `ModuleProvider`
  registered with the global `proto::ProviderRegistry`; or
- a filesystem path — a `FileSystemProvider` fallback.

`ProtoSpace::getImportModule` walks the chain entry by entry. For a
`provider:` entry it calls `ProviderRegistry::getProviderForSpec`, then
`provider->tryLoad(logicalPath, ctx)`. The first provider to return a non-nil
module wins; the result is cached in the process-global `SharedModuleCache`.

### 2.2 protoST's default chain — and the consumer-side gap

protoST's `STRuntime` constructor sets the resolution chain to **just its own
provider**:

```
["provider:st"]
```

`provider:st` is the `STModuleProvider` (F5 v2) that loads `.st` source
modules. A foreign runtime's provider — say protoPython's, registered with the
`ProviderRegistry` under alias `py` — can be *registered* yet remain
**unreachable from protoST**, because `provider:py` is not in protoST's chain.
UMD never consults a provider whose spec is absent from the chain.

That was the consumer-side gap. It is closed by:

```cpp
void STRuntime::addModuleProviderToChain(const std::string& providerSpec);
```

It appends a `provider:<alias-or-guid>` spec to this space's resolution
chain, **after** `provider:st`, and is idempotent. A host embedding protoST
alongside another runtime calls it once per foreign provider at startup:

```cpp
protoST::STRuntime rt;
// protoPython has registered its provider with the global ProviderRegistry.
rt.addModuleProviderToChain("provider:py");
// Now `Import from: 'some_python_module'` reaches protoPython's provider.
```

Placing the foreign spec *after* `provider:st` means a protoST `.st` module of
the same logical name still shadows a foreign one — protoST's own modules win.

### 2.3 A second consumer-side fix — per-space symbol resolution

`Import from:` (`prim_Import_from`) calls `getImportModule`, which returns a
*wrapper* object carrying the real module under an `exports` attribute, and
unwraps it. The unwrap previously interned the `exports` key in a
function-local `static` — binding it to the **first** runtime's `ProtoSpace`.
Symbols are interned **per `ProtoSpace`**, so in any *later* runtime the stale
key did not match the `exports` attribute that protoCore stamps on the wrapper
in that runtime's space. The unwrap silently missed and returned the bare
wrapper; the next message send (`m SomeClass`) then failed with
`doesNotUnderstand`. The key is now resolved fresh from the live `ctx` on
every call. This matters for any process that constructs more than one
runtime — including a tri-runtime host.

(protoCore's CHANGELOG states that since 2.2.0 symbols are interned
process-wide. The 2026-09-29 two-runtime probe found the symbol `add` to be
the same pointer in protoST and protoScala, but `add` is short enough to be
stored inline in the pointer, so that case does not test the interning.
Resolving the key per call is correct either way.)

### 2.4 What `Import` yields

`Import from: '<logical-path>'` returns the foreign module as a plain
`ProtoObject`. Its exported classes/objects are attributes; protoST reads them
with ordinary unary sends. (The code blocks of §2–§3 that import
`foreign_module` or `doubler.py` need a module served by another runtime's
provider, which the `protost` binary cannot load (§0), so they are marked
`no-run` for the documentation check. Where a unit test exercises the path,
the section names it.)

```smalltalk no-run
m := Import from: 'foreign_module'.
w := m Widget.            "unary send → reads the `Widget` attribute"
w doubleIt: 21.           "keyword send → dispatches to a foreign method"
```

---

## 3. The type-mapping strategy

### 3.1 Immediates and strings — shared, zero-conversion

The following are **shared cell types** across every protoCore runtime. A
value of one of these types produced by a foreign runtime *is*, bit for bit,
a protoST value of the same type. No conversion, no copy, no adapter:

| Type | protoCore representation | protoST sees it as |
|------|--------------------------|--------------------|
| Small integer | tagged immediate (`SmallInteger`) | `SmallInteger` |
| Large integer | `LargeInteger` cell | a protoST integer |
| Boolean | `PROTO_TRUE` / `PROTO_FALSE` immediate | `true` / `false` |
| `nil` | `PROTO_NONE` immediate | `nil` |
| Character | tagged immediate | a `Character` |
| Float / double | float cell | a `Float` |
| String | rope of cells (`ProtoString`) | a `String` |

A foreign integer flows straight into protoST arithmetic, a foreign boolean
drives a protoST `ifTrue:ifFalse:`, a foreign string compares equal to a
protoST string literal — all with **no conversion step**:

```smalltalk no-run
m := Import from: 'foreign_module'.
(m answerInt) + 1.                                   "42 + 1 = 43"
(m answerBool) ifTrue: [ 'yes' ] ifFalse: [ 'no' ].  "foreign Boolean"
(m answerString) = 'hello'.                          "foreign String, true"
```

This is exercised by `tests/unit/test_t5a_interop.cpp` against the simulated
provider of §5, whose values live in protoST's own space. No real foreign
runtime has passed an immediate or a string to protoST (§0).

### 3.2 Objects and methods — transparent dispatch

A foreign object's methods are attributes. A protoST message send dispatches
by selector through the shared `getAttribute` walk, so a foreign method is
invoked with no special-casing. Two kinds of foreign method are reachable:

- **Native method.** A protoCore method cell (`proto::ProtoMethod`), which
  is also how protoST stores its own primitives (0.10.0). protoST's SEND
  dispatch calls it directly with the receiver as `self` and the arguments as
  a `ProtoArguments` descriptor. (In the stand-in test the foreign provider
  binds a protoST-style primitive, `primitiveMethod<F>` — see §5.)
- **Attribute-stored value.** A non-callable attribute. A *unary* send reads
  it back as the result (`w label` → the stored value); a non-unary send to a
  value attribute is, correctly, an error.

**A foreign function as a value.** Every send to a native method calls it,
unary sends included (0.10.0; before, a unary send answered the method cell
itself), and no protoST expression answers the method cell. A protoST
program holds a foreign function the way it holds any function: as a block
over the receiver, or as the selector, sent later with `perform:`:

```smalltalk no-run
w := m Widget.
double := [:n | w doubleIt: n].          "a function value: a block"
(#(1 2 3) collect: double).              "→ #(2 4 6)"
sel := #doubleIt:.
w perform: sel with: 5.                  "→ 10"
```

The block is an ordinary protoST closure: it can be stored, passed and sent
`value:` like any other, and each evaluation sends `doubleIt:` to `w`, so it
calls the method `w` has at that moment. Handing the method cell itself to
another runtime is a host's job (C++), not a protoST program's. Test:
`tests/unit/test_t5a_interop.cpp`, "a foreign method is held as a value by a
block or by its selector".

A foreign object also passes transparently through protoST collections
(`Array`, `OrderedCollection`, …) and through blocks — it is an ordinary
`ProtoObject`, so nothing along those paths needs to know its origin.

### 3.3 Collections — the impedance point

Collections do **not** share a representation the way immediates do. A
Python `list`, a JavaScript `Array`, and a protoST `Array` are three different
*wrapper objects*, each its own runtime's class with its own protocol:

- protoST's `Array` / `OrderedCollection` are objects carrying a backing
  `ProtoList` under a `__data__` attribute, responding to `at:`, `do:`,
  `size`, `collect:`, … Since 0.20.0 the value collections `ValueSequence`,
  `ValueMap` and `ValueSet` (LANGUAGE.md §9.11) carry the same `ProtoList`
  or hashed `ProtoMap`, but are themselves immutable objects: another runtime
  that holds one sees an immutable protoCore object, and conversion across
  runtimes is unchanged.
- A foreign collection is *that runtime's* wrapper, responding to *that
  runtime's* protocol (Python's `__getitem__`/`__len__`, JS's `length`/index
  access, …).

A foreign collection handed to protoST is therefore **not** a protoST
`Array`. protoST has two correct ways to consume it:

1. **Send it the foreign protocol.** If protoST code only needs to read
   elements, it can send the foreign collection the messages that runtime's
   collection understands. This works because dispatch is transparent — but
   the protoST code must know the foreign protocol's selector names.
2. **Adapt via an explicit copy.** To treat the data as a first-class protoST
   collection (`do:`, `collect:`, `inject:into:`, species rules), copy the
   foreign elements into a native protoST collection by walking the foreign
   protocol once:

   ```smalltalk no-run
   bag := m Bag.                 "foreign collection wrapper"
   arr := OrderedCollection new.
   arr add: (bag item0).
   arr add: (bag item1).
   arr add: (bag item2).
   "arr is now an ordinary protoST collection."
   ```

The conversion is needed precisely at the point where protoST code wants the
*protoST collection protocol*, not merely element access. A future slice may
provide a reusable `ForeignCollectionAdapter` that wraps a foreign collection
and presents the `SequenceableCollection` protocol on demand; T5-a documents
the boundary rather than building the adapter.

### 3.4 Selector-naming considerations across the three languages

Dispatch is by selector *string*. The three languages name things
differently, so a protoST consumer must use the selector the foreign object
actually carries:

- **protoST / Smalltalk** — keyword selectors carry colons and argument
  structure: `at:put:`, `doubleIt:`. Unary selectors are bare: `size`.
- **protoPython** — method names are plain identifiers: `double_it`,
  `get_item`. A Python method taking one argument is exposed under a
  *single-identifier* selector, not a colon-keyword selector. protoST code
  calls it as a keyword send whose selector text is the bare Python name plus
  a colon only if the bridge chose to colon-decorate it; otherwise the
  protoJS/protoPython bridge decides the exposed selector spelling.
- **protoJS** — method names are plain identifiers too: `doubleIt`,
  `getItem`; camelCase is conventional.

The rule for a protoST consumer: **use the selector the foreign module
documents.** There is no automatic name mangling. When a foreign runtime
publishes a module intended for protoST consumption, its bridge layer is
responsible for choosing protoST-friendly selector spellings (e.g. exposing a
one-argument method under a `name:`-style keyword selector). Establishing a
shared selector-naming convention for published cross-language modules is
itself part of the cross-repo follow-up (§6).

### 3.5 Call-form sends and the protoCore convention

The cross-language friction noted in §3.4 (Python/JS methods live under
plain identifiers but protoST historically only fired such names via
unary sends with no args) is gone with the call-form syntax of LANGUAGE.md
§3.5.1. A foreign method exposed under its bare protoCore name —
`double_it`, `get_item`, `doubleIt` — is now invoked directly with
positional and named arguments:

```smalltalk no-run
"Python module: def double_it(x, name='hi'): ..."
m := Import from: 'doubler.py'.
m double_it(7, name = 'hello')        "→ same shape as the Python call"
```

`SEND_CALL` (`src/runtime/ExecutionEngine.cpp`) looks up the bare attribute
and handles a protoST bytecode method (an object carrying `__bc_ptr__`) and a
`proto::ProtoMethod` cell: a protoST primitive (0.10.0), or what a C++ module
and `protoscalac` export (since the protoCore 3.0.0 port). The method is
called directly with the receiver as `self`, the positional arguments, and the
named arguments under their interned names; a protoST primitive refuses named
arguments. The call is a native boundary: a `proto::ProtoException` the method
raises is signalled as a Smalltalk exception with its value unchanged, so
`on:do:` naming the module's own error type catches it (LANGUAGE.md §8.7), and
a C++ `std::exception` becomes a plain `Error`. This is exercised with
protoCore's example geometry module, a C++ provider in its own shared library
(`tests/umd/`, run through `tests/umd/umd_host.cpp`, which registers the
provider: the `protost` binary itself has no plug-in loader for native
providers). It has not been exercised with a protoScala or protoPython module;
the cross-space read problem of §0 still applies to their mutable objects.

A protoST class can mirror the convention for outbound interop:

```smalltalk
Counter >> incr(by, factor = 1)
    value := value + (by * factor).
    ^ value.
```

Inside protoST, the method is stored under the bare attribute key `incr`, and
protoST's dispatcher does the arity and named-argument binding. Another runtime
**cannot** invoke it: a protoST method is not a `proto::ProtoMethod` (§4.2), and
in the 2026-09-29 probe protoScala could not even read the class's attributes
(§0). The keyword form `>> bar:` is still available for callers that prefer
the Smalltalk style. Call-form and keyword-form methods live as distinct
attributes and may coexist on the same class.

(Out of scope in v1: call-form sends to actor receivers; the async
message-envelope shape will gain a positional + named variant in a
follow-up. Smalltalk keyword sends remain the way to message an actor
in v1.)

---

## 4. protoST as a *provider*

F5 v2 registers `STModuleProvider` (alias `st`, GUID `protoST-source-v1`) with
the global `ProviderRegistry`, so any runtime that names `provider:st` — in its
resolution chain, or directly through `getProviderForSpec` — can import a protoST
`.st` module and receive its exported classes as `ProtoObject`s.

### 4.0 A guest in the host's ProtoSpace — the recommended shape (2026-10-24)

protoCore recommends one `ProtoSpace` per process (protoCore
`docs/GLOBAL_MUTABLE_TABLE.md`, "Recommended model"). A host runtime that loads
protoST constructs it in its own space: `protoST::STRuntime st(host.space())`,
on the host's main thread, after the host and destroyed before it. Then:

- **One heap, one collector.** Values of both runtimes are cells of one space;
  nothing is copied, and the module a host context imports is protoST's own
  object (no facade). `ProtoSpace::liveSpaceCount()` stays 1.
- **What is one per space stays the host's**: its primitive prototype slots
  (`smallIntegerPrototype`, `stringPrototype`, ...), its error factory, its heap
  policy and out-of-memory callback, its resolution chain (protoST appends
  `provider:st`). protoST resolves its own sends to primitive values -- nil,
  Booleans, Integers, Floats, Characters, Strings and Symbols -- through its own
  prototypes (`methodHolder`, `src/runtime/Bootstrap.h`), so `3 printString`
  is protoST's in protoST code and the host's in host code: a primitive value
  is interpreted by the language that operates on it. protoCore's own errors
  raised in protoST code are the host's error values, which a protoST handler
  selects by prototype like any foreign exception.
- **The boundary is unchanged in meaning.** An import (`tryLoad`) and a send
  (`__st_send__`) from host code cross the runtime boundary as a foreign one
  does (protoST's handlers are not offered a host error; a protoST error no
  handler takes leaves unchanged) -- but on a child context of the caller's
  context, which belongs to the shared space, so a call from any protoCore
  thread of the space is served (the child keeps protoST's frames and pins out
  of the caller's own slots, K18) (the one-thread restriction of §4.1 is for a caller in another
  space).

The sections below describe the shape where each runtime keeps its own space,
which protoCore still supports but no longer recommends.

### 4.1 Serving a caller in another runtime's ProtoSpace (Track Y)

"Nothing more is required on the protoST side" was **wrong**, and it took a real
second runtime in the process to find out. `ModuleProvider::tryLoad(path, ctx)`
receives the **caller's** context, and each protoCore runtime owns its own
`ProtoSpace`. `STModuleProvider` resolved its runtime from `ctx->space` (the S6
registry, adopted because a `thread_local` answered "not found" on every actor
worker) — and when the caller is another runtime that is a space protoST does not
own, so the lookup found nothing and a module that was there was reported as
absent. protoScala measured exactly that on 2026-09-24 and recorded it under its
R5; `import st.counter_lib` said `provider 'st' has no module 'counter_lib'`.

The cause is in the provider, not in protoCore, and nothing in protoCore changed.
A `ModuleProvider` is an object with its own state. So:

- **A caller in a space protoST owns** — an ordinary protoST import, from any of
  its threads — is unchanged: the runtime comes from the space registry and the
  load runs on the caller's context.

- **A caller in a space protoST does not own** is a cross-runtime import. The
  runtime comes from the provider's own state, `soleSTRuntime()`, which reads the
  same registry rather than caching an `STRuntime*`: the provider is registered
  once per process and outlives every runtime, so a captured pointer would dangle
  for any host that builds a runtime per test. Two registered runtimes make the
  choice ambiguous and are refused rather than resolved arbitrarily.

Two rules follow, and both are load-bearing:

1. **The load runs in protoST's own space.** protoST's prototypes, globals and
   interned symbols live there. Running a module's top level on a foreign context
   would intern the module's literals in the foreign symbol table and leave
   protoST's own later lookups of those names missing — §2.3's trap again, one
   level up.

2. **The module namespace is rebuilt as an object in the CALLER's context.**
   Only the mapping is rebuilt; every value is the protoST object itself, by
   address. The original rationale was per-space symbol interning, and it no
   longer holds: since protoCore 2.2.0 symbols are interned process-wide. The
   rebuild is still what makes the namespace readable from the caller, because a
   mutable object's state is resolved per space (§0). The same rule is why the
   **values** inside the namespace, protoST's own classes, are not readable from
   the caller's context.

`tests/unit/test_cross_runtime_provider.cpp` needs no sibling runtime: what makes
a caller foreign is a ProtoSpace protoST does not own, and a bare
`proto::ProtoSpace` is one. It asserts the import resolves, that the namespace
reads back with keys interned in the caller's space (comparing the two symbol
addresses, so it cannot pass by pointer-word accident), that the class the foreign
caller reads is the same cell protoST's globals hold — same address, same
`getHash` from either side — that "not my module" stays a plain miss, and that the
foreign-thread case is refused. It prints both addresses:

```
NO-COPY PROOF (protoST side)
  protoST space      = 0x...
  foreign space      = 0x...
  Counter via foreign = 0x743e4cf7e9c0  getHash = 127810928110016
  Counter via protoST = 0x743e4cf7e9c0  getHash = 127810928110016
```

protoScala's `umd/protost-interop` drives the same path from a real second
runtime: `import st.counter_lib as lib` in a protoScala program, and a forced
collection in each space. That test is in protoScala's repository and is built
only when protoST's libraries are found beside it. protoST's own test suite does
not run it. It proves that the reference arrives, not that it is usable: the
Scala program prints the value as `<object>`, and it cannot read the value's
attributes (§0).

### 4.2 What the publish direction does NOT cover

- **References, not readable values.** A protoST class or object crosses as a
  reference to the same cell. Its attributes read back only through a protoST
  context. Through the importing runtime's context they are absent (§0). A protoST **method** is an object carrying `__bc_ptr__`
  that protoST's `ExecutionEngine` interprets on SEND; it is not a
  `proto::ProtoMethod`, so a foreign runtime cannot call it directly. It sends
  the message through the one protoCore method protoST exports for that,
  `__st_send__` (§4.3).
- **One thread.** A cross-runtime load runs on protoST's root context, which only
  the thread that constructed the runtime may allocate on (D26), and a foreign
  caller has no context of its own in this space to chain to. An import from any
  other thread is refused with a message rather than raced.
- **One protoST runtime at a time.** A foreign caller reaches protoST through
  the alias `provider:st`, which names no particular runtime: with two live
  runtimes the import is refused as ambiguous. Runtimes constructed one after
  another are fine: each has a provider of its own, retired when the runtime
  is destroyed, and `provider:st` serves whichever runtime is the live one
  (KNOWN_ISSUES K1). Retiring blocks new lookups only: destroying a runtime
  while another runtime still imports from it, or still holds a protoST class
  or method it imported earlier, is a host lifetime error, since the
  bytecode those refer to is freed with the runtime.
- **A namespace snapshot.** protoST's module object is mutable; the namespace the
  importer receives is taken once, at import.
- **Errors cross unchanged.** An error the module's top level does not handle
  reaches the importing runtime as a `proto::ProtoException` whose value is the
  protoST exception object (or, for a module error it let through, the
  original exception), never as a string (LANGUAGE.md §8.7).

### 4.3 Sending a message from another runtime: `__st_send__`

`STRuntime` installs one `proto::ProtoMethod` on the root `Object` prototype,
under `__st_send__` (`src/modules/STForeignSend.h`), so every protoST class and
instance answers it. A caller needs protoCore alone:

```cpp
const ProtoObject* args[] = {createSymbol(ctx, "at:put:"), key, value};
obj->call(ctx, nullptr, createSymbol(ctx, "__st_send__"), obj, args, 3);
```

- `self` is the receiver; positional argument 0 is the exact Smalltalk selector
  (a String or Symbol); the rest are the message's arguments. Mapping a caller's
  own names onto selectors is the caller's concern (protoScala maps
  `d.at_put(k, v)` to `at:put:`). Named arguments are refused.
- The message is sent as a SEND does: class-side methods answer a class only, an
  unknown selector runs `doesNotUnderstand:` or signals `MessageNotUnderstood`, a
  primitive's C++ failure is signalled as an `Error`. A protoST call-form method
  (`>> incr(by, factor = 1)`) is not reached by a keyword selector, and a send to
  an actor is refused (its messages are asynchronous).
- For a caller in a space protoST does not own, the message runs on protoST's
  current context on the thread that constructed the runtime (D26); a call from
  any other thread is refused with a message, as an import is. A context that is
  not protoST's own (its root context, or one a protoST engine runs on) is never
  run on directly: the message runs on a child context of it (K18). This holds
  for a caller in protoST's own space too, and the rules below apply to every
  caller: no caller of `__st_send__` is protoST code.
- **The handlers of protoST code above the send are hidden while it runs**
  (`handlerStackDisableAll`), because the caller's frames lie between them and the
  send. An Error nothing inside the send handles leaves as the
  `UnhandledSTException` carrying it — or, when the barrier hid handlers, as a
  plain `proto::ProtoException` with the same value, so the boundary where the
  caller returns into protoST signals it again and the outer `on:do:` still takes
  it. A foreign exception that crossed protoST unhandled leaves as the very
  exception that arrived (E3). A non-local return, `retry`, `resume:` or a Future
  yield that would leave the send is reported as an error.
- Values cross unchanged. A protoST object a send creates and only the caller
  holds is not reachable in protoST's space, and protoCore does not trace one
  space's roots from another (protoCore `docs/GLOBAL_MUTABLE_TABLE.md`,
  "Limitations"): a caller that keeps one must keep it reachable in protoST too.

Tests: `tests/unit/test_cross_runtime_send.cpp` (from a bare foreign
`ProtoSpace`), and protoScala's `umd/protost-interop`, which calls protoST from
Scala programs and protoST back into Scala functions.

---

## 5. The stand-in foreign provider (test infrastructure)

protoJS and protoPython are not present in this repository, so the
cross-provider consumption path is verified with a **stand-in foreign
provider** that lives only in the test harness
(`tests/unit/test_t5a_interop.cpp`) — the production runtime is never polluted
with a fake provider.

`FakeForeignProvider` (alias `fake`, GUID `fake-foreign-runtime`) is a
`proto::ModuleProvider` registered with the global `ProviderRegistry`. On
`tryLoad` it builds a `ProtoObject` module deliberately shaped like a foreign
runtime's module: a `Widget` object with a primitive-backed method
(`doubleIt:`) and attribute-stored values (`label`, `version`); a `Bag`
foreign collection wrapper distinct from a protoST `Array`; and bare
immediates (`answerInt` 42, `answerBool` true, `answerString` "hello").

The one genuinely runtime-specific piece — a primitive-backed method — is
bound as a protoST primitive (`primitiveMethod<F>`). In the stand-in the test harness
plays the *coordinating host* that a live tri-runtime process would be (§6):
each runtime registers its own primitives, and the host wires the providers
together.

The tests drive protoST against it and assert: `Import` resolves through the
provider; unary and keyword sends dispatch to foreign methods; a foreign
object survives a round trip through an `OrderedCollection` and through a
block; immediates are used with no conversion; and a foreign collection is
consumed via the foreign protocol (with the adapter-copy sketch shown).

---

## 6. The cross-repo follow-up — the live tri-runtime process

T5-a delivers the protoST-side infrastructure and strategy. The full
end-to-end demonstration — protoJS, protoPython, and protoST all embedded in
**one process, sharing one `ProtoSpace`**, importing each other's *live*
objects — is a separate, cross-repository integration project. This section
specifies precisely what that project needs, so whoever builds it has the
plan.

### 6.1 What the host must do

A single host executable (or library) links all three runtimes' static
libraries. At startup it must, in order:

1. **Create exactly one `ProtoSpace`.** All three runtimes must share it —
   that is what makes a foreign object *be* a usable `ProtoObject` rather than
   something to marshal across a heap boundary. Each runtime must be
   constructed against this shared space rather than each creating its own.
   *(Today `STRuntime`, and the protoJS/protoPython runtime objects, each
   construct their own `ProtoSpace`. Sharing one space requires a small
   constructor change in each runtime to accept an externally-owned
   `ProtoSpace*` — this is the main piece of cross-repo work.)*
2. **Construct each runtime** against that space: the protoJS runtime, the
   protoPython runtime, the protoST `STRuntime`.
3. **Register each runtime's `ModuleProvider`** with the global
   `proto::ProviderRegistry` (protoST already does this for `provider:st`;
   protoJS and protoPython each register theirs).
4. **Wire the resolution chains.** For each runtime, append the *other* two
   runtimes' provider specs to its chain. protoST does this with
   `STRuntime::addModuleProviderToChain("provider:js")` and
   `addModuleProviderToChain("provider:py")`; protoJS and protoPython need an
   equivalent call (a small addition on their side if absent).
5. **Native methods need no coordination.** Since 0.10.0 a protoST
   primitive is a protoCore method cell, the representation every runtime on
   protoCore shares, so there is no per-runtime primitive table to namespace:
   a send calls the cell it finds. A protoST primitive honours protoCore's
   calling convention for every caller. Called directly through protoCore's
   `call` -- by another runtime, whether in its own space or sharing
   protoST's, or by embedder C++ -- it runs behind the same boundary
   `__st_send__` gives (§4.3): the runtime is resolved the same way (a
   foreign space's caller must be on the thread that constructed the
   runtime), the call runs on protoST's context (a child of a context that is
   not protoST's own), the handlers of protoST code above it are hidden, and
   errors leave as `ProtoException`. protoST's own sends skip that boundary:
   they leave a per-thread token naming the cell they call, which the
   primitive consumes. Only primitives are method cells; a method written in
   Smalltalk is reached through `__st_send__`, which serves both. protoScala
   calls protoST primitives directly (`umd/protost-interop`,
   `tutorial/15-modules-calling-smalltalk.scala`); both belong on protoST's
   pre-merge checklist. Test `tests/unit/test_primitive_methods.cpp`.

### 6.2 What the demo must show

- A protoPython class imported into protoST, instantiated, and its methods
  invoked as Smalltalk messages.
- A protoJS object imported into protoST, used the same way.
- A protoST class imported into protoPython and protoJS (the publish
  direction, §4).
- Immediates and strings crossing all three boundaries with no conversion.
- A foreign collection consumed via the documented adapter (§3.3).
- One concurrent GC, owned by the shared `ProtoSpace`, correctly tracing
  objects reachable from all three runtimes' roots.

### 6.3 Open items for the host project

- A shared selector-naming convention for published cross-language modules
  (§3.4), so a protoPython method is reachable from protoST under a
  predictable selector.
- The `ForeignCollectionAdapter` (§3.3) — a reusable wrapper presenting the
  protoST `SequenceableCollection` protocol over a foreign collection.
- The primitive-registry coordination mechanism (§6.1, step 5).
- A shared exception-translation policy — a foreign runtime's error object
  reaching a protoST `on: Error do:` handler, and vice versa.

---

## 7. Summary

| Concern | Status |
|---------|--------|
| protoST as a UMD *provider* (publish) | Done — F5 v2 |
| A provider serving a caller in ANOTHER runtime's ProtoSpace | Done — Track Y; §4.1; verified with protoScala |
| No copy at the boundary (same cell, same `getHash`, both sides) | Verified with protoScala — §4.1 |
| The importing runtime reading a protoST object's attributes | Does not work — §0 |
| A foreign runtime CALLING a protoST method | Not supported — §4.2 |
| protoST *consuming* a foreign provider's module | Tested with a simulated provider only (T5-a). Fails with protoScala — §0 |
| protoST calling a foreign `proto::ProtoMethod` | Not implemented — §3.5 |
| Per-space symbol resolution in `Import` unwrap | Fixed — T5-a |
| Immediates / strings cross with no conversion | Simulated provider only — T5-a tests |
| Foreign object message dispatch (unary + keyword) | Simulated provider only — T5-a tests |
| Foreign object through collections and blocks | Simulated provider only — T5-a tests |
| Foreign collection impedance + adapter boundary | Documented — §3.3 |
| Live tri-runtime process | Specified — §6; cross-repo follow-up |
| Bytes and files exchanged with other languages | Verified with CPython for MessagePack, `struct`, `zlib`, `hashlib` and the owner lock — §8 |

---

## 8. Interop through files and bytes (0.9.0)

The sections above are about objects shared inside one process. Since 0.9.0
protoST also exchanges **bytes** with other languages, and that needs no shared
`ProtoSpace`: a document, a record or a lock on a file is the same for every
reader. Since 0.10.0 a value that must be unique across processes and
languages (ProtoBase's UUIDs) can be built from `ByteArray randomBytes:` (the
operating system's generator, as Python's `os.urandom`) and dated with `Time
utcMicroseconds` (the Unix epoch, as Python's `time.time_ns() // 1000`).
What was run, with a real second implementation:

| Claim | Status | Evidence |
|-------|--------|----------|
| protoST and a Python ProtoBase-style process exclude each other on the owner lock of a file | Verified, when `python3` is installed | `cli_binary_lock_protobase` runs protoIO's `tests/ownerlock_peer.py` (`fcntl.flock`, as ProtoBase's `OwnerLock`) in both directions: the peer holds and protoST's `tryLock` answers `false`; protoST holds and the peer finds it busy. Skipped, visibly, without `python3` or the peer script |
| A MessagePack document written by CPython (`packb(use_bin_type=True)`) is read by protoST and re-encoded byte for byte | Verified, when `python3` and `msgpack` are installed | `cli_binary_interop`: `decodeOrdered:` then `encode:` give the original bytes (a 12-key map with every integer width, floats, str, bin, ext, nesting) |
| A document built by protoST (`MessagePackMap`) is read by CPython and equals `packb` of the same value, byte for byte | Verified, same conditions | `cli_binary_interop` |
| Integers, floats, CRC-32, BLAKE2b (plain and keyed) and SHA-256 written with `struct`, `zlib` and `hashlib` are read and recomputed by protoST, and protoST's own files equal CPython's | Verified, same conditions | `cli_binary_interop` (`facts_py.bin`, `facts_st.bin`) |
| Records framed as payload length, CRC-32 and payload by CPython are verified by protoST through `BinaryFile`, and protoST's `append:` produces the file CPython parses | Verified, same conditions | `cli_binary_interop` (`records_py.bin`, `records_st.bin`); the framing is a simplified one, not ProtoBase's record format |
| The vectors of protoIO (`packing`, `base64`, `crc32`, `blake2b`, `sha256_hmac`, `msgpack`: 440 entries) | Verified on every run | `15-binary/packing_vectors`, `digest_vectors`, `base64`, `msgpack_vectors`, generated from `protoIO/tests/vectors/*.json` by `tests/conformance/15-binary/gen_vectors.py` |
| protoST reads or writes a ProtoBase **storage** file (segments, root pointer, record layout) | **Not done** | Nothing in protoST knows ProtoBase's layout. `BinaryFile` provides what such a reader needs (positioned reads, append, `truncateTo:`, `sync`, `replace:with:`, `syncDirectory:`, the owner lock) and the codecs above provide the encodings; the format itself is not implemented |
| protoScala and protoClojure | Same protoIO library; not run from protoST | They use the same protoIO library; no test here exchanges data with them |
| The `BinaryFile` end guard against another runtime's writer on the same file | **Not seen** | Since protoIO 0.4.0 the guard is protoIO's `file::EndGuard`, so every runtime can keep one beside its own file objects, but a guard sees only the calls made through it: another runtime's file object, like another `BinaryFile` or another process, is outside it (`KNOWN_ISSUES.md` K8); take the owner lock |

Two cautions for anyone building on this. A `Dictionary` has no defined order,
so its MessagePack bytes can differ between runs; a format that must be
reproducible uses `MessagePackMap`. And the lock belongs to the open file, not
to the process: two `BinaryFile`s on one path conflict even inside one
process, and on Windows the locked byte cannot be read through another
descriptor, so a lock file should be dedicated.
