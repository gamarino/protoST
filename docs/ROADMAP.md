# protoST Roadmap

> protoST is a working language runtime, not a finished one. This document
> records what the completed tracks delivered and lays out the open work; every
> open track is something a contributor can pick up. Propose changes via pull
> request.

## What protoST is (and is not)

protoST is a **Smalltalk-syntax, actor-native runtime built on protoCore**. It
is not a Smalltalk-80 implementation and not a replacement for an image
environment. Its purpose is twofold:

1. **A demonstrator of protoCore's potential.** protoST exists to show what
   protoCore can sustain — a prototype-based object model, native threads
   without a global lock, a concurrent GC, structural-sharing collections —
   under a message-passing object language, next to the other runtimes built
   on the same kernel.
2. **The base for digital twins.** protoST is *not itself* a digital-twin
   platform. It is the substrate: actors as independently-scheduled state
   machines, cooperative yield, a module system. A real twin = protoST +
   physical-interface modules (loaded through the venv, reading and actuating
   the real world) + the user's actor logic.

**Standard-Smalltalk conformance is desirable but not the primary goal.**
protoST aims to be "as close and as compliant as reasonable", but it may add
**non-standard features** where they exhibit something protoCore makes
possible. The measure of success is not "does it match Smalltalk-80" but
"is it a coherent, complete, well-tested language that shows off the core".

## Where protoST stands today

Phases F1–F8 are complete, plus a backlog hardening pass. Tracks 1–11 below
are also complete; each has a `trackN-complete` git tag (`track1-complete` …
`track11-complete`). The latest release is `v0.19.3` (2026-12-28; floor
protoCore 3.6.1 and protoIO 0.8.0; its `.deb` is built against protoCore 3.6.2
and also runs on protoCore 3.7.0). The release history is in
[`CHANGELOG.md`](../CHANGELOG.md); the current test count and the state of
each item are in [`STATUS.md`](STATUS.md). Release **0.4.0**
(tags `v0.4.0` and `v0.4.1`) was the Smalltalk-semantics audit described
below, with 1041 `ctest` cases passing at commit `d3f7235`.

0.17.0 (2026-11-24) added explicit state I: instance-variable modifiers
(constant, write-once, atomic; [`LANGUAGE.md`](LANGUAGE.md) §4.13).
Explicit state II ships in 0.20.0 (0.18.0 shipped the `String` and
`BinaryFile` work and 0.19.0 `ScopedValue` first; the release is in
preparation on the branch `feat/explicit-state-ii`): value classes, fixed at
birth, with a pre-birth `initialize` (§4.14, D74); the value collections
`ValueSequence`, `ValueMap` and `ValueSet` (§9.11, D75); and fewer hidden
mutables: sealed closure environments for read-only captures, read-only
literal arrays (D76), `Association`s as values (D77), immutable integer
`Interval`s and the `#{ … }` value literal (D78). The removal of
`setInstVar:from:to:`, deprecated since 0.17.0, is part of it (D63 in
`STATUS.md`, closed): a send is `MessageNotUnderstood`; use
`compareAndSet:from:to:`. Still open: converting the kernel's hand-rolled
values (`Point`, `UUID`, the calendar classes, `Decimal`) to value classes,
one measured change each, and protoBaseST's migration to values, its own
release.

| Area | Status |
|------|--------|
| Lexer, parser, bytecode VM (non-recursive engine) | ✅ |
| Closures with capture | ✅ |
| Classes, instances, methods, instance variables | ✅ |
| `self` / `super` sends, class-side methods | ✅ |
| Modules (file-based) + protoCore UMD integration | ✅ |
| Actors, Futures, parallel scheduler, **cooperative yield** | ✅ |
| Interactive REPL | ✅ |
| DAP debug adapter (VS Code) | ✅ |
| Wide bytecode operands (no 256-local ceiling) | ✅ |
| `printString` / `printOn:`, literal-style printing of built-in values | ✅ (0.4.0) |
| `new` sends `initialize`; `Character`; exact `Fraction` division | ✅ (0.4.0) |
| Class variables from either side; class-instance variables | ✅ (0.4.0) |
| `doesNotUnderstand:` overrides; `Transcript`; specific error classes | ✅ (0.4.0) |
| Uncaught errors print class, text and a `Class>>selector (file:line)` trace | ✅ (0.4.0) |
| Actor wait cycles signal a "deadlock" Error instead of hanging | ✅ (0.4.0) |
| Heap ceiling; Ctrl-C interrupts a running program | ✅ (0.4.0) |
| Documentation examples run against the build (`tests/docs/`) | ✅ (0.4.0) |

Tracks 1–11 (a complete language core, the collection hierarchy, a standard
library, a conformance suite, onboarding material, packaging and benchmarks)
are kept below as a record of what each track delivered. The open work is
Phase 2 (Tracks 12–17) and the digital-twin layer.

