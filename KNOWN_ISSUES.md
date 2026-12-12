# protoST — Known Issues

This file records the hard edges of the runtime that are **not** language
design choices, with their bounds, so you know when each one applies. It was
first written for the 0.1.0 release and is kept current.

For *language-level* gaps — features not yet implemented, intentional
departures from Smalltalk-80, and open bugs — see
[`docs/STATUS.md`](docs/STATUS.md).

---

## K1 — One `STRuntime` at a time per process (resolved for runtimes in sequence in 0.10.0)

**What.** A process may construct and destroy protoST runtimes one after
another (an embedder, the unit-test binary run whole). Two runtimes alive at
the same time remain unsupported: a foreign caller's `provider:st` import is
refused as ambiguous.

**Why it was open.** protoCore's UMD module cache is process-wide, keyed by
provider GUID and logical path, and never drops an entry. All runtimes shared
one provider GUID, so a runtime constructed after another was destroyed found
the dead runtime's module in the cache and ran methods whose bytecode had been
freed (heap-use-after-free under ASan; `method initialize expects -1 args` in
the F5 v2 unit cases; a `corrupted double-linked list` abort when the whole
unit binary ran in one process).

**Fix (0.10.0).** Each runtime registers a provider of its own, with its own
GUID, and names it in its resolution chain; its destructor retires the
provider, which then answers a GUID no cache entry is stored under and loads
nothing. The alias `st` belongs to one dispatcher per process, which serves
the sole live runtime and answers that runtime's GUID, so imports through it
are cached per runtime too (`src/modules/STModuleProvider.h`). Destroying a
runtime while another runtime still uses its modules remains a host lifetime
error (INTEROP.md §4.2). Tests: `K1: a runtime does not reach
the modules of a runtime destroyed before it` (heap-use-after-free under ASan
before the fix), `K1: provider:st serves the live runtime after another was
destroyed`; the whole unit binary passes in one process, also under ASan.

**Residual, in protoCore.** The cache entries of a destroyed runtime stay in
protoCore's cache (never reached again, but not freed), and its retired
provider stays in protoCore's ProviderRegistry, which has no removal. One small
provider per runtime constructed. A per-space eviction of the module cache, or
a removal API on the registry, would close it; that is protoCore's decision.

## K3 — No `%` string formatting (open)

**What.** There is no printf-style `%` formatting.

**Bounds.** Narrow. Pharo's `format:` is available (`'{1} of {2}' format:
#(3 10)`), as are `,`, `printString`, `printString:`, `printPaddedWith:to:`
and `String streamContents:`.

**Status.** Open; not planned.

## K4 — Two runtimes in one process can share objects but not call each other (partly fixed in protoCore 2.6.0)

**What.** A protoScala program in the same process can import a protoST module
and receives the very same object (no copy, and it survives collections in
both spaces). With protoCore 2.5.0 it could not read that object's attributes;
with protoCore 2.6.0 or later it can, but it still cannot send it messages,
and importing a protoScala module from protoST fails. See
[`docs/INTEROP.md`](docs/INTEROP.md) §0 for what is verified and how.

**Why.** Each runtime owns a `ProtoSpace`. Up to protoCore 2.5.0 a mutable
object's current state was resolved through the space of the context doing
the read, so an object read through the other runtime's context resolved in
the wrong table (observed: wrong values, not an error).

**Status.** The state half is fixed in protoCore 2.6.0 (released 2026-09-29):
the table of mutable states is process-global and every space's collector
marks it (protoCore `docs/GLOBAL_MUTABLE_TABLE.md`). protoScala reads a
protoST object's state and writes to it through its own context (protoScala
test `ProtoSTInterop.AForeignObjectsStateIsReadThroughTheCallersContext`).
protoST 0.5.0 requires protoCore 2.6.1 and 0.6.0 requires 2.11.0, so
both include it; the 0.4.0 package depended on protoCore 2.5.0, where the
defect remains. Still open: a foreign runtime cannot call a protoST method
(INTEROP §4.2), and a protoST cell another runtime keeps in its own
structures must stay reachable in protoST's space.

## K5 — Very large collections cost n log n cells on protoCore's AVL list (partly resolved in 0.6.2; not re-measured since protoCore 3.6.0)

**What.** Up to protoCore 3.5.x (an AVL list), protoCore built a large list with n log n cells, so a collection
of hundreds of thousands of elements needed far more heap than its elements.
Up to 0.6.1 protoST ran under a fixed heap limit of 10M cells (640 MB), and
a collection of about 500,000 elements or more ran out of memory (measured
on 0.4.0: `(1 to: 450000) asArray` succeeds, `(1 to: 500000) asArray` stops
with the out-of-memory message; 0.6.1 still stops at 500,000, 2026-10-12).

