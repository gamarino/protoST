# Inside protoST — workbook

Fundación Argentina de Smalltalk · December 17, 2026 · Gustavo Marino

## What this workbook is for

This is not a course. protoST is a protoCore demonstrator: a Smalltalk on a core where every value is immutable, with native threads and no global lock, meant as a base for digital twins. It is not a Smalltalk clone and it does not claim to be "a better Smalltalk". What I propose is something else: **your Smalltalk code where Smalltalk does not reach today** (all the cores with no global lock, a file that runs as a command, a database written in Smalltalk, the same objects seen by another language). I do not know how far it can go.

The exercises are designed so that each one tests a design decision with your own hands, so you see its cost and draw your own conclusion. What helps me most from you is the judgment of people who have built Smalltalk VMs: where this looks promising to you, where it looks like a mistake and what you would investigate. To learn the language there is `docs/tutorial/`, especially chapter 14, written for people who already know Smalltalk-80.

Every exercise has the same shape: a **question**, a **starting program** that runs as it is, a **prediction** that we ask you to write down before running it and a **discussion** with what lies behind it in the protoST or protoCore code. The programs are in [`exercises/`](exercises/), with the expected output next to them. The slides are in [`deck.html`](deck.html) and in [`../slides/`](../slides/) as PDF.

## The day: two hours, almost all of it protoST

A single two-hour session, with 30 slides and an appendix. 90 % of the time is protoST: how protoCore stores objects and collections (with diagrams of each structure), the collector, the VM and the actors, and explicit state. At the end, one slide on **protoBaseST**, a perennial object database written in protoST, which will have its own talk.

| Time (2 h) | Time (90 min) | Block | Slides | What we do |
| --- | --- | --- | --- | --- |
| 0:00 | 0:00 | Premise | 1–3 | protoCore's design decisions and their consequence in protoST |
| 0:05 | 0:04 | I — The object | 4–9 | The cell and the word; identity, state and value; the shared shape; the value tree; writing is publishing; guarantees |
| 0:25 | 0:22 | II — The collections | 10–16 | What structure is under each class; the RRB list and its costs; ropes; dictionaries; what is perennial; the defects fixed in 0.17.3 |
| 0:40 | 0:36 | III — The collector | 17–19 | Mark-sweep with no write barrier; what was measured |
| 0:50 | — | Lab 1 | — | Exercises 1, 11 and 2 (3 and 4 stay for home) |
| 1:05 | 0:45 | IV — The VM and the actors | 20–26 | Compilation, send, IVAR_GROUP, exceptions, actors, the paths of `wait`, scaling |
| 1:30 | — | Lab 2 | — | Exercises 8 and 10 (5, 6, 7 and 9 stay for home) |
| 1:40 | 1:00 | V — Explicit state and limits | 27–28 | The 0.17.0 modifiers, the value classes proposed for 0.18.0; what the model excludes and what is missing |
| 1:50 | 1:10 | protoBaseST | 29 | A large program on protoST |
| 1:52 | 1:12 | Questions | 30 | With the appendix at hand |

Work in pairs if you can: one predicts, the other runs. Whatever is not finished in the room stays as homework; the "Where to get involved" section proposes lines to follow.

## Preparation (before December 17)

Install before you come: there is no time to compile in the room. You need **protoST 0.17.6 on protoCore 3.7.0**. The 0.17.6 `.deb` depends on `protocore (>= 3.6.2), protocore (<< 4)`, so protoCore 3.6.2 also works; in a clean `ubuntu:24.04` container, `protoCore-3.7.0-Linux.deb` and `protost-0.17.6-Linux.deb` (both from the GitHub releases) installed together and `ejercicios/verificar.sh` and `en/exercises/verify.sh` passed 11 of 11. 0.17.6 has the same runtime as 0.17.3 to 0.17.5; it carries this talk's corrected material. Do not use 0.17.2 or earlier: they lack the fixes for this talk's findings, and exercise 11 gives something else.

**Ubuntu 24.04 or Windows with WSL2 (recommended).** Two `.deb` packages from the GitHub releases:

```bash
# Windows, once, in PowerShell:
#   wsl --install -d Ubuntu-24.04
wget https://github.com/numaes/protoCore/releases/download/v3.7.0/protoCore-3.7.0-Linux.deb
wget https://github.com/gamarino/protoST/releases/download/v0.17.6/protost-0.17.6-Linux.deb
sudo apt install ./protoCore-3.7.0-Linux.deb ./protost-0.17.6-Linux.deb
protost --version          # protoST 0.17.6
```

If you already had an earlier version, the same `apt install` upgrades both; the protoST `.deb` declares the protoCore dependency.

**macOS and native Windows.** There is no published package: build from source (C++20, CMake 3.20+, protoCore 3.6.2 installed, protoIO 0.7.1 or a later 0.7.x, OpenSSL; on macOS also readline). The steps are in `docs/INSTALLATION.md`, including the *Windows (MSVC)* section. Count on an hour the first time.

**The repository.** Clone `https://github.com/gamarino/protoST` and use the exercises in `docs/talks/2026-12-17-fas/en/exercises/` (in Spanish: `docs/talks/2026-12-17-fas/ejercicios/`). The 0.17.5 package installs the same ones in `/usr/share/protoST/talks/2026-12-17-fas/`.

**Two-minute check.**

1. `protost -e "(1/3) + (2/3)"` answers `1`.
2. `protost -e "100 factorial printString size"` answers `158`.
3. `protost -e "Float fsum: #(1.0e100 1.0 -1.0e100)"` answers `1.0` (the naive sum gives `0.0`; see "What is new").
4. `protost -i` opens the REPL; leave with Ctrl-D.
5. `protost --disasm docs/vm-examples/05-fib.st` prints the bytecode and then runs the program. The same listings, already generated, are in `docs/vm-examples/*.txt`; a test verifies that they do not go stale.
6. In the exercises folder, `./verify.sh` runs the eleven programs and compares them with the expected output; none takes more than a few seconds. With 0.17.5 it must end with `all exercises give the expected output` (verified on December 4, 2026).