## How this roadmap works

The project uses a **spec → plan → implementation** flow: a track is first
specified, then broken into a small plan, then implemented with review. The
design documents written for Tracks 1–11 are kept in
[`docs/archive/design-specs/`](archive/design-specs/README.md) as examples of
the format. [`VM.md`](VM.md) is the guided tour of the compiler, the bytecode
and the interpreter. A contributor picking up a track should:

1. Open an issue describing the slice they want to take.
2. Write (or extend) a design note for it in the issue or pull request.
3. Break it into small, reviewable steps.
4. Implement them with tests, keeping the suite green.

**Guiding principle — minimal decoration over protoCore.** Before building a
mechanism in protoST, check whether protoCore already provides it (collections,
GC roots, threading, contexts, the UMD module system). Reimplementing what the
core already does is a regression, not a feature.

---

## Tracks

Each track is independent enough to be owned by a different contributor or
group. Dependencies are noted; respect them.

### Track 1 — Language core completeness — ✅ done

**Status:** complete (tag `track1-complete`): non-local return and the full
exception protocol — `signal`, `on:do:`, `return:` / `resume:` / `retry` /
`pass`, `ensure:` / `ifCurtailed:` and UMD exception translation.

**Goal:** make protoST expressive enough to write real programs.

- **Non-local return.** `^expr` inside a nested block must return from the
  *enclosing method*, not just the block. The engine is already non-recursive
  with an explicit `frames_` stack (F6 v3 A), so non-local return is frame-stack
  unwinding — tractable. *Prerequisite for exceptions.*
- **Exceptions.** The Smalltalk exception protocol: `[ ... ] on: E do: [:e| ]`,
  `signal`, `signal:`, `ensure:`, `ifCurtailed:`, and resumable/retry semantics.
  Built on the same unwinding machinery as non-local return.

**Why it matters:** without these, every "demo" stays toy-sized. This is the
single highest-priority track — it unblocks almost everything else.

**Dependencies:** none (non-local return first, then exceptions).
**Size:** large. Good first slice: non-local return alone.

### Track 2 — The collection hierarchy — ✅ done

**Status:** complete (tag `track2-complete`): `Array`, `OrderedCollection`,
`Set`, `Bag`, `Dictionary` and `Interval`; the `do:` / `collect:` / `select:` /
`inject:into:` iteration protocol; the `#()` and `{}` literals.

**Goal:** a real Smalltalk collection protocol, built on protoCore primitives.

protoCore already provides `ProtoList`, `ProtoTuple`, `ProtoString`,
`ProtoSparseList`, `ProtoSet`, `ProtoMultiset` — these cover, or can be
composed into, every Smalltalk collection. The work is the **language-level
hierarchy and protocol**, not new data structures:

- `Collection` → `SequenceableCollection` (`Array`, `OrderedCollection`,
  `Interval`) and `HashedCollection` (`Set`, `Bag`, `Dictionary`).
- The iteration protocol: `do:`, `collect:`, `select:`, `reject:`, `detect:`,
  `detect:ifNone:`, `inject:into:`, `with:do:`, `do:separatedBy:`, etc.
- Map each Smalltalk class onto the right protoCore primitive. As shipped:
  `Array` / `OrderedCollection` / `Bag` ← `ProtoList`, `Set` and `Dictionary`
  ← `ProtoMap` through protoCore's hashed-collection helper (Track S; `Bag`
  keeps one list slot per occurrence, because `ProtoMultiset` counts
  occurrences of one pointer, not of objects equal under `=`), `Interval` computed lazily from three
  integer attributes.

**Why it matters:** the iteration protocol *is* the Smalltalk programming
experience. It also makes the standard library possible.

**Dependencies:** blocks (done); benefits from exceptions (`detect:` signals).
**Size:** large; naturally splits per collection class.

### Track 3 — Advanced object model (the protoCore showcase) — ✅ done

**Status:** complete (tag `track3-complete`): extensible classes from modules,
multiple inheritance and mixins via `uses:`, and runtime behaviour composition
via `addBehavior:` (see D21 in [`STATUS.md`](STATUS.md) for its limit).

**Goal:** expose object-model capabilities that go *beyond* standard Smalltalk
— this is where protoST most directly demonstrates protoCore.

- **Extensible classes from modules.** Import a class from a module, subclass
  it locally with a new or overridden method, and use `super` to reuse the
  original. `super` already works; this track wires the module + subclass +
  super story end-to-end and documents it as a first-class pattern.
- **Multiple inheritance & class aggregates.** protoCore supports multiple
  parents (`addParent`, `setParents`, `getParents`). Standard Smalltalk is
  single-inheritance; protoST can deliberately offer more — surface multiple
  inheritance and **on-the-fly behavior aggregation** at the language level.