**Since 0.6.2** the default memory policy is protoCore's adaptive heap
controller (`STRuntime::configureHeap`, `src/runtime/STRuntime.cpp`), whose
budget is 75 % of physical memory or of the process memory limit (cgroup on
Linux, job object on Windows); a soft limit inside it, 128 MB at start,
triggers the collections and grows only while the program waits for the
collector. Measured on 2026-10-12 (DEV12, 62 GB of RAM): `(1 to: 500000) asArray`
succeeds in 1.7 s with a 0.74 GB peak, `(1 to: 1000000) asArray` in 4.3 s
with 1.7 GB. On the benchmark suite 0.6.2 is faster than 0.6.1 on every
workload but `attr_lookup` (unchanged), by up to 43 % on the actor
workloads, with a fifth to a half of the memory
(`benchmarks/reports/2026-10-12-adaptive-heap-default.md`; that includes the
K6 fix). Peak memory is no longer capped at 640 MB: the controller grows its
soft limit while that shortens the program's waits for the collector (an
allocating 3M-iteration loop peaked at 0.88-3.5 GB in three runs); set
`PROTOCORE_HEAP_LIMIT_CELLS` when a fixed footprint matters.

**Why the fixed limit was kept until 0.6.1, and why that changed.** Under
the controller `fib.st` ran about three times slower than under the fixed
limit (decision of 2026-10-04, protoCore
`docs/reports/2026-10-04-collector-adjustments.md`, A3). The cause was
protoST's, not the controller's (S24 in `docs/STATUS.md`): a recursion that
never loops reached no garbage-collection safepoint, so nothing it allocated
could be reclaimed and every cycle was futile. 0.6.1 made call entry a
safepoint (`benchmarks/reports/2026-10-11-fib-under-adaptive-controller.md`);
0.6.2 then made the controller the default.

**Choosing the policy.** In order of precedence:

| Environment | Policy |
|---|---|
| `PROTOCORE_ADAPTIVE_HEAP=1` | the controller; `PROTOCORE_HEAP_LIMIT_CELLS`, when set, is its budget |
| `PROTOCORE_HEAP_LIMIT_CELLS=<hard>` or `<soft>,<hard>` | a fixed limit of that many cells (64 bytes each); `0` means no limit |
| `PROTOCORE_ADAPTIVE_HEAP=0` | the fixed limit of 0.6.1 and earlier: 10M cells (640 MB), at most a quarter of physical memory |
| none of them | the controller, with its automatic budget (the default) |

A program whose live objects fill the budget or the limit stops with exit
status 3 and a message that names the limit in force and how to raise it.

**The limits count cells, not the process's memory.** protoCore never takes
more cells from the system than the limit allows, but the process also holds
memory that is not cells. Up to protoCore 2.14.5 the largest part, when the
heap was big, was the collector's mark work list: a `std::vector` that grew
by doubling and held the old buffer while it copied. Measured on 0.6.3 with
`PROTOCORE_ADAPTIVE_HEAP=0`: `(1 to: 500000) asArray` stopped at the 640 MB
cell limit with a peak RSS of 1.19 GB, the large allocations besides the
cell blocks being that vector's 32 to 512 MB buffers
(`benchmarks/reports/2026-10-12-pre-talk-063.md`, section 3). protoCore
2.14.6 bounds the work list (a fixed 8 MiB stack with overflow rescan): the
same program now peaks at 690 MB instead of 1,165 MB (1,192,800 kB, the
1.19 GB above) and reaches the
out-of-memory exit in 3.0 s instead of 5.9 s
(`benchmarks/reports/2026-10-12-protocore-2.14.6.md`, 5 runs each). The
remaining excess over the cells is the collector's marked list (8 bytes per
live cell) and the rest of the process; leave some margin above a cell
limit.

**Status.** The default no longer runs out of memory on collections of this
size, and the fixed limits above keep the old bound. The n log n figure was
measured on protoCore's AVL list (protoCore 3.5.x and earlier); since
protoCore 3.6.0 lists are RRB trees, and the bound has not been re-measured
on them.

## K8 — `BinaryFile`: what the end guard cannot see (open, by design)

Every `BinaryFile` routes `append:`, `writeAt:bytes:` and `truncateTo:`
through one `protoio::file::EndGuard` (protoIO 0.4.0). `append:` needs the end
of the file alone; `truncateTo:` needs the whole file alone, in-file writes
included; a `writeAt:bytes:` that extends the file needs the end shared only
with other writes. A call that conflicts with one in progress signals `Error`
naming its selector and does nothing. On one `BinaryFile` object, the bytes of
an `append:` therefore land at the offset it answers, and no write lands past
the end of a file a `truncateTo:` cut meanwhile. Since protoIO 0.4.0 the latter
holds too: before, a `writeAt:bytes:` judged inside the file before a
concurrent `truncateTo:` shrank it could extend the file unguarded. The guard
cannot detect:

