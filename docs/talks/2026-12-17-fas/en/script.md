# Inside protoST — script (FAST, December 17, 2026)

Duration: two hours, in a single session; the workbook has a 90-minute
version. 90 % of the time is protoST; protoBaseST takes the last six minutes,
as a preview of its own talk. The slides are `deck.html` (PDF in `slides/`);
the speaker notes are in the `<aside>` of each slide. This script says what to
say in each block, how long it takes and what not to promise.

Rules for the whole script:

- A figure is only said aloud if it is on a slide with its source, in the
  workbook or in the CHANGELOG. The measurements come from a Ryzen 5 5500U
  laptop, sometimes under load: they are orders of magnitude.
- The diagrams of part I and part II come from the protoCore 3.6.2 code
  (`headers/proto_internal.h`, `core/ProtoObject.cpp`), not from the
  documentation. Where the documentation says otherwise, the code is right
  ("What we found" slide).
- What is published and what is a proposal are named differently: the state
  modifiers shipped in 0.17.0; value classes are a proposal for 0.18.0.

Before starting: `protost --version` must say `protoST 0.17.3`; terminal with
a large font in `docs/talks/2026-12-17-fas/en/exercises`; `./verify.sh` run
once that morning.

---

## 0:00 — Opening (10 min · slides 1 to 6)

- **The bet (slide 3).** If every value is immutable, shared state stops
  breaking and real parallelism becomes cheap to reason about. It is a bet,
  not a conclusion: I am here to have it criticized.
- **What it is and what it is not (4).** Your Smalltalk code where Smalltalk
  does not reach today. It is not a better Smalltalk, it does not compete with
  the image and it is not sold on speed. The last row of the table is the
  honest one: interoperation does not work from the installed binaries.
- **Why with you (5).** They know more about contexts, `become:` and live
  environments than I do. Each part ends with open questions.
- **What is new (6).** Five weeks since November: `outer` and the metaclass,
  shared shapes, `fsum:`, two scheduler fixes (S48 and S51) and explicit
  state. All of it driven by a real program, protoBaseST.

## 0:10 — Part I: the object (20 min · slides 7 to 13)

The thread: go down from the 64-bit word to a whole object and see what it
costs to write a variable.

- **The cell (8).** 64 bytes aligned to 64: 16 of header (vtable and the word
  with the mark bit) and 48 of payload, six words. The 64-bit word: 6 bits of
  tag, 4 of immediate type, 54 of value. Say the right number: a 54-bit signed
  SmallInteger, ±2^53 (VM.md says 56; it is wrong).
- **Identity and value (9).** Walk the diagram from left to right: the handle
  with its `mutable_ref`, the shard `ref % 256`, the shard's AVL, the
  immutable state, the shape and the class. Identity never changes; the value
  does. `identityHash` is the handle's address because the GC does not move.
- **The shape (10).** All the instances of a class share one ProtoShape,
  because `new` clones a template. Since protoCore 3.6.2, anyone who adds the
  same names in the same order also shares it, through the transition table.
  The per-thread cache is by (shape, name).
- **The value tree (11).** Up to 4 variables, in the cell; after that, 4 roots
  of a tree of leaves of 6. Capacity 4·6^d. Ask the room how many instance
  variables their classes have.
- **Writing (12).** New state, shard path, CAS; if it fails, retry. The
  diagram: orange is new, gray is shared or garbage.
- **Guarantees (13).** No write breaks, but `n := n + 1` loses increments.
  Exercise 2 measures it in the lab.

## 0:30 — Part II: the collections (15 min · slides 14 to 22)

The thread: if I know what structure is underneath, can I predict the cost of
each message?

- **The map (15).** Each collection is a mutable object that holds a
  persistent value (the holder pattern). String and Symbol do not: they are
  the value itself.
- **RRB (16) and what was measured (17).** Width 6, open tail, up to 5
  elements inline. Reading does not allocate; `at:put:` copies a path. The orange
  row of the table is the before: with 0.17.2 one insertion took 75 ms; with
  0.17.3, 10,000 take 8 ms. Tell it briefly: it comes back on slide 22.