- **Rich mixins.** A syntax/protocol for composing behavior:
  `Object subclass: #Foo uses: {MixinA. MixinB}`, adding behavior to a class
  at runtime, etc.

**Why it matters:** this is the most direct "look what the core enables"
track — capabilities JS and Python classes do not have in the same form.

**Dependencies:** a stable language core (Track 1); modules (done); `super`
(done).
**Size:** medium-large.

### Track 4 — Standard library ("batteries included") — ✅ done

**Status:** complete (tag `track4-complete`): the `lib/` infrastructure,
`Stream`, the math protocol, `Random`, `JSON` and `Time`. In 0.4.0 streams,
`Random`, `Time`, `Date` and `Duration` moved into the kernel (`lib/kernel/`,
no import); the `stream`, `random` and `time` modules remain for
compatibility. 0.5.0 added input and output: files, standard streams,
arguments, environment and processes in the kernel (`lib/kernel/io.st`), and
the `net` (TCP, TLS client, UDP) and `http` (client and server) modules.
0.9.0 added binary data to the kernel: `ByteArray`, `BinaryFile` (positioned,
durable, lockable files), the byte-order readers and writers, checksums and
digests, `MessagePack`, and `Future` deadlines (`after:`, `within:`,
`waitWithin:`). 0.10.0 (2026-11-13) adds `ByteArray randomBytes:` (OS random
bytes) and `Time utcMicroseconds` (the wall clock in microseconds), the
ground protoBaseST needs for its identifiers, on protoIO 0.5.0.

**Goal:** a Python-style standard library — the modules every program needs.

A set of `.st` modules loadable through the module system: streams, date/time,
math, random, structured I/O, JSON, and whatever the collection track does not
already cover. Each module ships with its own tests and docs.

**Why it matters:** "batteries included" is what makes a language usable
without a fight. It is also the **most community-friendly track** — each
module is an independent, self-contained contribution.

**Dependencies:** collections (Track 2), exceptions (Track 1), modules (done).
**Size:** open-ended; one module = one contribution.

### Track 5 — Cross-language UMD interop — ✅ done

**Status:** complete (tag `track5-complete`) on the consumer side: protoST
imports modules from a foreign UMD provider, verified against a stand-in
provider, and the strategy is documented in [`INTEROP.md`](INTEROP.md). A live
process hosting several runtimes at once is follow-up work.

**Goal:** import objects/classes defined in protoJS or protoPython into
protoST (and vice-versa) when they share a `ProtoSpace`.

F5 v2 already registers protoST as a UMD provider in protoCore's
`ProviderRegistry`. The next step is a coherent strategy for **using objects
created by another language's runtime** — a Python object imported into
protoST, its methods invoked as Smalltalk messages; a Smalltalk object handed
to protoJS. This is the showcase of the "three runtimes, one core" ecosystem.

**Why it matters:** it makes the ecosystem real rather than three parallel
silos.

**Dependencies:** F5 v2 (done); coordination with protoJS / protoPython.
**Size:** medium; needs cross-project design.

### Track 6 — A complete, defensible test suite — ✅ done

**Status:** complete (tag `track6-complete`): the language reference
[`LANGUAGE.md`](LANGUAGE.md) and a 214-test conformance suite derived from it;
the five discrepancies the suite uncovered were fixed. The conformance suite
keeps growing with each feature.

**Goal:** a test suite that proves protoST behaves correctly — not one that
merely confirms "what was implemented is what was implemented".

When this track was written, the tests were largely written alongside the code
they test. A defensible
suite must be designed **independently of the implementation**:

- Write a **protoST language specification** — the expected behavior of the
  language (core, collections, actors, modules), standard *and* non-standard.
- Build a conformance suite against that spec, authored without reference to
  the implementation details.
- Cover the actor/concurrency model, GC-rooting under pressure, and the
  non-standard extensions explicitly.

**Why it matters:** when this track was written, the suite had 188 tests
written alongside the code, which measured regression rather than correctness.
The conformance suite derived from `docs/LANGUAGE.md` is what lets the project
make defensible claims. As of 2026-09-29 (commit `d3f7235`), `ctest` runs
1041 cases, all passing; the 0.4.0 audit added a regression test for each
fix of a wrong result, crash or hang, and
`tests/docs/run_doc_snippets.py` runs the examples of the documentation.

**Dependencies:** runs alongside everything; the specification
(`docs/LANGUAGE.md`) grows with each track.
**Size:** large, ongoing.

### Track 7 — Onboarding: examples & tutorials — ✅ done

**Status:** complete (tag `track7-complete`). The onboarding goal is delivered
by the dual-audience tutorial (Track 8) and the example set (Track 9), which
includes two digital-twin simulations; the tagged commit also added the REPL
meta-commands (`:load`, `:reset`, `:vars`, `:time`).