- appenders or writers in **other processes**, or through **another
  `BinaryFile` object** opened on the same file (take `lock` around them);
- two writes over the same bytes, which are never ordered (the callers' own
  concern, as in any file API).

The lock is advisory and belongs to the open file, not the process. On
Windows the locked byte cannot be read or written through another descriptor:
lock a dedicated file. An unclosed `BinaryFile` keeps its descriptor and lock
until the program ends.

**Done in protoIO 0.4.0.** The guard moved from protoST into protoIO
(`file::EndGuard` and the guarded `appendData`, `writeAt` and `truncate`), so
every runtime can use it; protoST's own copy is gone.

## K9 — Timers: one thread per runtime, and exit can wait (open, by design)

The timer service is one ProtoThread per `STRuntime` (the design said one per
process; a process normally has one runtime, and a guest runtime in a host's
space has its own). A deadline is only a promise that the settle will be
queued: a worker must be free to run it. At exit, pending timers are dropped,
but a worker blocked in a nested `waitWithin:` (inside a block of an actor
method) is joined only when that wait ends, so `~STRuntime` can be delayed up
to that deadline. The timer thread itself never delays exit. If building or
queueing a due timer fails for lack of memory, the timer is retried every 10
ms and the failure is reported on stderr at most once per second; protoCore
has no allocation-failure hook, so those paths are verified by reading only.

A worker whose nested waits have reached the helping cap (16 buried turns,
`kMaxHelpingDepth` in `src/primitives/future_prims.cpp`) runs no further actor
turn, but it still runs queued timer settles, so that a deadline can end its
wait. A `thenDo:` or `catch:` callback such a settle runs may itself wait,
and that wait helps the same way, so timer callbacks that wait can nest past
the helping cap. That nesting is bounded by the engine nesting limit
(`kMaxNestedEngines`, 1000 levels in `src/runtime/ExecutionEngine.cpp`):
past it the callback fails with the catchable Error "stack depth exceeded
(nested block evaluation)", reported like any callback error; it never
overflows the native stack.

## K10 — What the 0.9.0 tests do not prove (open)

- **ThreadSanitizer: clean against protoCore 3.5.2, but a clean run is not
  proof.** Against a TSan build of protoCore 3.5.2 and protoIO 0.4.0 the
  label ran 580/580 on 2026-11-10 with no report, including the three
  programs below that used to report protoCore's race. History:
  `-DPROTOST_TSAN=ON` and
  the `tsan` label (580 tests: every unit case, the actor, Future, Atom,
  timer and `BinaryFile` programs, the concurrency and debugger CLI tests;
  `docs/INSTALLATION.md`) ran on 2026-11-10 against a TSan build of
  protoCore 3.5.0 and protoIO 0.4.0. Two local runs reported no race in
  protoST; the first CI run found one, in the debugger (two threads resuming
  from a DAP stop wrote one shared field), which is fixed. A clean run is
  evidence about the interleavings it happened to see, not proof. TSan
  reported no race in protoIO. It reported one in protoCore: `ProtoSpace::newThread` called from
  two threads at once reads and writes `ProtoSpace::mainContext` without
  synchronisation (`core/Thread.cpp:494` and `:506`, around
  `core/ProtoContext.cpp:198`), and an interleaving can leave `mainContext`
  on a worker's root context, which dangles once that worker exits. protoST
  starts workers from worker threads (`STRuntime::enterBlockingIO`), so
  programs that block several actors in I/O at once report it
  (`14-io/http_concurrent`, `14-io/net_pool_growth`,
  `15-binary/binfile_lock_actors`; two or three of them per run). protoCore
  3.5.2 fixes it; the CI job that runs the label builds 3.5.2 and gates.
  What stays open is what any TSan run leaves open: it sees only the
  interleavings that happened.
- **`InternalError` cannot be forced from a program.** protoIO raises it only
  for OpenSSL failures that are practically unreachable, and the runtime ships
  no test-only primitive. The mapping (`src/primitives/ProtoioErrors.h`) is
  tested from C++ instead: `tests/unit/test_protoio_errors.cpp` registers a
  primitive in its own runtime that raises a synthesized `protoio::Error` of
  each kind, and a Smalltalk handler checks the class (`InternalError` for
  `Internal`) and the `messageText`.
