# Inside protoST — script (FAST, December 17, 2026)

Duration: two hours, in a single session; the workbook has a 90-minute
version. There are 30 slides and an appendix. 90 % of the time is protoST;
protoBaseST takes one slide at the end. The slides are `deck.html` (PDF in
`slides/`); the speaker notes are in the `<aside>` of each slide. This script
says what to say in each block and how long it takes.

The register is technical and neutral: every slide states something about a
structure, an algorithm or a measurement, with its source. Limits are stated
as facts (what the model excludes, what is missing, what was not measured),
not as a confession or an invitation.

Rules for the whole script:

- A figure is only said aloud if it is on a slide with its source, in the
  workbook or in the CHANGELOG. The measurements come from a Ryzen 5 5500U
  laptop, sometimes under load: they are orders of magnitude.
- The diagrams of part I and part II come from the protoCore 3.6.2 code
  (`headers/proto_internal.h`, `core/ProtoObject.cpp`), not from the
  documentation. Where the documentation says otherwise, the code is right
  (slide 16, "Defects fixed in 0.17.3").
- What is published and what is a proposal are named differently: the state
  modifiers shipped in 0.17.0; value classes are a proposal for 0.18.0.

Before starting: `protost --version` must say `protoST 0.17.5`; terminal with
a large font in `docs/talks/2026-12-17-fas/en/exercises`; `./verify.sh` run
once that morning.

---

## 0:00 — Premise (5 min · slides 1 to 3)

- **Agenda (2).** Four technical parts and two labs.
- **Design premise (3).** The table is the index of the talk: six protoCore
  decisions and their consequence in protoST. Stress the first row: every
  write allocates, and part II measures how much. protoST does not reproduce
  the image or the live environment; it compiles files to bytecode.

## 0:05 — Part I: the object (20 min · slides 4 to 9)

The thread: go down from the 64-bit word to a whole object and see what
writing a variable costs.

- **The cell (4).** 64 bytes aligned to 64: 16 of header (vtable and the word
  with the mark bit) and 48 of payload, six words. The 64-bit word: 6 tag
  bits, 4 of immediate type, 54 of value. SmallInteger is 54 bits signed,
  ±2^53.
- **Identity and value (5).** Walk the diagram left to right: the handle with
  its `mutable_ref`, the shard `ref % 256`, the shard's AVL, the immutable
  state, the shape and the class. Identity never changes; the value does.
  `identityHash` is the handle's address because the GC does not move.
- **The shape (6).** All instances of a class share one ProtoShape, because
  `new` clones a template. Since protoCore 3.6.2, whoever adds the same names
  in the same order shares it too, through the transition table. The
  per-thread cache is keyed by (shape, name).
- **The value tree (7).** Up to 4 variables, in the cell; beyond that, 4
  roots of a tree with leaves of 6. Capacity 4·6^d.
- **Writing (8).** New state, shard path, CAS; on failure, retry. In the
  diagram, orange is new and grey is shared or garbage.
- **Guarantees (9).** No write is torn, but `n := n + 1` loses increments.
  Exercise 2 measures it in the lab.

For discussion, if there is time: which Smalltalk idioms depend on a mutable
identity that this model breaks?

## 0:25 — Part II: the collections (15 min · slides 10 to 16)

The thread: knowing which structure is underneath, the cost of each message
can be predicted.

- **The mapping (10).** Each collection is a mutable object holding a
  persistent value (the holder pattern). String and Symbol are not: they are
  the value itself.
- **RRB (11) and the measurements (12).** Width 6, open tail, up to 5
  elements inline. Reading does not allocate; `at:put:` copies a path. The
  last line of the table is 0.17.2: one insertion took 75 ms; with 0.17.3,
  10,000 take 8 ms. The reason is on slide 16. That `at:put:` copies two
  paths (the list's and the object's) is in the appendix.
- **Ropes (13).** Up to 6 bytes, the string is the word: `#foo == 'foo'`.
  Longer, an AVL rope with 36-byte leaves; `,` is an AVL union: it creates a
  few nodes and copies nothing.
- **Dictionaries (14).** An AVL indexed by hash, with buckets of pairs; hash
  and `=` run in Smalltalk before entering the core.