**Goal:** make protoST approachable for developers coming from JavaScript or
Python.

- "Smalltalk for JavaScript developers" and "… for Python developers" guides.
- A progressive tutorial teaching basic Smalltalk (messages, blocks, classes).
- A cookbook of worked examples, including a real digital-twin example once the
  physical-module story (below) exists.

**Why it matters:** a community-driven project needs a low barrier to entry.

**Dependencies:** grows with the language; the basics can start immediately.
**Size:** ongoing.

Tracks 8 and 9 develop this onboarding goal in depth — the tutorial and the
example set are its concrete deliverables.

### Track 8 — A dual-audience tutorial — ✅ done

**Status:** complete. The tutorial is [`docs/TUTORIAL.md`](TUTORIAL.md) plus 15
chapters under `docs/tutorial/` (chapter 15, input and output, added in 0.5.0). It teaches protoST from the ground up for
Python / JavaScript developers and catalogues every departure from
Smalltalk-80 for Smalltalk programmers (Chapter 14). For 0.4.0 every example
that states a result is run against the build by
`tests/docs/run_doc_snippets.py`, and Chapter 14 was rewritten after the
Smalltalk-semantics audit.

**Goal:** one extensive, complete tutorial that teaches protoST to two
audiences at once.

- **For developers coming from Python or JavaScript** — teach Smalltalk from
  the ground up, with a constant mental bridge to concepts they already know:
  objects and message sends vs. methods/function calls; blocks vs.
  lambdas/closures/arrow functions; "there are no control-flow keywords —
  `ifTrue:`/`whileTrue:` are messages"; keyword messages vs. named arguments;
  prototypes and classes; the absence of a statement/expression split; etc.
  Every new idea is introduced against its Python/JS analogue.
- **For traditional Smalltalk programmers** — show clearly where protoST
  *departs* from standard Smalltalk: the actor model and futures, cooperative
  yield, the non-standard object-model features (multiple inheritance, class
  aggregates, mixins — Track 3), the module/venv system, and every documented
  deviation in `docs/LANGUAGE.md` §"Known deviations". A Smalltalker should be
  able to read one section and know exactly what is and is not the dialect
  they know.

As extensive and complete as possible — progressive, from first message send
through classes, blocks, exceptions, collections, actors, and digital-twin
patterns. Built on `docs/LANGUAGE.md` (the language reference, Track 6).

**Why it matters:** protoST's natural audiences are exactly JS/Python
developers and Smalltalkers; a tutorial that speaks to both directly is the
single biggest lever on adoption.

**Dependencies:** the language reference (Track 6, slice 1, done); grows as
Tracks 3–5 land.
**Size:** large.

### Track 9 — A comprehensive example set — ✅ done

**Status:** complete. The track added 40 complete, idiomatic, runnable protoST
programs under `examples/`, grouped by theme (`basics/`, `blocks/`, `collections/`,
`exceptions/`, `nonlocal/`, `actors/`, `stdlib/`, `modules/`, `programs/`) and
indexed by `examples/README.md`. They span focused single-feature
illustrations through genuine end-to-end programs — a recursive-descent
calculator, an RPN interpreter, a Monte-Carlo pi estimate, a JSON data
transform and two digital-twin simulations. Every example carries an
`"EXPECT: …"` directive and is registered as a CTest smoke case via
`run_conformance.sh` (`ctest -R '^examples/'`; 40/40 green when the track
closed; 42 examples, all printing their expected value, on 2026-09-29).

**Goal:** an extensive set of complete, idiomatic, runnable protoST programs,
covering every feature: the object model, blocks and closures, collections,
exceptions, actors and futures, modules, and digital-twin patterns.

- Examples may live embedded in the Track 8 tutorial *and* as standalone files
  under `examples/` — ideally both: the tutorial references runnable examples.
- Every example is executable and verified; the example set doubles as a
  smoke layer for the Track 6 conformance suite.
- Range from one-liners illustrating a single selector to full small programs
  (a digital-twin simulation, a worked actor pipeline, a parser, …).

**Why it matters:** runnable examples are the most trustworthy documentation
and the fastest way for a newcomer to get productive.

**Dependencies:** the language; grows with every feature.
**Size:** open-ended — one example is one contribution.

### Track 10 — Installation packaging — ✅ done

**Status:** complete. `protoST/CMakeLists.txt` carries `install()` rules and a
CPack configuration; `cpack -G DEB` and `cpack -G TGZ` are verified on Linux.

**Goal:** native installers so protoST can be installed without a source
build — a Debian/Ubuntu `.deb`, an RPM and a `.tar.gz` on Linux, a drag-and-drop
`.dmg` on macOS, and an NSIS installer (plus a plain `.zip`) on Windows, all
driven by CPack — and a packaged binary that resolves the standard library out
of the box.