- **Tests that depend on the platform say so.** `binfile_lock_close.st`
  needs Linux's `/proc/locks` for its handshake; elsewhere it ends with a
  `SKIP:` line and CTest reports it as *Skipped* (`tests/conformance/README.md`,
  "Visible skips"). That the skip, and the test on macOS and Windows, behave as
  intended is confirmed only by those platforms' CI runs.
  `cli_binary_lock_protobase` and `cli_binary_interop` are skipped, visibly,
  without the Python 3 interpreter CMake finds (and its `msgpack` module, for
  the second); CI installs `msgpack`, so there they run.
- **`BinaryFile` and ProtoBase files.** The lock is verified against a Python
  peer that takes ProtoBase's `OwnerLock` the same way, and MessagePack,
  `struct`, CRC-32 and BLAKE2b bytes against CPython; no ProtoBase storage
  file has been read or written by protoST.

## K13 — A mailbox batch of more than 2^31 - 1 messages is refused, and lost (open, in protoCore)

An actor's turn takes its mailbox in batches (`ProtoMPSCQueue::takeAll`) and
walks each batch by index. protoCore indexes a list with an `int`
(`getAt`, `getSlice`), so `MailboxCursor::adopt` (`src/runtime/STRuntime.cpp`)
counts a batch through `listIndex` and refuses one of more than `INT_MAX`
messages with an `Error` before it touches the cursor. By then `takeAll` has
already removed those messages from the queue, and nothing in protoST can
reach the elements past `INT_MAX` to park them (`__pending__` is written with
`getSlice`, which is `int`-indexed too), so the batch is lost; the error
leaves the turn (a worker thread reports it on stderr). No protoST program can reach this: such a batch
holds more than 2^31 messages that no turn has consumed, over 128 GB of
message cells. It is recorded because the loss is silent to the senders
(their Futures never settle). A fix needs protoCore to index a list beyond an
`int`, or a `takeAll` that hands over at most a given count.

---

## Resolved

### K11 — protoCore had no structural list split (resolved in protoCore 3.5.1)

Through protoCore 3.5.0, `ProtoList::getSlice` and `splitFirst` rebuilt the
list by appending, so taking the tail of a large list cost O(size).
protoCore 3.5.1 sliced, split and concatenated by persistent-AVL join/split
in O(log n), and protoST 0.9.0 was released against 3.5.2. Since protoCore
3.6.0 `ProtoList` is an RRB tree (protoCore CHANGELOG, 3.6.0), with slicing,
splitting and concatenation still O(log n); protoST's floor (3.6.1) includes
it, so no supported build has the old cost.

### K20 — An unhandled error caught after its runtime was destroyed crashed the process (resolved in 0.10.0)

An unhandled protoST error leaves `STRuntime::runTopLevel` as a C++ exception,
a `proto::ProtoException` carrying the exception object. protoCore pins that
value in a root set of its space while the exception exists
(`ProtoException::Pin`, protoCore `core/ProtoException.cpp`), and its contract
is that the exception must not outlive the space. A runtime made with
`STRuntime()` owns its space and destroys it with itself, so the most
ordinary embedder code broke the contract:

```cpp
try { protoST::STRuntime rt; rt.runTopLevel(module); }
catch (const std::exception& e) { /* ... */ }
```

The runtime, and its space, were destroyed while the exception unwound, and
the exception's destructor then ran `ProtoRootSet::remove` on freed memory:
the process died with SIGSEGV (exit 139 on 4b47115, and since protoCore
3.0.0). The `protost` binary was not affected, because it reports the error
while the runtime is alive; the unit-test harness was, when a test let an
error escape (found while fixing K14).

Fix: at the **embedder boundary** of a runtime that owns its space -- a
public entry point (`runTopLevel`, `loadModuleFromFile`, `importModuleFile`,
`loadModule`) called on protoST's own context with no protoST code running on
the thread -- the ProtoException is replaced by a self-contained
`protoST::STUncaughtError` (`include/protoST/STUncaughtError.h`), a
`std::runtime_error` that holds plain strings only: `what()` is the
description (`AppError: too much`), `report()` the text the binary prints
(with the active methods), `trace()`, and `classNames()` / `isKindOf()` for the
exception's class and its ancestors, mixins included, so `isKindOf("M")`
answers what `on: M do:` would have. The description is read while the space is alive,
and the new exception is thrown after the catch clause has ended, so the
ProtoException and its pin are released first. Everywhere else the
ProtoException leaves unchanged, so protoCore's unified exceptions keep
working: a call nested in running protoST code (an import from a primitive),
a call from another runtime's frame (K18's foreign contexts), and a runtime
in a host's space (`STRuntime(proto::ProtoSpace&)`), whose space the host
destroys after it. The `protost` binary, the REPL and the debug adapter print
`report()`, which is the same text as before.