**Optional: the debugger.** The VS Code extension (`editor-integration/vscode/`) speaks DAP with `protost --dap`: breakpoints, stepping, exceptions and several threads stopped at once when there are actors. See `docs/debugging.md`.

**Machine.** Any x86-64 with 4 cores or more will do. The parallelism measurements depend on load: close what you can and, on a laptop, plug it in.

**The figures in this workbook.** The measurements marked "measured on November 23" are runs of 0.16.1 (protoCore 3.6.1) on a Ryzen 5 5500U laptop (6 cores, 12 threads) that was **not idle**: other tasks were running (load of 3 to 4). They are orders of magnitude, not curves. The ten exercises of that time give the same output with 0.17.5. Those of exercise 11 are from December 3, with 0.17.3 (and, for comparison, with 0.17.2), on the same machine. The other figures cite their source.

## What is new since the November workshop (0.9.0 → 0.17.6)

All of this is in `CHANGELOG.md` and `docs/STATUS.md`; here is what changes something you are going to see.

- **0.10.0, the groundwork for protoBaseST.** `UUID`, `Decimal` and calendar values written in protoST; the numeric `hash` is CPython's; `ByteArray randomBytes:`. Exceptions with Pharo semantics: `outer` (D7, closed), `pass`, `retryUsing:` and `isResumable`. A real metaclass: `Foo class class` is `Metaclass`, `Behavior` and `Class` exist, and a class no longer answers its instances' methods (D52). In the VM: integer shortcuts for `*`, `\\`, `//`, `bitAnd:` and `bitOr:`; `==` and the `nil` tests never send; control blocks with temporaries are inlined; a primitive is a native protoCore method.
- **0.13.0, shared shapes.** Each class keeps an immutable template instance whose `ProtoShape` (protoCore 3.6.1) names all its instance variables; `new` is a clone of the template, so all the instances of a class share one shape. protoST now uses only the public protoCore API (a test verifies it). The cost, measured and published: about 60 more instructions per send (+6.9 %), and in exchange `Array new:` and closures are 14 % cheaper.
- **0.14.0.** Exact `Fraction` comparisons in a primitive (from about 11 µs to 1 µs per comparison in the `CHANGELOG.md` micro-benchmark).
- **0.15.0 and 0.16.0, correctly rounded sums.** `Float fsum:` is a line-by-line port of CPython's `math.fsum` (Shewchuk partials), compared bit for bit against 237 cases generated with CPython 3.14. `fsumOfProducts:with:`, `fsumOfSquaredDifferences:with:` and `fsumOfPowSquaredDifferences:with:` exist for protoBaseST's vector indexes. The last one follows the platform's `pow`, so its last bit may differ between glibc and MSVC: it is deviation D58, and it shows up again in the "Direction" section.
- **0.14.1 to 0.16.1, the actor scheduler.** When an actor waits inside a block that runs a primitive, its worker "helps": it runs other actors' messages on top of the wait. Five fixes in that mechanism (S40, S43, S45 to S48), all found by real programs or by the review of an earlier fix. The last, S48, is the lesson of exercise 8.
- **0.17.0, explicit state I.** Instance-variable modifiers (`constantNames:`, `writeOnceNames:`, `atomicNames:`) with `update:with:` and `compareAndSet:from:to:` (see "Direction"). A rename: the CAS on a variable is `compareAndSet:from:to:`, and the old name is deprecated (see "Direction").
- **0.17.1 and 0.17.2, patches.** 0.17.2 fixes S51: on macOS arm64 a message to an actor could be left unrun, and the program waiting for its `Future` hung; `schedule()` and `finishDrain()` now put a full barrier between their write and their read. x86 was not affected.
- **protoCore 3.6.2, underneath.** A shape transition table: objects that add the same names in the same order share a single chain of shapes; and adding attributes to an object that already has more than 64 is linear again.
- **0.17.3, patch (December 3).** The three findings from preparing this talk: inserting and removing by index in `OrderedCollection` in O(log n) and in one version ([#39](https://github.com/gamarino/protoST/issues/39)), `Dictionary` and `Set` publishing map and size together ([#40](https://github.com/gamarino/protoST/issues/40)), and the documentation brought up to date ([#41](https://github.com/gamarino/protoST/issues/41)).
- **0.17.4, patch (December 3).** The demo scripts of the October 15 talk accept protoST 0.6.6 or later (they used to demand exactly 0.6.6); all four give the same output with 0.17.4.
- **0.17.5, patch (December 4).** No runtime change: the package installs this talk deck, rewritten as 30 slides plus an appendix.
- **0.17.6, patch (December 12).** No runtime change: the package installs this talk's material reviewed against the code and the December 12 measurements (figures, slide numbering, what is said about protoBaseST) and the documentation brought up to date.
- **Tests.** 1637 `ctest` cases on Linux, all passing with 0.17.5 (2026-12-12, built against protoCore 3.7.0); those in the `tsan` group also under ThreadSanitizer. They are our own programs: there is no ANSI suite.

## Lab 1 — Identity, state and value

In the room: exercises 1, 11 and 2, in that order. The first two test the central decision: in protoCore every value is immutable, and a "mutable" object is an identity whose current state is an immutable snapshot. Writing is publishing a new snapshot with a compare-and-swap. Write down your prediction before running and before reading the discussion.

### Exercise 1 — Copying is free (10 min)

`protost 01-copying-is-free.st`

**Question.** How much does `copy` cost on an `Array` of a million elements, and how much does each `at:put:` cost afterwards?

**Discussion.** `copy` is O(1): the copy is another identity that points to the same persistent list (measured on November 23: 0 ms). Each `at:put:` copies a path of the tree and publishes the new root: 100,000 of them took between 91 and 98 ms, under 1 µs each. Since protoCore 3.6.0 the list is an RRB tree (*relaxed radix balanced*, the one behind Scala's `Vector`) with six elements per 64-byte cell, instead of the AVL with one element per node (protoST 0.9.1 CHANGELOG). `KNOWN_ISSUES.md` K5 describes the cost of building large lists in bulk (about n·log n transient cells): it was measured with the AVL and I did not measure it again with the RRB.

`String` has no mutable identity behind it: it is the value itself (a protoCore rope), which is why `at:put:` answers `ModificationForbidden` (D34).

**To discuss.** Which Smalltalk idioms depend on `copy` being expensive and `at:put:` being cheap? What breaks in a `WriteStream` that grows one character at a time?

### Exercise 2 — No write breaks, but an increment can be lost (15 min)

`protost 02-lost-updates.st`

**Question.** Eight actors increment the same counter 100,000 times each. What does it give with a plain shared object, with the counter as an actor, with an `Atom` and (0.17.0) with an `atomic` instance variable?

**Discussion.** With the plain object most increments are lost (measured on November 23, three runs: 190,207, 183,468 and 215,498 out of 800,000), but the object never ends up in a broken state. Each instance-variable write is atomic: the CAS on the mutables table retries until it publishes. What is not atomic is `n := n + 1`, which is two operations: read and publish. The last write wins.

The fixes are the model's tools:

- the **actor** serializes the logic: one message at a time;
- the **Atom** is a cell with compare-and-swap; `swap:` retries the block, which must be pure;
- since 0.17.0, an **`atomic` instance variable**: the same retry on the attribute (`self update: #n with: [:v | v + 1]`). It is the fourth version of the exercise and also gives 80,000 out of 80,000.

A third, less visible one: a run of assignments to instance variables is published as a single version (`IVAR_GROUP` … `IVAR_GROUP_END`, which you see in exercise 5). Another thread sees the whole run or nothing.

**To discuss.** In Smalltalk-80 with `Process` the same `n := n + 1` loses increments if the scheduler switches process between the read and the write; a single-slot store does not break there either. What is different here is that there is real parallelism and that the atomic unit is the snapshot of the whole object, not the slot. Is that enough, or should the language offer atomic read-modify-write on instance variables? Since 0.17.0 there are `update:with:` on variables declared `atomic` and `compareAndSet:from:to:`. Is it the form you expected, or would you prefer something closer to `Atom`?

### Exercise 3 — Changing the class with live instances (10 min, for home)

`protost 03-class-shape.st`

**Question.** Fill in the table in the file header before running it: what an old instance sees and what a new one sees after adding methods, after `addBehavior:` and after redeclaring the class with another instance variable.

**Discussion.** In protoCore an object's parent chain is fixed when it is built.

- `>>` installs on the existing class object, so old instances see the new method.
- `addBehavior:` rebuilds the class with one more parent and reassigns the name. Old instances keep the whole previous class: they do not see the mixin, they do not see later methods and they are no longer `isKindOf:` the class that carries the name (D21).
- Redeclaring a class with the same superclass reuses the class object. Since instance variables are attributes (`_iv_<name>`) and not indexed slots, there is no shape migration: the new variable reads `nil` in old instances. Since 0.13.0 each variable declaration advances a layout epoch and the class rebuilds its template, so new instances are born with the new shape.

**To discuss.** Without `become:` and without indexed slots, what part of the classic shape-change problem disappears and what part comes back as "two classes with the same name"?

## Lab 1 (cont.) — The structures under each class

Part II of the deck draws each protoCore structure from its code (protoCore 3.6.2, `headers/proto_internal.h`). In protoCore 3.7.0 the internal structures moved: `headers/proto_internal.h` no longer exists and its content is in `core/*/…Internal.h` (`core/base/BaseInternal.h` for the cell and the word, `core/object/ObjectInternal.h`, `core/list/ListInternal.h`, `core/string/StringInternal.h`, `core/keyed/KeyedInternal.h`); `core/ProtoObject.cpp` moved to `core/object/` (the write path is in `core/object/ObjectAttributes.cpp`). What is essential for exercise 11:

| Smalltalk class | Underneath, in protoCore | Read | Write |
| --- | --- | --- | --- |
| Instance of your own class | a mutable object: a fixed handle and an immutable state (`ProtoObjectCell`: parent, shape and 4 values; with more attributes, a tree of leaves of 6) | resolve the state (256-shard table, per-thread cache) and read at the position the shape gives | a new state, the shard's AVL path and a compare-and-swap |
| `Array`, `OrderedCollection`, `Bag` | a mutable object with `__data__` → `ProtoList`: up to 5 elements in a cell; after that, an RRB tree of width 6 with an open tail | go down the tree, without allocating | the list's path (about 8 cells at 100,000 elements) **and** the object's |
| `Dictionary`, `Set` | a mutable object with `__data__` → `ProtoMap` (an AVL indexed by hash, with buckets of pairs) and `__size__` | `hash` and `=` in Smalltalk, and going down the AVL | a new `ProtoMap` (one path) and the publication in the object |
| `String` | the rope itself: up to 6 bytes UTF-8, the word; after that, a binary AVL tree with 36-byte leaves | per character, going down the tree | none: it is immutable (D34) |
| `Symbol` | up to 6 bytes, the same word as `String`; after that, a perennial process table, outside the GC | — | — |
| `ByteArray` | a `ProtoByteBuffer`: bytes outside the cells | direct | **in place**: the exception to the immutable model |

### Exercise 11 — The structures, seen from Smalltalk (10 min)

`protost 11-structures.st`

**Question.** Which is more expensive: 100,000 `add:` or 100,000 `addFirst:`? How long does **one** insertion in the middle of an `OrderedCollection` of 100,000 elements take? And 10,000? How long does it take to build a `String` of 10,000 characters with `,` in a loop? What do `'abcdef' == 'abcdef'`, `'abcdefg' == 'abcdefg'` and `#foo == 'foo'` print?

**Discussion.** Measured on December 3 with 0.17.3: 100,000 `add:` in 44 ms and 100,000 `addFirst:` in 111 ms. The append fills the open tail of the RRB tree (2 cells per operation in protoCore); the prepend rebuilds the left edge (about 20 cells). 100,000 `at:` take 23 ms and 100,000 `at:put:` 56 ms: each `at:put:` copies two paths, the list's and that of the object that holds it.

One insertion in the middle takes under a millisecond, and 10,000 take about 8 ms: under a microsecond each, because since 0.17.3 `add:beforeIndex:` is protoCore's `insertAt` (O(log n), 23 cells, 584 ns). **Up to 0.17.2 a single one took 75 ms**: the method was written in Smalltalk (`lib/kernel/collection.st`) and shifted the whole tail with `removeLast` and `addLast:`, so it cost O(n). And there was something worse than the time: every `removeLast` and every `addLast:` published a version, so during the insertion another thread could see the collection truncated or half rebuilt. That second problem only showed up while writing the issue for the first one ([#39](https://github.com/gamarino/protoST/issues/39)). If you have 0.17.2 at hand, run the exercise with both (without the 10,000 insertions, which take over ten minutes on 0.17.2). There are surely more: the best first contribution is finding the next one (see "Where to get involved").

The 10,000 concatenations take about 7 ms, because each `,` builds a new rope node over the two operands, without copying. In a classic Smalltalk each `,` copies the whole string, and the loop copies about 50 million bytes. The three comparisons give `true`, `false` and `true`: up to 6 bytes the string *is* the word, and that is why a short symbol is the same object as the equal `String` (D35).

**To discuss.** Knowing what is underneath, which collection would you do differently? Is a `Bag` that counts with `=` over a list good enough for you, or would you prefer protoCore's `ProtoMultiset`, which counts by identity? Which Smalltalk idioms assume that `,` is expensive and `WriteStream` is cheap, and what changes if both are cheap?

**Another finding, with no exercise.** Up to 0.17.2, `Dictionary>>at:put:` published `__data__` and `__size__` with two separate `setAttribute` calls, even though the code comment said they were published together: another thread could see the new map with the old size. 0.17.3 fixes it ([#40](https://github.com/gamarino/protoST/issues/40)): one protoCore `setAttributes` publishes them in a single version.

## Lab 1 (cont.) — The collector

### Exercise 4 — Watching the collector while it works (15 min, for home)

```bash
PROTOCORE_HEAP_TRACE=1 protost 04-live-gc.st 2> trace.txt
grep -c 'protoCore heap' trace.txt                                # cycles
grep -o 'stw=[0-9.]*ms' trace.txt | sort -t '=' -k2 -n | tail -3  # longest pauses
```

**Question.** One thread allocates 500,000 `Array new: 8` and keeps one in every 250; then four actors do the same in parallel. Does the pause grow with the heap? Do four actors take the same time as one?

**What to read in the trace.** One line per cycle. `L` is the live cells at the end (64 bytes each), `S` the soft limit of the adaptive controller, `H` the budget (75 % of physical memory by default), all three in cells; `C` is the duration of the concurrent cycle and `stw` the stop-the-world pause.

**Discussion.** Measured on November 23, in three runs: 16 to 20 cycles, concurrent cycles of up to 84 ms and pauses of 0.02 to 0.13 ms, except one of 2.7 ms in one run. The pause does not depend on the heap:

- the stop-the-world only takes precise roots (each thread's slot arrays and one young chain head per context) and copies the 256 roots of the mutables table, about 2 KB;
- marking, sweeping and unmarking run concurrently with the mutators, **with no write barrier**: everything mutable lives in those 256 roots captured at the pause (a snapshot-based SATB, not a barrier-based one);
- what is allocated after the pause is young and is not a candidate.

The 2.7 ms pause is a single one in three runs, with the machine loaded; I do not know where it comes from and I did not investigate it. It is a good example of why percentiles (p99, p999) have to be published and not single-run maxima.

Four actors do four times the work of one thread in 566 to 852 ms, against 413 to 438 ms for the single thread: 2 to 3 times the throughput, not 4. Marking is single-threaded, sweeping dominates the collector's cost and refills of free cells go through a global mutex (`protoCore/docs/GarbageCollector.md`). Compare it with exercise 10, which hardly allocates.

**Variants.**

- `PROTOCORE_HEAP_LIMIT_CELLS=2000000` sets a ceiling (2,000,000 cells are 128 MB): measured on November 23, 25 cycles and the four actors took 2.7 s.
- `PROTOCORE_ADAPTIVE_HEAP=0` goes back to the fixed ceiling from before 0.6.2.

**To discuss.** There is no old generation: every cycle marks everything live again. What would you do with an object that lives for the whole program, knowing that the GC does not move cells and that immutability eliminates the write barrier?

## Lab 2 — The VM

The reference for this part is `docs/VM.md`: the reading order of the code (parser, compiler, bytecode module, engine, primitives), the encoding, the frame and the opcode table. Keep it open. In 0.17.5 `src/runtime/Opcodes.h` defines 62 opcodes plus the `EXTEND` prefix (0.17.0 added `STORE_CONST_INSTVAR`, `STORE_ONCE_INSTVAR` and `PUSH_CONST_INSTVAR`); two of them (`PUSH_LATE_VAR`, `STORE_LATE_VAR`) never execute: they are rewritten when the method is installed.

### Exercise 5 — Reading the bytecode (15 min, for home)

`protost --disasm 05-bytecode.st` (the listings in `docs/vm-examples/` show other cases)

**Question.** For each method of `Sample`, before looking: which variables go into the captured dictionary and which stay in the frame? Which blocks are inlined? Where do `BIN_INT_ADD`, `BIN_INT_MUL`, `IVAR_GROUP` and `JUMP_IF_NOT_BOOL` appear? In `counters`, do the three blocks share `c`?

**What you will see.**

- `sumUpTo:` uses an inlined `to:do:`. An inlined body is not a capture scope: `s` and the counter live in frame slots and the loop is `BIN_INT_LE`, `BIN_INT_ADD` and `JUMP_BACK`, with no sends. Since 0.10.0 an assignment whose value is discarded does not emit `DUP`/`POP` either.
- `sumWithBlock:` does the same with `(1 to: n) do:`, which is not inlined. `s` goes into the captured dictionary (`MAKE_CAPTURED`, `STORE_CAPTURED`): a protoCore **mutable** object whose attributes are the variables, chained by prototype to the one of the outer scope. The scope chain is a prototype chain.
- `x:y:` compiles the three assignments as a write group: `IVAR_GROUP`, `IVAR_GROUP`, `IVAR_GROUP_END`. They are published in a single version.
- `sign:` shows `JUMP_IF_NOT_BOOL` before each jump. If the receiver is not a Boolean, the code jumps to a `DEOPT_ENTER` … `DEOPT_EXIT` path that builds the real blocks and **sends** `ifTrue:ifFalse:`, like Pharo 9 (D53). Up to 0.9.x there was an `ASSERT_BOOL_OR_DNU` that answered `doesNotUnderstand:`.
- In `counters`, `i * 10` is `BIN_INT_MUL` since 0.10.0. Each activation of the outer block opens its own dictionary (`MAKE_CAPTURED 1`, a child of the inherited one). The three blocks each have their own `c` (13, 21, 31).

**To discuss.** There are no inline caches at the send sites: the only cache is protoCore's, per thread, which since 3.6.1 is indexed by (shape, name) and stores the attribute's position in the shape; a write of values does not invalidate it (protoCore 3.6.1 CHANGELOG). Where would you put an inline cache in this VM, and what would invalidate it?

### Exercise 6 — Non-local return without contexts (10 min, for home)

`protost 06-non-local-return.st`

**Question.** Four cases of `^` inside a block: run by the `do:` primitive, with the home already returned, with an `ensure:` in the way and sent to another actor while the home is still alive.

**Discussion.** Frames are not objects: they are integer records over the thread's slot array, and the engine is not recursive. A `^` whose home is in the same engine pops frames; if the block is run by a primitive (`do:`), the home is in an outer engine and the return travels as a C++ exception, running the `ensure:` blocks while unwinding. If the home has already returned, it is a catchable `BlockCannotReturn`.

Case 4 is the interesting one. Knowing whether the home is still alive is resolved with a thread-local registry of live engines. From another thread the home looks dead, so it gives `BlockCannotReturn` even though the method is waiting for the answer. The error text names both cases since 0.8.0 (S35). The exercise prints it on a `~` line.

**To discuss.** Should a `^` cross actors? If so, what does it mean for the one-message-at-a-time guarantee of the actor that runs the block? `thisContext` is reserved (D17) precisely because there is no context to reify; what minimum of reification would a Smalltalk-style debugger need?

### Exercise 7 — Exceptions: searching without unwinding (10 min, for home)

`protost 07-exceptions.st`

**Question.** Write down the exact order of the lines: `resume:`, `retry`, `ensure:` with `ifCurtailed:`, a resumable `ZeroDivide` and `outer`.

**Discussion.** `on:do:` is a primitive that pushes an entry onto a thread-local handler stack; there are no exception opcodes. `signal` looks for the handler and runs it **on top of** the frames that signaled, as in Pharo. That is why the `ZeroDivide` handler prints before `ifCurtailed:` and `ensure:`: unwinding starts when the handler finishes. `resume:` returns the value from `signal`; `return:`, `retry` and falling off the end of the handler unwind with C++ exceptions. The October 20 report measured exceptions at about 17 times what they cost in CPython, with 0.7.0; I did not measure it again.

`outer` is Pharo's since 0.10.0 (D7, closed): the outer handler runs on top of the inner one; if it resumes, `outer` returns that value **inside** the inner handler, which continues. That is why the output ends in `'outer returned 5'` and `'inner continued'`. Up to 0.9.x it behaved like `pass` and the result was `'body'`: that is the line that differs if you run the copy in the package (see "Preparation"). `pass`, `retryUsing:` and `isResumable` also follow Pharo since 0.10.0 (D54, D55).

**To discuss.** A DAP debugger that stops at the `signal` **before** any handler runs is possible precisely because the search does not unwind (`docs/debugging.md`). `outer` was solved without reified contexts, on the per-thread handler stack, and it never crosses an actor message. What other part of Pharo's exception protocol would need real contexts?

## Lab 2 (cont.) — Actors, modules and interoperation

### Exercise 8 — The semantics of actors, case by case (15 min)

`protost 08-actors.st`

**Question.** Six cases: what the proxy answers without enqueuing, two actors waiting for each other, the same exchange with `thenDo:`, an actor that returns another one's `Future`, an error inside the actor and the state left afterwards.

**Discussion.**

1. `asActor` returns a proxy over the object, which does not change. Identity, equality, `hash`, the `nil` tests, `isActor` and printing are answered on the spot; everything else, `class` included, enqueues an immutable envelope `{selector, args, future}` in an MPSC mailbox and returns a `Future`. Arguments travel by reference, without copying.
2. An actor that does `wait` does not serve other messages (D37); that is the price of having its state be instance variables without locks. Before parking, `wait` follows the chain "this future is resolved by such an actor, which waits for another one" and, if it comes back to itself, signals `deadlock:` instead of hanging.
3. `thenDo:` parks nobody. Careful: the callback runs on the thread that resolves the future, generally the other actor's worker, concurrently with whoever registered it. Since 0.10.0 it runs behind a barrier: it does not see the handlers of the code that resolved the future (S36).
4. A `Future` returned from an actor is **not flattened**: `wait` gives another `Future`. JavaScript flattens promises; protoST does not. Should it?
5. The error comes back with its class to whoever waits.
6. There is no rollback: the actor stays alive and the subtraction done before the error stays (balance 30).

**Waiting without blocking, and waiting while helping.** A `wait` in the body of an actor method **does not block the thread**: the engine saves its frames as objects and frees the worker; when the future resolves, the actor continues on any worker. If the `wait` is inside a block run by a primitive (`do:`, `ensure:`, `on:do:`), the C++ frames cannot be saved and the worker **helps**: it runs other actors' messages on top of the wait (`docs/LANGUAGE.md` §10.4). See `benchmarks/actors/cooperative_yield.st` with `PROTOST_WORKERS=2`: a thousand actors waiting on two threads.

**The lesson of the buried actor (0.16.1, S48).** It was found by protoBaseST, not by a protoST test. Its cluster TCP transport read each connection in an actor turn that lasted as long as the connection. A commit waits inside `ensure:`, so its worker helped; if it took a reader's turn, the actor that had made the commit was left **buried** underneath: its `Future` was already resolved, but it did not return until the connection was closed. protoBaseST's first fix (finite turns that the actor re-sends to itself) was not enough in 0.16.0: the help ran the actor's whole mailbox, including the messages it sent to itself during the turn, so the turn never ended; with `PROTOST_WORKERS=1` the entire program stopped, timers included. 0.16.1 makes a helping wait run **one message at a time** and check its `Future` after each one (`STRuntime::helpOne`), and protoIO 0.7.1 bounds a large write to a socket by the timeout (S49). What remains, on purpose and documented: a worker that does **not** wait still runs the whole mailbox in one turn, self-sends included (D59). Bounding those turns would not buy fairness with the current ready queue, which is LIFO; fairness between actors would need a FIFO queue, and that has not been measured. Sources: `docs/STATUS.md` S48 and D59, and in protoBaseST `docs/not-done.md` ("Fixed issues").

**To discuss.** There is no `Process`, `Semaphore`, `Delay` or `fork`, no preemption, bounded mailboxes or supervision (`docs/ROADMAP.md`, tracks 12 to 14). Which of those do you need before writing a real server? What does it tell you that the bug was found by a program and not by the suite?

### Exercise 9 — Modules without an image (10 min, for home)

`protost 09-modules.st` (from the exercises folder)

**Question.** How many times is `geometry.st` loaded? Do the two `Import` calls give the same object? Is `_Helper` visible from outside? What class is the area?

**Discussion.** A `.st` file is a module: `Import from:` looks for it in the current directory, in `$STPATH`, in the active venv and in `lib/`; it runs its top-level forms only once, caches it and exports its classes except those that start with `_`. Underneath is UMD, protoCore's *Unified Module Discovery*: each space has a resolution chain of paths and providers (`provider:st` is protoST), a module cache by (provider, path, version) and a global root table for the GC. Modules are never unloaded. The area is an exact `Fraction` (1420/113) because `355 / 113` is one.

**Interoperation: guided reading (not run).** With the installed binaries, `protost` does not yet load modules from other languages (with 0.16.1, `Import from: 'x.scala'` gives `module not found: x.scala`): what works, works inside test hosts that put two runtimes in the same `ProtoSpace`. Read, in this order:

1. `docs/INTEROP.md` §4.3 and `src/modules/STForeignSend.h`: another runtime sends a Smalltalk message with `__st_send__`, a protoCore method installed on `Object` (receiver, selector and arguments; it runs as a real send, with `doesNotUnderstand:` and primitives).
2. In the protoScala repository, `tests/conformance/tutorial/15-modules-calling-smalltalk.scala` and its `_smalltalk/bank.st`: Scala creates a Smalltalk account, sends it `transfer:to:` as `transfer_to`, passes it a Scala closure that Smalltalk calls with `apply(...)` and catches `InsufficientFunds` by its class.
3. In protoScala, `tests/unit/protost_interop.cpp`, the test that proves there is no copy: the same object has the same address and the same hash on both sides.
4. `tests/umd/geometry_errors.st`: a protoCore C++ module called with call-form (`Geo circleArea(-1)`) and its error caught with `on: Geo NegativeRadius do:`. It runs with `protost_umd_host`, which is built from source on Linux.

**To discuss.** Two languages see the same object without copying because they share the core, not a serialization protocol. What does Smalltalk lose by living together like this (selectors against method names, `doesNotUnderstand:` against exceptions on the other side), and what do the other languages gain?

### Exercise 10 — How far does it scale? (10 min)

```bash
PROTOST_WORKERS=1 protost 10-scaling.st
PROTOST_WORKERS=2 protost 10-scaling.st
PROTOST_WORKERS=4 protost 10-scaling.st
protost 10-scaling.st        # default: one worker per hardware thread, up to 8
```

**Question.** Count the primes up to 120,000 in one thread and spread over 12 actors. Is the speedup linear up to the physical cores?

**Discussion.** Measured on November 23 (two runs per point, loaded machine): 1.0× with one worker; 1.9 to 2.1× with two; 2.4 to 3.4× with four; 2.6 to 4.4× with six; 3.7 to 3.8× with the default pool (8 workers on that machine). The spread is the machine's load, which is why it is not a curve. There is no global lock: the limit comes from the cost of writes (each assignment to a captured or instance variable publishes a snapshot), from the collector when allocating (exercise 4) and from the pool, which by default does not go past 8 workers. Workers only grow, up to 256, while there are threads blocked in I/O or in a wait that reached the help cap (S40). The README's `parallel_speedup` benchmark (a different workload, 12 actors) gives 2.07× with the default pool (2026-12-12): the figure depends on the program.

**To discuss.** A Smalltalk VM with green threads does not scale at all across cores; one with a global lock does not either. What speedup would protoST have to show for you to care, and in what kind of program?

## Direction: explicit state (part I in 0.17.0; value classes, a proposal for 0.18.0)

**What shipped and what did not.** Part I of the design is in release [v0.17.0](https://github.com/gamarino/protoST/releases/tag/v0.17.0) (`docs/LANGUAGE.md` §4.13, `docs/STATUS.md` D60 to D63): the instance-variable modifiers, `update:with:` and `compareAndSet:from:to:`. **Value classes are still a proposal for 0.18.0**: they are not implemented. The full spec is `docs/superpowers/specs/2026-11-23-explicit-state-design.md` ([PR #25](https://github.com/gamarino/protoST/pull/25); the delivery order is in its section 15).

**The problem.** The programmer could not say which state is meant to change, which must never change and which is shared between threads and must only change by compare-and-swap. protoBaseST had to say it anyway, by convention: a test that searches for `:=` and hand-written CAS in the sources against a list of 166 allowed exceptions, and private `_publish…:` initializers written by hand. protoBaseST 0.4.1 requires 0.17.0 and already uses `compareAndSet:from:to:`, with no warning; 0.5.0, planned for protoST 0.18.0 and not started, migrates to value classes and declared fields (protoBaseST CHANGELOG 0.4.1).

**What is already in 0.17.0.**

- **Three modifiers** for instance variables in ordinary classes, declared with `constantNames:`, `writeOnceNames:` and `atomicNames:`, and checked on **every write path** (compiler, interpreter, reflection, copy):
  - `constant`: assigned only in `initialize` (outside blocks) or in the generated constructor, and at most once; reading it before it is assigned signals `UnsetConstantError`.
  - `writeOnce`: a CAS from nil; the one that loses the race is silent if its value is `=` to the installed one, and signals `ModificationForbidden` if not.
  - `atomic`: never with `:=` (a compile error); only with `update:with:`, which retries a pure block, or with `compareAndSet:from:to:`. Both are understood by any object.
- **A keyword constructor generated** over the constants (`Account number: 10 owner: 'di'`), and the end-of-construction check: if `initialize` finishes with an unassigned constant, construction fails.
- **A single optimistic pattern** from the attribute up to the protoBaseST commit: read a snapshot, compute without effects, publish only if it is still current, and if not, recompute.
- **Deprecation:** `setInstVar:from:to:` becomes an alias of `compareAndSet:from:to:` (with a name check) that prints a notice once on stderr; it is removed in 0.18.0 (D63).

**What is still a proposal (0.18.0).**

- **Value classes** (`valueSubclass:`), whose instances are immutable protoCore objects, **born complete** from a generated keyword constructor (`Point x: 1 y: 2`). `initialize` runs **before** birth: it validates and derives over the received values, with no `self` (it does not exist yet). There is no mutable phase followed by a *freeze*, and no builder blocks. `p withX: 3` gives a new value and runs `initialize` again.
- **Invariants over several fields:** an immutable value inside a single atomic variable, with `update:with:` over `withX:`. No STM, no locks and no changes in protoCore. The atomic half already works in 0.17.0; what is missing is the immutable value that completes it.

**Where it points (direction, not a promise).** David P. Reed's thesis (MIT, 1978, *Naming and Synchronization in a Decentralized Computer System*) models an object as a sequence of immutable versions in pseudo-time; Croquet's replication protocol, TeaTime, descends from it. In protoCore versions and snapshots come almost for free. What remains real work: deterministic execution across replicas (`Float` already differs between platforms in one case, D58, and the actor scheduler is not deterministic, D59), a *reflector* that orders external messages, message time instead of clock time, and the identity of objects across replicas.

**To discuss.** On what already shipped: are the names `constantNames:`, `writeOnceNames:`, `atomicNames:`, `update:with:` and `compareAndSet:from:to:` the ones you would write (Q9)? A lost `writeOnce` with a different value signals `ModificationForbidden` (Q5 was decided that way): does it fit what you would write? On what is missing, which can still change: automatically chaining the `initialize` of a hierarchy of values, or the `super initialize` convention (Q1)? Shallow or deep immutability (Q3)? Does a "replicated world" go on the volunteer menu (Q11)?

## A preview: protoBaseST

protoBaseST is a perennial object database written in protoST, in the tradition that GemStone opened. In this talk it appears for only a few minutes, as an invitation to the next one:

- **The same bytes on disk as `proto_db`.** With `proto_db` up to 2.0.0rc4, a space written by one is read by the other, with identical dumps (format 4, with `proto_db`'s conformance vectors). `proto_db` 2.0.0rc5 marks every root it publishes as version 7 (its precondition model) and protoBaseST refuses to open such a space; porting the model is an open proposal (protoBaseST `docs/proposals/2026-11-24-precondition-concurrency-model.md` §6).
- **The commit is the pattern of this talk.** Snapshot, computation without effects, conditional publication and retry: snapshot isolation, read sets verified at commit, blind-write merges.
- **More than it seems.** A cluster with a majority lease (tested in a simulator with planted defects and with real processes killed with `kill -9`), indexes with `proto_db` 2.0.0rc4's planner and vector search with `fsum` sums.
- **The honest part.** It is a prototype for discussion, not a product: 3.5 to 35 times slower than `proto_db` on indexes and queries; on vectors, 2 to 12 times against its pure-Python mode and hundreds of times against its numpy mode (protoBaseST `docs/deviations.md`, Performance; one machine, nothing re-measured on protoST 0.17). And it has already found a protoST bug that the suite did not see: S48, the buried actor.

Its material (the decks of the combined version of December 3, the exercises, the menu of volunteer projects and the talk about the class registry) is at <https://github.com/gamarino/protoBaseST/tree/main/docs/talks>.

## Where to get involved

None of these has a closed answer; pick the one that interests you. An issue or a pull request with its test is the best way to discuss it; `docs/VM.md` §4 and §5 explain how to add an opcode and a primitive, and each conformance test is a `.st` with an `"EXPECT: …"` directive on the first line. protoBaseST has its own [menu of volunteer projects](https://github.com/gamarino/protoBaseST/blob/main/docs/talks/2026-12-03-fas-workshop/proyectos-voluntarios.md), which comes back in its talk.

| Open line | Where to look | The underlying question |
| --- | --- | --- |
| Find the next finding | Any comment or document against the code it describes; the methods in `lib/kernel/collection.st` against the protoCore operations they could use | Preparing this talk found three ([#39](https://github.com/gamarino/protoST/issues/39), [#40](https://github.com/gamarino/protoST/issues/40), [#41](https://github.com/gamarino/protoST/issues/41)), fixed in 0.17.3. There are surely more |
| Value classes (0.18.0) and the rest of the explicit-state spec | [PR #25](https://github.com/gamarino/protoST/pull/25), §15 and §18 | Are the names, the rules and the order right for a Smalltalk programmer, now that part I can be tried? |
| Fairness between actors | `docs/STATUS.md` D59 (LIFO ready queue) | Does a FIFO queue buy fairness without losing what the whole-mailbox turn gives? It has to be measured |
| Contexts and debugging: a minimal `thisContext` | `ExecutionEngine.h` (`snapshotFrames`, which already materializes frames for the actors' yield) | What does a Smalltalk debugger really need? |
| An inline cache in `SEND_*` | `ExecutionEngine.cpp`, `benchmarks/compare_builds.py` | What invalidates it when protoCore's cache is already by shape |
| An old generation without a write barrier | `protoCore/docs/GarbageCollector.md` | Can long-lived data be left unmarked without a barrier? |
| Pause percentiles and quorum wait | `PROTOCORE_HEAP_TRACE` | Pause and wait are not the same; how long do the mutators wait? Where does a 2.7 ms pause come from? |
| Whether a `^` crosses actors | `ExecutionEngine.cpp` (registry of live engines), `STRuntime.cpp` | Non-local return against the one-message-at-a-time guarantee |
| Flatten or not a `Future` of a `Future` | `src/primitives/future_prims.cpp`, `lib/kernel/future.st` | Promises against Smalltalk semantics |
| `become:` of mutable identities | protoCore's mutables table | Identity is the ref, not the snapshot: is that enough? |
| Compare with Cuis and VAST | `benchmarks/comparable/` | Never measured: the first number would be yours |
| A real program of yours on eight cores | `Import from: 'http'`, tutorial chapter 15 | What no benchmark shows (the buried actor was found by a real program) |

## References

| Topic | Document |
| --- | --- |
| What changes for a Smalltalk programmer | `docs/tutorial/14-for-the-smalltalk-programmer.md` |
| The VM, opcodes and examples with their bytecode | `docs/VM.md`, `docs/vm-examples/` |
| Live status, deviations and bugs with their test | `docs/STATUS.md`, `KNOWN_ISSUES.md` |
| What changed in each version | `CHANGELOG.md` (0.10.0 to 0.17.6 for this workshop) |
| Actors, futures and the helping wait | `docs/LANGUAGE.md` §10 (§10.4), tutorial chapter 10 |
| Explicit state: what shipped and the proposal | `docs/LANGUAGE.md` §4.13, [release v0.17.0](https://github.com/gamarino/protoST/releases/tag/v0.17.0), spec in [PR #25](https://github.com/gamarino/protoST/pull/25) |
| Interoperation | `docs/INTEROP.md` (§4.0 and §4.3 are up to date; §0 is from September 29) |
| protoCore's collector | `protoCore/docs/GarbageCollector.md`, `protoCore/docs/MemoryModel.md` |
| Shapes and lists in protoCore | protoCore CHANGELOG 3.6.0 (RRB), 3.6.1 (`ProtoShape`) and 3.6.2 (shape transitions); `protoCore/docs/LIST_RRB_DESIGN.md` |
| The structures, in the code | protoCore 3.7.0: `protoCore/core/base/BaseInternal.h` (cells, the word), `core/object/ObjectInternal.h` (`ProtoObjectCell`), `core/list/ListInternal.h`, `core/string/StringInternal.h`, `core/keyed/KeyedInternal.h` (lists, ropes, maps), `protoCore/core/object/ObjectAttributes.cpp` (write path); in 3.6.2 they were `headers/proto_internal.h` and `core/ProtoObject.cpp` |
| UMD modules | `protoCore/docs/MODULE_DISCOVERY.md` |
| Debugging with VS Code | `docs/debugging.md` |
| protoBaseST (the preview and its material) | <https://github.com/gamarino/protoBaseST/tree/main/docs/talks> |