- `install(TARGETS protost …)` places the binary under `<prefix>/bin`; the
  stdlib `.st` modules ship under `<prefix>/share/protoST/lib`, and the T4-a
  discovery in `src/runtime/STRuntime.cpp` probes an install-relative
  `<exe>/../share/protoST/lib`, so an installed `bin/protost` resolves
  `Import from: 'stream'` with no `PROTOST_LIB` set. `LICENSE` and the `docs/`
  tree are installed too.
- The Debian package declares a dependency on protoCore
  (`protocore (>= <floor>), protocore (<< <next major>)`; for 0.17.5
  `protocore (>= 3.6.2), protocore (<< 4)`) and the RPM a matching
  `Requires: protoCore` range — protoST links `libprotoCore.so.5`, so the
  package metadata must declare it (the DEB range is not an ABI check; see
  [`INSTALLATION.md`](INSTALLATION.md)). Install RPATH (`$ORIGIN/../lib`,
  `@executable_path/../lib`) lets the installed binary find `libprotoCore`
  without `LD_LIBRARY_PATH` / `DYLD_LIBRARY_PATH`.

**Why it matters:** a one-command install (`apt`/`dpkg`, the `.dmg`, the
Windows installer) removes the build-from-source barrier and is a prerequisite
for protoST being *usable* rather than only *buildable*.

**Dependencies:** a working build (Tracks 1–4) and protoCore's own packaging.
**Size:** small.

### Track 11 — Performance benchmarks — ✅ done

**Status:** complete. `benchmarks/` carries a benchmark suite with two
families and a harness; `benchmarks/reports/2026-05-21-baseline.md` is the
first dated report, and `README.md` has a Performance section with the
headline numbers.

**Goal:** a reproducible benchmark suite that measures protoST both *against
the other runtimes* and *on its own distinctive ground* — the actor model.

- **Comparable workloads** — the protoPython core benchmark suite translated
  to idiomatic protoST (`benchmarks/comparable/*.st`): integer-sum loop,
  recursive `fib(25)`, list append, string concatenation, attribute lookup,
  range iteration, exception latency. Each `.st` file runs the *same
  algorithm with the same N* as its protoPython `.py` twin, so the harness
  can place protoST, CPython and (when a built `protopy` is present)
  protoPython side by side.
- **Actor-model benchmarks** — protoST-specific workloads
  (`benchmarks/actors/*.st`) that protoPython has no counterpart for:
  *parallel speedup* (N CPU-bound actors, full pool vs `PROTOST_WORKERS=1`),
  *cooperative-yield scaling* (a thousand actors each parked on a nested
  `wait`, hosted on K=2 worker threads — the thing thread-per-actor blocking
  cannot do) and *mailbox message throughput*.
- **The harness** — `benchmarks/run_benchmarks.py` (with a thin
  `benchmarks/run.sh` wrapper) runs every benchmark with `--warmup N`
  warm-up runs (default 2) and `--runs N` timed runs (default 5), reports the median wall-clock and a
  geometric mean, and emits a dated markdown report under
  `benchmarks/reports/`.

**Why it matters:** honest, repeatable numbers tell contributors where the
runtime stands and where the optimisation work is. The actor benchmarks turn
protoST's defining feature into a measurable result rather than a claim.

**Dependencies:** a working build (Tracks 1–4) and the actor model (Phase F).
**Size:** small; the suite grows one workload at a time.

### Release 0.4.0 — the Smalltalk you know, verified — ✅ done

**Status:** released as `v0.4.0` and `v0.4.1` (see
[`CHANGELOG.md`](../CHANGELOG.md), "0.4.0"). An adversarial audit of about 400
probe programs written the way a Pharo programmer writes drove every change,
and each fix of a wrong result, crash or hang carries a regression test
(854 → 1041 `ctest` cases).

- **Silent wrong results fixed:** instance variables confused with captured
  file-level variables, block parameters aliasing outer variables, a method
  without a final period swallowing the next line, Fraction operations routed
  to integer primitives, and others listed in the CHANGELOG.
- **Hangs and crashes fixed:** `Future whenAny:` with every future rejected, a
  negative integer attribute aborting the interpreter; a heap ceiling replaces
  unbounded growth; Ctrl-C interrupts cleanly; a cycle of actors waiting on
  each other signals a "deadlock" Error.