Tests: `tests/unit/test_k20_embedder_boundary.cpp` (the pattern above with
`std::exception`, with `STUncaughtError` and its class chain, a protoCore
error, a module load, a mixin in the class chain, and a host-space runtime
that keeps the ProtoException). The `std::exception` case, built against
4b47115, dies with SIGSEGV. A module error imported by a caller in a space
protoST does not own reaches it as `STUncaughtError` too: that import runs on
protoST's root context, an embedder boundary
(`tests/unit/test_cross_runtime_provider.cpp`); a caller in protoST's space,
or a guest runtime's host, still gets the ProtoException. `test_unified_exceptions.cpp` now runs its runtime in a host space,
the setting the unified-exception contract it checks is about.

### K16 — The smallest subnormal Float could not be written as a literal (resolved in 0.10.0)

`5e-324`, the smallest positive `Float`, was the compile error *float literal
out of range*, and so was every literal whose value is subnormal (below
`2.2250738585072014e-308`) or underflows to zero (`1e-400`). The lexer read
float literals with `std::stod`, which throws `std::out_of_range` whenever
`strtod` reports `ERANGE`, and `strtod` reports it for a subnormal result as
well as for an underflow, although the value it answers is the correctly
rounded one. `printString` of such a `Float` (`5.0e-324`) therefore did not
read back, and protoBaseST had to build that value from its bits
(`tests/unit/notation_float_hex.st`).

Fix: `Lexer::lexNumber` and `String >> asNumber` read the digits with
`parseDecimalDouble` (`src/runtime/DecimalDouble.h`, `std::from_chars`:
correctly rounded and independent of the C locale's decimal separator), and
the lexer refuses only an infinite result (overflow); a subnormal is kept and
an underflow is `0.0` or `-0.0`, the rounding of IEEE 754, Pharo and Python
(STATUS D51, LANGUAGE.md §2.5). Tests: `tests/conformance/02-lexical/float-literal-full-range.st` (18 edge
literals by bit pattern: subnormals, the halfway points around `5e-324`, the
normal/subnormal boundary, the largest `Float`, ties to even),
`float-literal-round-trip.st` (`printString` of edge values read back as a
literal and by `asNumber`, bit for bit) and
`float-literal-overflow-is-error.st`; the first two fail on 0.9.0.

### K14 — One selector on both sides of a class: the later definition won (resolved in 0.10.0)

D5 isolated class-side methods from instances, but both sides were installed
in **one attribute slot of the class object** (0.9.0): `prim_Object_installMethod`
(`src/primitives/object_prims.cpp`, the `setAttribute` at line 248) and
`prim_Object_installClassMethod` (lines 262-279, `setAttribute` at 278)
wrote the same selector key, so a selector defined on both sides kept only
the later method. The SEND filter for class-side methods
(`src/runtime/ExecutionEngine.cpp`, lines 1758-1768) then set the method to
`nullptr` for an instance receiver, which answered `doesNotUnderstand` instead
of continuing the lookup at the next parent. Three cases (0.9.0):

| Definitions | `X new sel` | `X sel` |
|-------------|-------------|---------|
| `Foo >> x`, then `Foo class >> x` | `doesNotUnderstand` | the class-side method |
| `Bar class >> x`, then `Bar >> x` | the instance method | the instance method: the class-side one is **lost silently** |
| `Baz >> y`; `Qux` (a subclass of `Baz`) `class >> y` | `doesNotUnderstand`: the inherited instance `y` is hidden | the class-side method |

The second case was a silent failure; the third hid a method defined on
another object.

Fix (STATUS D52, which supersedes the instance-side half of D5): every class
has a **metaclass**, a separate object that holds the class-side methods, and
a send to a class looks the selector up on the metaclass chain only:
`Foo class` -> `Super class` -> ... -> `Object class` -> `Class` ->
`Behavior` -> `Object`, as in Pharo (without `ClassDescription`). The class
object answers `__metaclass__`; `methodHolder` (`src/runtime/Bootstrap.h`)
gives the object a send starts from (the metaclass for a class, the receiver
for anything else), and every send path -- SEND, `super`, the call-form
send, `perform:` and the kernel's dynamic sends, a foreign send
(`__st_send__`), an actor's message, `doesNotUnderstand:`, `respondsTo:` --
does one ordinary protoCore lookup from it, with the selector as key.
`Foo >> x` and `Foo class >> x` are therefore two attributes of two objects,
and neither can hide the other. The class protocol (`new`, `basicNew`,
`subclass:...`, `name`, `selectors`, `canUnderstand:`, `superclass`, the
reflection methods of `reflection.st`) lives on `Behavior`; the built-in
constructors (`Array new:`, `with:` ... `withAll:`, `OrderedCollection`,
`Set`, `Bag`, `Dictionary`, `Future new`, `Float pi`, the `ByteArray`
constructors, ...) are bound on each class's metaclass only. A class object
is not an instance of itself: `Foo greet`, `Array at: 1`, `#(1 2) new: 3` and
`Set new new` are `doesNotUnderstand`, `Foo = Foo` is identity even when the
instances define `=`, and a class object can be a key of a `Set` whatever its
instances' `hash` does.

A first fix (commit `aae8b00`, never released) stored a class-side method
under a prefixed key (`"__class_side__ " , selector`) on the class object and
looked it up before the selector for a class receiver. It fixed the three
cases above but kept the D5 leak (a class still answered its own instance
methods) and needed a second binding of every built-in constructor and a
second lookup per send to a class; review rejected it as conceptual debt, and
D52 replaced it.

Tests: `tests/conformance/04-object-model/class-and-instance-method-same-selector.st`
(the former `XFAIL`, now passing) and, new,
`class-and-instance-method-redefinition.st`, `class-side-super-send.st`,
`class-side-inheritance.st`, `class-side-reflection-same-selector.st` and
`class-side-does-not-understand.st` and `kernel-class-protocol-not-hidden.st`
in the same directory. Each of them except the last fails on the 0.9.0 engine
(the last guards the kernel against the new lookup order).

### K18 — A send from another runtime's frame context ran on that context (resolved in 0.10.0)

`__st_send__` (src/modules/STForeignSend.cpp) chose the context a message runs
on as follows: the caller's context when it belongs to protoST's space, else
protoST's current context on the thread (also only when it is in protoST's
space), else the root context. A runtime that shares protoST's space (one
space per process) and gives each interpreted frame a `ProtoContext` of its
own, chained to its caller, therefore had its frame context used by protoST's
engine as if it were protoST's. Two effects, reproduced by
`tests/unit/test_foreign_frame_context.cpp` (a frame with four locals sends
into protoST, which nests `collect:` 300 deep):