- **Two paths (18).** `at:put:` copies the list's path and the object's path.
  That is why `copy` is O(1) and why two concurrent `at:put:` can lose one.
- **Ropes (19).** Up to 6 bytes, the string is the word: `#foo == 'foo'`.
  Longer, an AVL rope with 36-byte leaves; `,` creates a node.
- **Dictionaries (20).** An AVL indexed by hash, with buckets of pairs; hash
  and `=` run in Smalltalk before entering the core.
- **What is perennial (21).** Symbols, interned tuples, interned shapes:
  forever, on purpose. `ByteArray`: the only structure that writes in place.
- **What we found (22).** Three findings from preparing the talk: O(n)
  insertion in the kernel, a `Dictionary` that publishes twice and
  documentation that lags behind. They are already fixed in 0.17.3 (#39 to
  #41); the message is that there are surely more, and finding the next one
  is the best first contribution.

## 0:45 — Part III: the collector (10 min · slides 23 to 28)

- Mark-sweep that does not move; the pause only takes roots (24).
- No write barrier (25): with the structures in view it explains itself. If
  every field is fixed when the cell is built, the marker never sees an object
  change underneath it, and all the mutability is 256 roots.
- What was measured (26): the pause is short, the quorum wait is not.
- The decisions (27) and the questions (28). Let the discussion run; if it
  goes long, cut the lab.

## 0:55 — Lab 1 (15 min · slide 29)

Exercises 1, 11 and 2, in that order. Before 11, ask for a prediction of how
long **one** insertion in the middle takes. With 0.17.3, under a
microsecond; if someone brought 0.17.2, have them run it: 75 ms.

## 1:10 — Part IV: the VM and the actors (20 min · slides 30 to 42)

This is the material of the November workshop, brought up to date. If time is
short, go quickly through exceptions (35) and missing things (36) and leave
time for actors (37), wait (38) and the buried actor (39).

- A file is a compilation unit; declaring is sending (31).
- The same loop, inlined and as a block (32): the second publishes one version
  per iteration, which is part I seen from the bytecode.
- No inline caches (33): the cache belongs to protoCore, by shape.
- IVAR_GROUP (34): a run of assignments is published at once.
- Actors, wait, the buried actor, the three tools and how far it scales (37 to
  41). On 41, say that it is an order of magnitude, not a curve.

## 1:30 — Lab 2 (10 min · slide 43)

Exercises 8 and 10. Number 10 with `PROTOST_WORKERS` = 1, 2, 4 and the
default.

## 1:40 — Direction: explicit state (8 min · slides 44 to 48)

- What was published in 0.17.0: `constant`, `writeOnce`, `atomic`,
  `update:with:` and `compareAndSet:from:to:` (45).
- What is proposed for 0.18.0: value classes, which are born complete (46).
- One single pattern (47): snapshot, computation without effects, conditional
  publication, retry. It is the bridge to protoBaseST.
- The questions (48): if there is little time, only number 1, the one about
  names.

## 1:48 — What I do not know and where to get involved (4 min · slides 49 and 50)

Read the list of what I do not know without softening it. The table of open
lines starts with the collections: it is the easiest door.

## 1:52 — A preview: protoBaseST (6 min · slides 51 to 53)

- It is a preview, not a summary. Three facts (52): the same bytes on disk as
  `proto_db`, the commit is today's pattern, and a cluster, indexes and vector
  search. Give the honest figure: 3.5 to 35 times slower than `proto_db`.
- Close with the title question (53) and leave it open. If they ask for
  details, write them down: they are the script of the next talk.

## 1:58 — Questions (slide 54)

The appendix (55 onwards) is for answering with the detail at hand:
interoperation, the cost of shapes, the heap, threads, UMD, the encoding, the
frame, captures, super, non-local return, the deadlock, single-thread
performance and the part of explicit state that did not make it in.