- **Smalltalk semantics:** `new` sends `initialize`, `Character`, exact
  `Fraction` division with floored `//` and `\`, resumable `ZeroDivide`,
  specific error classes, `doesNotUnderstand:` overrides, class variables from
  either side and class-instance variables, `Transcript`, `printOn:`-based
  printing, errors that keep their class across `wait`, and uncaught errors
  that print a trace.
- **Protocol:** the collection, string, stream, number, exception, reflection
  and system messages a Pharo programmer reaches for.
- **Honesty:** self-verifying benchmarks; interop claims narrowed to what a
  two-runtime process shows ([`INTEROP.md`](INTEROP.md) §0); the deviations
  catalogued in tutorial chapter 14.

Still open after 0.4.0: the bug S3 in [`STATUS.md`](STATUS.md) (closed in
0.10.0), `thisContext` (D17), and the packaging re-verification in
[`INSTALLATION.md`](INSTALLATION.md).

---

## Phase 2 — From a complete language to a serious actor runtime

Tracks 1–11 make protoST a **complete, usable language**. They do not yet make
it a **production actor runtime**. That step needs fair scheduling,
supervision, backpressure, non-blocking I/O and observability. This phase is
that work.

**Positioning.** protoST's asset is **message passing without copies and
without data races on a shared heap**: messages are immutable values, so an
actor can hand one to another actor on another thread without copying it or
locking it, in one process, with other protoCore runtimes alongside. protoST
does not aim at distributed, telecom-grade fault tolerance. Its lane is the
one where that asset matters most: **single-machine, agent-based /
digital-twin simulation**, with the world state shared as immutable values.
Phase 2 is scoped to that lane.

**The architecture principle.** The protoST runtime is a **microkernel of
mechanism and hooks**; the actor *platform* features — supervision trees,
observability UIs, persistence, distribution — are **modules** over those
hooks. Policy is not baked into the runtime. This mirrors protoCore's
relationship to its languages: `link`/`monitor` are runtime primitives, while
a supervisor is a *library* over them. The phase is therefore in
two parts: **core-runtime tracks** (mechanism that cannot be a module) and
**the module layer** (everything that can).

### The core runtime

#### Track 12 — Fair scheduling: reduction-counted preemption

**Goal:** no actor can starve the others — a CPU-bound handler must not hog a
worker thread.

Scheduling is cooperative-only today: a handler that never `wait`s holds its
worker until it completes. The fix needs **no OS preemption**: the interpreter
counts *reductions* (units of work) and yields the actor at a reduction
boundary. The engine counts work units per turn (loop back-edges, sends, calls); when the
budget is spent it forces a yield — snapshotting the frames and rescheduling
the actor, exactly what a `Future wait` already does. The machinery largely
exists: the engine already polls a GC safepoint in its dispatch loop, and the
cooperative yield already snapshots and resumes frames. Residual: a
long-running *native primitive* has no yield points — that is Track 15's
dirty pool.

**Why it matters:** fairness is table stakes; without it protoST is not a
serious actor runtime.
**Dependencies:** the engine (done), cooperative yield (done).
**Size:** medium — mostly wiring parts that already exist.

#### Track 13 — Bounded mailboxes and backpressure

**Goal:** a fast producer must not grow a slow consumer's mailbox without
bound; resource saturation must degrade gracefully, not crash.

Mailboxes are unbounded lock-free queues (`ProtoMPSCQueue`) today — a fast
producer against a slow consumer is unbounded memory growth, stopped only by
the heap ceiling added in 0.4.0. Add a bounded mailbox with a policy (block the
sender / reject / drop-oldest). Then the key unification: **memory pressure is
backpressure on another resource.** protoCore already exposes a soft heap
watermark; wire it so that crossing the watermark makes the runtime **refuse
new actor spawns and new external messages** ("system overloaded") while
admitted actors run on and the GC catches up. The hard-limit out-of-memory
callback is the application's domain-shedding hook; the controlled `abort()`
retreats to genuine last resort. "Graceful degradation", decomposed by
resource, is mostly this track (memory, mailbox) plus Track 12 (CPU) plus
Track 14 (faults) — it is not a separate subsystem.

**Why it matters:** unbounded mailboxes are a known footgun; a serious runtime
degrades under load, it does not fall over.
**Dependencies:** the scheduler; protoCore's heap watermarks (done).
**Size:** low–medium.

#### Track 14 — Actor lifecycle and failure primitives

**Goal:** the runtime-level primitives on which supervision is built.

An unhandled exception already rejects the message's `Future` and the actor
lives on — that *is* failure detection — but there is no `link`/`monitor` and
no restart. Add the primitives: `link` / `monitor` (an actor is notified when
another terminates), exit signals, graceful stop, and restart-with-clean-state.
These are *runtime primitives*; supervision *trees and strategies* are a
module on top (see the module layer below).

**Why it matters:** for digital twins an unsupervised actor model is not
credible — the twin of a physical device must be resilient.
**Dependencies:** the actor model (done).
**Size:** medium.

#### Track 15 — Non-blocking I/O: the reactor and the dirty pool

**Goal:** an actor that performs I/O must never block a worker thread.

**Status:** not started. 0.9.0 adds `Future` deadlines on a timer thread, which
bound a wait but do not make a blocking call yield. 0.5.0 ships blocking I/O as an interim design: a
blocking call leaves the GC quorum, and when a worker blocks the pool starts
another one if fewer than the configured number would remain free (at most
256 threads, kept until the program ends). That keeps programs with one actor
per connection correct, at the cost of a thread per blocked actor: the
oversizing described below, limited to the workers that are blocked.

A worker blocked in a syscall cannot run other actors; N blocked workers freeze
the scheduler. Oversizing the main pool is **not** the answer — it
oversubscribes the CPUs and destroys CPU-bound throughput. Two mechanisms:

- **An I/O reactor** over `epoll` / `io_uring` (Linux), `kqueue` / IOCP
  elsewhere. protoST's I/O primitives — file, socket, timer, `sleep:` — become
  asynchronous: they submit the operation to the reactor and **yield the
  actor**, returning a `Future` the reactor resolves on completion. "Blocking
  I/O" in actor code becomes a yield, reusing the cooperative-yield machinery.
  The main worker pool stays at `#CPUs` and never blocks. (Today's default
  pool is one worker per hardware thread, capped at 8, plus the replacement
  workers described above.)