- The engine grew the frame's `automaticLocals` to its own geometry (4,096
  slots and up) with `resizeAutomaticLocals`. That can reallocate the array
  under a runtime that keeps a pointer to its locals. In the test protoCore grew
  it in place on the context slot stack, so the address did not change, but
  nothing guarantees that.
- Transient pins went into the scratch slots counting down from 255, and with
  the K15 chain the reserved slots 0 and 1, which are the indices of the
  frame's own locals. In the test, the frame's locals no longer held their
  values after the send (the check failed before the fix). A shallow send
  takes a few pins near slot 255 and touched only a frame with that many
  locals. Before K15's fix the region reached slot 0 at the 256th pin, so this
  is not a regression of K15.

Module imports had the same defect. A UMD import from a frame context in
protoST's own space (`STModuleProvider::tryLoad`), or from a host frame with
protoST a guest in the host's space (`loadForForeignCaller`, shared space), ran
the module's top level on the frame context: in
`tests/unit/test_k18_module_entry.cpp` (from the K15 re-review) the frame's
four sentinel locals were overwritten and its `automaticLocalsCount` grew from
4 to 65536. The first version of this fix covered `__st_send__` only and said
module loads ran on the root context; they did not.

Fix: `EntryContext` (src/runtime/ExecutionEngine.h). A context that is not
protoST's own is never run on: the work runs on a child context of it, with the
thread's frame cursor and pin cursor started afresh for that child and restored
when the entry ends, and the result is anchored as the child's return value.
protoST's own contexts are its root context, the context of one of its engines
live on this thread, and a child an enclosing EntryContext opened. The guard
sits at every entry that runs protoST code on a context its caller supplies:
`__st_send__`, `STRuntime::runTopLevel(m, ctx)`, `loadModuleFromFile` and
`importModuleFile` (`loadModule` and both STModuleProvider paths go through
`importModuleFile`). Of the other public functions that take a context,
`materialize` and the registry calls allocate on it but run no protoST code,
and the scheduler entries that do run it (`drainOne`, `runOneTask`,
`workerLoop`) are reached only from protoST itself: a worker thread protoST
started (`st_worker_main`, on that thread's root context) and the Future wait
primitive (on its engine context). A UMD import from a context in protoST's own space that is not
protoST's now goes through the foreign-caller path, like a guest's.

### K19 — A control-flow unwind could leave `__st_send__` through the caller's frames (resolved in 0.10.0)

`__st_send__` from a caller in protoST's own space skipped the runtime boundary
the other callers cross: it called `sendMessage` directly, so a non-local
return, `retry`, `resume:`, `pass` or a Future yield whose target was a protoST
frame above the caller unwound through the caller's frames (another runtime's
code, which cannot interpret it), and an outer protoST handler could take an
Error past them. Since protoST's own dispatch never goes through
`__st_send__`, every caller is another runtime's code: the shortcut is gone and
every send crosses the boundary (outer handlers hidden, an Error nothing
inside handles leaves as an exception, a control-flow unwind is reported as an
error). Test: `tests/unit/test_foreign_frame_context.cpp`, "a non-local return
cannot leave a __st_send__ through the caller's frames" (before the fix the
method answered 42 through the foreign function's frames). An import from such
a caller has the same rule (K18 above).