- **What is perennial (15).** Symbols, interned tuples, interned shapes:
  forever, on purpose. `ByteArray`: the only structure that writes in place.
- **Fixed defects (16).** Three defects that showed up comparing the code
  with these diagrams: O(n) insertion published step by step, a
  `Dictionary` that published twice, and outdated documentation. Fixed in
  0.17.3 (#39 to #41), each with a test that fails on 0.17.2.

For discussion: knowing what is underneath, which collection would you
design differently?

## 0:40 — Part III: the collector (10 min · slides 17 to 19)

- Non-moving mark-sweep; the pause only takes roots (17).
- No write barrier (18): if every field is fixed when the cell is built, the
  marker never sees an object change under it, and all mutability is 256
  roots. The pause copies them: that is the snapshot-at-the-beginning.
- The measurements (19): the pause is short (≤ 0.23 ms); the quorum wait and
  the sweep are the cost. The 2.7 ms pause in exercise 4 is not yet
  explained; no pause distribution has been published.

For discussion: how do you build an old generation with no write barrier?

## 0:50 — Lab 1 (15 min)

Exercises 1, 11 and 2, in that order. Before 11, ask for a prediction of how
long **one** insertion in the middle takes. Since 0.17.3, about a
microsecond (10,000 in 8 to 11 ms on the Ryzen 5 5500U, runs of December 3
and 4; the slide cites the 8 ms one); with 0.17.2, 75 ms.

## 1:05 — Part IV: the VM and the actors (25 min · slides 20 to 26)

If time is short, go quickly through exceptions (23) and reach actors (24)
and `wait` (25) with time to spare.

- A file is a compilation unit; declaring is sending (20). The inlined loop
  against the block, in bytecode, is in the appendix.
- No inline caches (21): the cache belongs to protoCore, per shape.
- IVAR_GROUP (22): a run of assignments is published at once; another thread
  sees all three or none.
- Exceptions (23): find the handler without unwinding, unwind with C++.
- Actors (24) and the three paths of `wait` (25). The S48 case, the buried
  actor, and the concurrency tools are in the appendix.
- Scaling (26): primes up to 120,000, from 1.0× to 3.8× with 8 workers, on a
  loaded machine. It is an order of magnitude, not a curve. The README's
  `parallel_speedup` benchmark (a different workload, 12 actors) gives 2.07×
  with the default pool (2026-12-12): the figure depends on the program.

For discussion: what minimum of `thisContext` does a debugger need? Where
would an inline cache go if every write publishes a new snapshot?

## 1:30 — Lab 2 (10 min)

Exercises 8 and 10. Number 10 with `PROTOST_WORKERS` = 1, 2, 4 and the
default.

## 1:40 — Part V: explicit state and limits (10 min · slides 27 and 28)

- **Explicit state (27).** The first three rows shipped in 0.17.0:
  `constant`, `writeOnce`, `atomic`, with `update:with:` and
  `compareAndSet:from:to:`. Value classes are a proposal for 0.18.0, not
  implemented. The same pattern at every level: snapshot, computation
  without effects, conditional publication, retry.
- **Restrictions and gaps (28).** Separate the three kinds of rows: excluded
  by the model, decided by design, pending. The open questions (past eight
  cores, comparison with Cuis or VAST, large programs) are in the slide's
  notes.

## 1:50 — protoBaseST and questions (10 min · slides 29 and 30)

- **protoBaseST (29).** A large program on protoST: the same bytes on disk as
  `proto_db` up to 2.0.0rc4 (rc5 marks its roots as version 7 and protoBaseST
  refuses them), the commit follows the CAS pattern, cluster, indexes and
  vector search. The figures: 3.5 to 35 times slower than `proto_db` on
  indexes and queries; on vectors, 2 to 12 times against its pure-Python mode
  and hundreds of times against its numpy mode. It has its own talk.
- **Questions (30).** The appendix (31 onwards) is for answering with the
  details at hand: what is new since November, `Array at:put:`, the loop in
  bytecode, S48, the concurrency tools, the modifiers and value classes,
  interop, the cost of shapes, the heap, threads, UMD, the encoding, the
  frame, the captures, super, non-local return, the deadlock and
  single-thread performance.