- **A dirty pool** for the genuinely-unavoidable blocking (legacy C libraries,
  blocking DNS): a separate, large, elastic pool of mostly-parked threads. The
  runtime moves the blocking call there and yields the actor. The two pools are
  sized by *different* rules on purpose — the main pool = `#CPUs` (no
  oversubscription), the dirty pool large (a parked thread is nearly free).

The unifying idea: every kind of blocking — an internal `wait`, I/O, a dirty
call — becomes the same cooperative yield/resume; only the *completer* of the
`Future` differs (a peer actor / the reactor / a dirty-pool thread). The worker
is never what blocks.

**Why it matters:** without it every actor that waits on the outside world holds
a thread, and every digital twin has such actors. The growing pool of 0.5.0
keeps them correct but bounds the number of simultaneous waits (256 threads)
and spends a thread on each.
**Dependencies:** cooperative yield (done).
**Size:** large.

#### Track 16 — Runtime hooks for the module layer

**Goal:** expose the minimal, well-chosen hooks that let the platform features
be *modules* rather than baked-in policy.

The runtime emits and exposes; the modules consume:

- **observability events** — actor lifecycle, mailbox metrics, scheduler
  stats, the dead-letter queue, a per-message trace callback;
- **object-graph serialization** — to and from bytes; a distribution module
  needs it, since the zero-copy advantage is intra-process and a process
  boundary necessarily serializes;
- **remote-proxy routing** — an actor reference marked "remote" whose sends are
  handed to a module instead of a local mailbox;
- **state-snapshot access** — read an actor's current (immutable) state, which
  a persistence module checkpoints without quiescing the actor.

**Why it matters:** this is what makes the microkernel architecture real — the
runtime stays a small mechanism, the platform is modules.
**Dependencies:** grows with Tracks 12–15.
**Size:** medium, incremental.

#### Track 17 — Performance

**Goal:** bring message throughput and single-thread speed to where a
soft-real-time simulation can rely on them.

protoST is a young runtime. When this track was written it measured about
7,700 round-trip messages/second and was about 20× slower than CPython
single-thread. The 2026-05-24 reports measure 50–70 K msg/s actor messaging
([`2026-05-24-actor-messaging.md`](../benchmarks/reports/2026-05-24-actor-messaging.md))
and a geomean of 2.83× CPython on the single-thread comparable suite
([`2026-05-24-perf-after-protocore-ndebug.md`](../benchmarks/reports/2026-05-24-perf-after-protocore-ndebug.md)).
The 2026-12-12 run (0.17.5 on protoCore 3.7.0,
[`2026-12-12-protocore-3.7.0.md`](../benchmarks/reports/2026-12-12-protocore-3.7.0.md))
measures a geomean of 2.56× CPython's time on that suite (a ratio above 1
means protoST is slower) and about 90,000 round-trip messages per second
(11.1 µs each).
The architecture has headroom — no GIL, lock-free mailbox and `Future`
paths. Continuous work: pool / inline the per-message envelope, elide the
`Future` for fire-and-forget sends, cheapen the scheduler, and over time the
interpreter (faster dispatch, eventually a JIT). This is a **continuous track**,
not a milestone, measured by the Track 11 benchmark suite.

**Why it matters:** a serious actor runtime must move messages cheaply.
**Dependencies:** continuous.
**Size:** open-ended.

### The actor-platform module layer

Built **over the Track 16 hooks**, not inside the runtime. Each is an
independent contribution.