### K15 — Deep nesting crashed the runtime: transient pins past 256 rooted nothing (resolved in 0.10.0)

Repeatedly walking values nested 400-509 deep (protoBaseST's codec,
`PBCodec canonical:`) crashed intermittently with SIGSEGV in
`ProtoList::appendLast` or "stack smashing detected", more or less often as
the allocation pattern changed. The cause was in protoST, not protoCore:
`TransientPin` (src/runtime/TransientPin.h) stored pins only in a fixed
256-slot scratch region of the engine context's `automaticLocals`, and the
257th live pin hit `assert(false)` and, with `NDEBUG`, returned without
pinning. Every `collect:` level keeps its result list pinned while its block
runs the next level, so past about 256 levels the lists lived only in C++
locals. The engine's call-entry safepoint handed the context's young chain to
the collector, a cycle freed those lists, and `appendLast` read a recycled
cell; a recycled cell whose `size` field exceeded 5 overflowed appendLast's
`buf[MAX_INLINE + 1]`, which is the stack-smashing report. Plain method
recursion pins nothing, which is why it never crashed, and a bigger native
stack could not help.

A pin that finds the region full now goes on a per-context overflow chain
(one ProtoList cell `[object, previous head]` per pin, its head in reserved
scratch slot 0, the pinned object staged in slot 1 while the cell is
allocated). Releasing restores the previous head without allocating, and
`TransientPin::reset` rebuilds the cells above the pin in one pass. The chain
code is out of line (src/runtime/TransientPin.cpp), so a pin in the region
costs what it did. A chain pin released out of LIFO order would un-root the
pins above it, so it aborts the process with a message in every build. Tests:
`tests/unit/test_transient_pin.cpp` (1000 live pins all reachable from the
traced slots; on 0.9.0 744 of them were not) and
`tests/conformance/09-collections/collect-deep-nesting-gc.st` (0.9.0 crashed
10 runs out of 10).

### K17 — `JSON parse:` crashed on any `\uXXXX` escape (resolved in 0.10.0)

`lib/json.st` read the four hex digits of a `\uXXXX` escape with a helper
whose range tests were written `(code >= 48) and: [ code <= 57 ] ifTrue: [...]`.
Smalltalk parses that as the keyword message `and:ifTrue:`, which `Boolean`
does not understand, so every `\u` escape in parsed text raised
`doesNotUnderstand`. The writer had a twin: escaping a control character
other than `\n \t \r \b \f` (for example U+0001) concatenated a `Character`
with a `String` and failed the same way, so no string with such a character
could be written.

Both are fixed. The parser follows RFC 8259 section 7: any case of hex digit,
BMP code points directly, and a high surrogate (D800-DBFF) followed by a
`\u` low surrogate (DC00-DFFF) combined into one code point (`\ud83d\ude00`
is U+1F600, one character). A protoST `String` holds code points, not UTF-16
units, so it cannot hold a lone surrogate; a lone high or low surrogate, a high
surrogate not followed by a low one, an invalid hex digit and a truncated
escape all signal the library's parse error (`JSON parse error at position
N: ...`) rather than storing an invalid string. Tests:
`tests/conformance/13-stdlib/json-*unicode*` and `json-*surrogate*`
(round trip of control and non-BMP characters included).

### K12 — A NUL in a string for the OS was refused by protoST only (resolved in protoIO 0.4.0)

The operating system reads a path, an argv element, a shell command line, an
environment name or value and a host name only up to its first NUL, and a
protoST `String` may contain one. Since 0.9.0 protoST refuses such a string
before it reaches the OS, as CPython does with `ValueError`: every primitive
that hands one to protoIO (files, directories, `BinaryFile`, `OSProcess`,
`Smalltalk getenv:`/`setenv:to:`/`changeDirectory:`, sockets, TLS host
names, `Import from:`) signals `Error` "... must not contain NUL"
(`src/primitives/ArgSupport.h`, `osStringArg`). protoIO did not check, so
another runtime calling it with such a string had the name cut at the NUL.
protoIO 0.4.0, which protoST 0.9.0 requires, refuses it too
(`InvalidArgument`, before any system call), for every runtime; protoST keeps
its own check, which names the selector.

### K7 — Diagnostic text could be cut at a NUL (resolved in 0.9.0)

A `String` holds NUL characters everywhere data travels, and many error texts
embed user data (a selector, a key, the offending part of an argument). The
places that reported a problem by throwing `std::runtime_error` (about 320 in
`src/`) handed the text to Smalltalk through `what()`, a `const char*`, so a
NUL inside the user text shortened the **message** (never data): `ByteArray
fromHex: '0', NUL, 'zz'` reported `ByteArray fromHex: '0`, in `messageText`
and in the uncaught-error report alike.

Since 0.9.0 protoST throws `NativeError` (`src/runtime/NativeError.h`), a
`std::runtime_error` that keeps the full `std::string`; `ClassedErrorSignal`
derives from it. Every site that turns a C++ exception into a Smalltalk error
reads the text through `nativeErrorText` (the native-exception bridge, an
actor message's rejection, the uncaught-error report, the debugger's and the
DAP server's evaluation errors) and builds the Smalltalk string with the
length-aware `makeString`. Every printer of text that can hold user data
writes it with `writeWholeLine` (or `fwrite`), not `%s`, `fputs` or `puts`:
the uncaught error, an unhandled `Warning` (or other resumable exception)
with its `messageText`, the warning for an actor error nobody observed,
parse and compile errors, printed values, the REPL's `:load` and "unknown
command" messages, `halt` without a debugger, `--dump-ast` and `--disasm`
listings (which quote string literals), and `venv info`. The debugger and the
DAP server write `std::string`s to streams and JSON, which keep every byte.
Tests: `12-builtins/native_error_nul_message`,
`12-builtins/native_error_nul_uncaught` (both failed on the build before the
change: the text ended at the NUL), the last case of
`cli_actor_unobserved_error`, and `cli_diagnostics_nul` (the Warning, the
REPL's unknown command and a printed value; its Warning case fails on
main). One printer keeps `what()` on
purpose: the timer thread's report of a failed hand-over, which runs when
memory is short and must not copy, and whose text is never user data.

What remains is outside protoST's errors: a `protoio::Error` has only
`what()` (its text is protoIO's own, and protoST refuses a NUL in any string
it hands to protoIO, K12); protoCore's error factory takes a `const char*`,
so a message created there ends at a NUL; and a protoST `NativeError` that
leaves protoST into another runtime (a protoPython or protoJS program calling
a protoST module, `STForeignSend.cpp` and `STModuleProvider.cpp`, which
re-throw it unchanged) is read there through `what()`, so that runtime sees
its text cut at a NUL. Two protoCore facts, to be
raised there: `ProtoString::createSymbol(ctx, const std::string&)` calls
`c_str()` (`ProtoString.cpp`, around line 1307), so a NUL-bearing
`std::string` is truncated silently (protoST uses `ProtoString::intern`, which
is length-aware, for `asSymbol`); and `fromStdString` truncates the same way.

### K6 — Collection pauses grew with the number of threads (resolved in 0.6.2)

Every protoST thread that had run code kept its frames in a
`ProtoContext::automaticLocals` array pre-sized to 1,048,576 slots (8 MB),
and protoCore's stop-the-world root scan visits every slot of every thread's
array, used or not: 4 ms per pause with one thread, 25-31 ms with the twelve
workers of `parallel_speedup`. Under the fixed limit of 0.6.1 the short
benchmarks rarely collected, so the cost stayed hidden; under the adaptive
controller it made `parallel_speedup` with the full pool 14 % slower than on
0.6.1. Since 0.6.2 the array starts at 4,096 slots and doubles when a frame
region needs more, up to the same maximum (`ensureEngineSlots`,
`src/runtime/TransientPin.h`); the longest pause measured on the benchmark
suite is 0.27 ms, and the full pool runs 27 % faster than on 0.6.1
(`benchmarks/reports/2026-10-12-adaptive-heap-default.md`). Test:
`EngineSlots` (`tests/unit/test_heap_policy.cpp`).

### K2 — Very large strings / ropes (resolved)

At 0.1.0, a very large protoCore rope (`ProtoString`) — on the order of ~1M
nodes, typically built by a long chain of `,` concatenations — could trigger a
garbage-collector segfault or a "Non-tuple object in tuple node slot" error,
and protoCore's two stress tests for it were disabled.

Fixed in protoCore by the concurrent-mark snapshot (`335ef608`, 2026-05-30)
and the chunked-freelist sweep series (`c3dac9de..11e287a1`); the stress tests
were re-enabled in `0ee42acf` (2026-06-13). Those tests,
`SwarmTest.OneMillionConcats` and `SwarmTest.LargeRopeIndexAccess`, are in
protoCore's
[`test/SwarmTests.cpp`](https://github.com/numaes/protoCore/blob/master/test/SwarmTests.cpp).
Build protoST against a protoCore checkout that includes those commits.