- **Supervision trees and strategies** — over the Track 14 `link`/`monitor`
  primitives: supervisor actors, restart strategies (one-for-one, all-for-one),
  restart-intensity limits.
- **Observability interface** — over the Track 16 event hooks: metrics export
  (e.g. Prometheus), tracing, a live actor-system inspector. The runtime emits
  events; this module defines their presentation and wire format.
- **Persistence** — over state-snapshot access: event sourcing and/or periodic
  snapshotting so an actor survives a restart. The immutable, structural-sharing
  data model makes a snapshot cheap and consistent — it is the current
  immutable state pointer, grabbed without stopping the actor. (This dovetails
  with the digital-twin layer below.)
- **Distribution / clustering** — over remote-proxy routing, serialization and
  naming: multi-node actor systems. The unit of distribution is a whole protoST
  process; crossing a node boundary serializes (the zero-copy advantage is
  intra-process, and that is fine). Strategy: scale *up* first — one large
  machine, zero-copy — then scale *out*, coarse-grained.

### Settled design decisions (explicit non-goals)

So contributors do not re-propose them:

- **GC pause locality is not pursued.** protoCore uses one shared heap with a
  stop-the-world tracing GC (the STW phase is the root scan only; mark and
  sweep are concurrent). This is a *deliberate* choice, not a debt. Per-actor
  pause locality is bought with the developer's effort — a type system of
  reference capabilities, or manual ownership. protoST's product *is* ease of
  modelling and minimal developer burden; paying that price would undo it.
  The bar is soft real time, and keeping the STW root scan short is tuning
  within the existing design — not a project.
- **Hard-crash isolation is not offered.** Isolation in which any actor can
  crash without affecting the others requires isolated per-actor heaps, the
  exact thing protoST gave up to pass messages without copying them. It is the
  *dual* of the zero-copy decision and is architecturally unavailable inside
  one process. protoST's resilience story is three-layered instead: logical
  faults → supervision (Track 14 + the module); resource saturation →
  backpressure (Track 13); a hard fault → handled *out of process* by an
  external supervisor restarting the process, with the persistence module
  restoring state. The protoST *language* is memory-safe, so a hard fault is a
  protoCore bug, not a state a user program can reach.

## Beyond the language: the digital-twin layer

Once the language core is solid, the distinguishing work begins: the
**physical-interface modules**. These are modules — added to the system and
loaded through the venv — that read and actuate the real world (sensors,
actuators, fieldbus protocols, MQTT, …). protoST core stays paradigm-pure;
the twin is built *on top* by composing these modules with actor logic.
A persistence / actor-snapshot story belongs here too. This is deliberately
out of the language-core roadmap — it is the application layer the core
enables.

## Suggested ordering

The ordering below was the plan for Tracks 1–11; all eleven are now complete.
It is kept for reference. The ordering for the open work is the Phase 2
paragraph that follows.

```
        Track 1 (core: non-local return → exceptions)   ── highest priority
              │
              ├──────────────► Track 2 (collections)  ──► Track 4 (stdlib)
              │
              └──────────────► Track 3 (object model showcase)

  Track 5 (cross-language interop)   ── parallel, needs cross-project design
  Track 6 (defensible test suite)    ── starts now, runs continuously
  Track 7 (onboarding)               ── starts now, grows continuously
  Track 8 (dual-audience tutorial)   ── after the language reference (Track 6)
  Track 9 (comprehensive examples)   ── grows with every feature
  Track 10 (installation packaging)  ── needs a working build (Tracks 1–4)
  Track 11 (performance benchmarks)  ── needs the build + the actor model
```

The plan proposed a **1.0 milestone** of the language core (Track 1), the
collection hierarchy (Track 2), an essential standard library (Track 4), a
defensible test suite (Track 6) and onboarding (Tracks 7–9). Those tracks, and
the showcase tracks (3, 5), are complete; no 1.0 release has been tagged, and
the digital-twin layer remains open.

**Phase 2 (Tracks 12–17) is the open work.** Tracks 1–11 make protoST a usable
*language*; Phase 2 makes it a serious actor *runtime*. Within Phase 2 the
core-runtime ordering is: Track 12 (fair scheduling) and Track 15
(non-blocking I/O) first — without them the actor model is not viable under
real load — then Track 13 (backpressure) and Track 14 (lifecycle primitives),
with Track 16 (hooks) growing alongside and Track 17 (performance) continuous.
The module layer follows the hooks it depends on.

## Contributing

protoST is at an ideal stage for contributors interested in language runtimes,
compilers, concurrency, and object models. Pick a track, open an issue, follow
the spec → plan → implementation flow, and keep the suite green. Small,
self-contained slices (one collection class, one stdlib module, one tutorial)
are the easiest way in.

Improvements to this roadmap are welcome.
