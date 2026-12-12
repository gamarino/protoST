# Hard questions — honest answers (FAST, December 17, 2026)

Each answer says what is verified and where. If the answer is "we do not
know" or "it does not work yet", it says so. References to protoCore are to
version 3.6.2; those to protoST, to 0.17.5. In protoCore 3.7.0 the internal structures moved: `headers/proto_internal.h` no longer exists and its content is in `core/*/…Internal.h` (`core/base/BaseInternal.h` for the cell and the word, `core/object/ObjectInternal.h`, `core/list/ListInternal.h`, `core/string/StringInternal.h`, `core/keyed/KeyedInternal.h`); `core/ProtoObject.cpp` moved to `core/object/` (the write path is in `core/object/ObjectAttributes.cpp`).

## The structures

**16 bytes of header in every 64-byte cell? That is 25 % lost.**
Yes. The vtable (8 bytes) and the word with the mark bit and the link to the
next cell (8 bytes) are in every cell (`headers/proto_internal.h`,
`class Cell`). What it buys: one virtual dispatch per cell type with no
separate tables, and a sweep that walks chains of cells without an external
bitmap. We did not measure an alternative design with a smaller header, and
we will not say that this one is optimal.

**Why is a Float a whole cell? Is there no NaN-boxing?**
There is not. A `Float` takes a 64-byte cell, of which it uses 8, and every
`Float` result allocates one (`ProtoContext::fromDouble`). The word uses its
low bits for the tag and leaves no room for a double without trimming it. For
numeric programs it is a real cost; the `fsum:` sums exist because protoBaseST
needs them, not because protoST is fast at floating point.

**How many bits does a SmallInteger have?**
54, signed: from −2^53 to 2^53 − 1 (`PROTO_SMALL_INT_MAX` in
`headers/protoCore.h`). `docs/VM.md` says "56 bits": it is wrong, and it is
one of the findings from preparing this talk.

**If every write publishes a new version, how much garbage does a loop that
assigns an instance variable produce?**
For each write: one state cell, plus the value-tree path if the object has
more than 4 attributes, plus the shard's AVL path (O(log n) cells, with n the
number of live mutables in that shard). The superseded versions are garbage.
IVAR_GROUP groups 2 to 16 consecutive assignments into a single publication.
We have no published measurement of bytes allocated per write in a real
program.

**Why is `OrderedCollection add:beforeIndex:` O(n) if the list is a tree?**
In 0.17.2, because it is written in Smalltalk (`lib/kernel/collection.st`) and shifts the
tail with `removeLast` and `addLast:`. protoCore has `insertAt` in O(log n)
(23 cells, 584 ns at 100,000 elements, `docs/LIST_RRB_DESIGN.md`). We
found it on December 3 while preparing this talk, and it is fixed in 0.17.3
(issue #39): it is now a primitive over `insertAt`. Exercise 11 measures it:
75 ms per insertion with 0.17.2; 10,000 insertions in 8 ms with 0.17.3.
Worse than the time: every step publishes a version, so another thread could
see the collection half rebuilt during the insertion.

**Is a `Dictionary` safe across threads?**
Not as a unit. Each `at:put:` publishes a whole new version of the map, so
nobody sees a broken map. But two concurrent `at:put:` can lose one (it is the
`n := n + 1` of part I). In 0.17.2, in addition, the map and the size counter
were published with two separate writes (`setHashedData` in
`collection_prims.cpp`): another thread could see the new map with the old
size. It is fixed in 0.17.3 (issue #40) with one `setAttributes`. To share a dictionary: let an
actor own it, or an `Atom`, or an `atomic` variable.

**Why is `#foo == 'foo'` true? In Pharo it is false.**
Because a string of up to 6 UTF-8 bytes is the word itself: there is no room
left to tell a symbol from an equal string. It is deviation D35, an accident
of the encoding, not a language decision. `#foo class` is `String`. Symbols
longer than 6 bytes are separate objects, in a perennial table.

**Are symbols never freed? And tuples?**
Never. Symbols live in a lock-free process table, with cells outside the GC.
Interned tuples are perennial and their table is a GC root, so their elements
also live forever. That is why they are for constants and keys. It is a
decision with a memory cost that we did not measure in long-running programs.

**Is anything mutable in protoCore?**
Yes, on purpose and in a bounded way: the `ProtoByteBuffer` (`ByteArray`)
writes in place, the MPSC queue of the actor mailboxes, and lazy objects. The
last two have a correctness argument written against the GC with no write
barrier (`docs/GarbageCollector.md`). Sharing a `ByteArray` between actors
without coordinating them is a data race, as in any language.

## The model and the GC

**With no write barrier, how is an object not lost during concurrent
marking?**
Because no field of a cell changes after it is built, and all the mutability
of the process is the 256 roots of the mutables table. The pause copies those
roots (it is snapshot-at-the-beginning) and whatever is allocated afterwards
is young and is not collected in that cycle. The sanctioned exceptions (MPSC
queue and lazy objects) are argued one by one.

**How long does a pause last?**
Up to 0.23 ms per cycle in 41 runs of other runtimes on protoCore; in protoST,
exercise 4, from 0.02 to 0.13 ms and one of 2.7 ms that we cannot explain. But
the pause is not the cost: the quorum wait before the pause reached 21–270 ms.
We do not publish percentiles (p99, p999).

**Why are there no generations?**
There is an implicit young generation per context, but no old generation:
every cycle marks everything live again. An old generation normally needs a
write barrier; doing it without a barrier is one of the open lines.

## The VM, the actors and the language

**Is there a JIT? Inline caches?**
There is no JIT and no inline cache at the send site. The cache is
protoCore's, per thread and by (shape, name). A send costs about three times
what it costs in CPython (CHANGELOG 0.10.0). On whole programs, the
2026-12-12 run gives a geomean 2.56× slower than CPython 3.14, and 1.8–3.9×
without start-up (README, Performance).

**What about `thisContext`? `become:`?**
Neither exists. Frames are ranges of slots, not objects; the actors' yield
already serializes frames into objects (`snapshotFrames`), which is a
precedent. A `become:` of a value is impossible by the model; one of a mutable
identity could be done by changing the table entry, and nobody has tried.

**How far does it scale?**
Primes up to 120,000 in 12 actors: 3.7 to 3.8 times one thread with 8 workers,
on a loaded 6-core machine (exercise 10, November 23). It is an order of
magnitude, not a curve, and we did not measure beyond 8 cores. The README's
`parallel_speedup` benchmark (a different workload, 12 actors) gives 2.07×
with the default pool (2026-12-12): the figure depends on the program.

**Is it faster than Pharo, Cuis or VAST?**
We did not measure it. On a single thread it is slower than CPython and has no
JIT. The proposal is not speed: it is that the same code uses several cores
without locks.

**Do value classes exist yet?**
No. They are a proposal for 0.18.0. What shipped in 0.17.0 are the `constant`,
`writeOnce` and `atomic` modifiers, with `update:with:` and
`compareAndSet:from:to:`.

## protoBaseST

Short answers for the question round. The files cited are in the protoBaseST
repository (`main` at `af49692`, release 0.4.1) unless stated otherwise.
Figures are one machine's, indicative; none was re-measured on protoST 0.17.

**Is protoBaseST a product?**
No: it is a prototype for discussion, slow, incomplete and without outside
review. It is a checkout run with `STPATH=src` on protoST 0.17.0 or later; a
subset of its tests passed on 2026-12-12 on protoST 0.17.5 and protoCore
3.7.0. (`README.md` Status and Requirements; `docs/not-done.md` "The slide")

**Is it a GemStone, or its successor?**
No. It is in the tradition GemStone opened (perennial objects reachable from
roots, optimistic transactions), but it is neither a successor nor a clone.
GemStone is finer in conflicts, richer in indexes and class migration, and
works at another scale. (`docs/tutorial/gemstone.md:5-7, 29, 46-59`)

**Conflicts per object, as in GemStone?**
No: per named root and per mutable cell. Two transactions that read the same
root and write it back conflict even when they change different keys. What
helps: blind-write merges, `PBCountedSet`, one cell per entity, retry.
(`gemstone.md:46-47`; `docs/tutorial/05-transactions-and-conflicts.md:56`)

**Rc classes, object locks?**
There are no object locks and no pessimistic mode. The one lock is the
`flock` of `space.lock`, held only while a version is published.
(`gemstone.md:47-48`; `README.md:81-83`)

**What isolation does it give?**
Snapshot isolation, with the read set (roots and cells) checked at commit.
Serializability is not claimed for 0.4.1. `proto_db` 2.0.0rc5's precondition
model gives it; in protoBaseST it is a proposal with no code.
(`README.md:11`; `docs/proposals/2026-11-24-precondition-concurrency-model.md` §1-2)

**What happens on a conflict?**
`commit` signals `PBConflictError` and the transaction ends; `run:` runs it
again in a fresh transaction (10 retries and a backoff by default, as in
`proto_db`). (`README.md:245-246`; `gemstone.md:42-44`)

**And compared with Soil?**
Both are in-process libraries with snapshot isolation, one global commit
lock and append-only files. Soil detects write-write per object and has a
journal/WAL; protoBaseST detects per root, has no journal and always
`fsync`s; its format is shared with Python. (`docs/tutorial/soil.md:36-57`)

**How slow is it, and why?**
3.5 to 35 times slower than `proto_db` on indexes and queries (0.3.0,
protoST 0.12.0); on vectors (protoST 0.16.0), 1.8 to 12 times against its
pure-Python mode and 443 to 1206 times against its numpy mode for exact
search. It is CPU, not I/O: a small commit cost 53 M instructions against
`proto_db`'s 3.6 M (protoST 0.10.0). Interpreter, node building, encoding.
**Not measured on protoST 0.17.**
(`docs/deviations.md:1080-1084, 1323-1325, 2796-2803`)

**How many commits per second?**
About 22 to 33 small commits per second on a loaded machine; 42 per second
with no index over 600 records, 6.3 with three. A three-member cluster does
half of what one process does, a third on one hot key.
(`gemstone.md:59`; `deviations.md:1326-1328`; `README.md:37-39`)

**Is the cluster safe?**
A majority lease with numbered terms (Paxos phase 1) and a commit point
accepted by a majority; fencing is the term, plus a compare-and-swap at the
storage; a drift margin of 2/3 of the lease; timers decide liveness only.
Tested with a seeded simulator with planted defects, a timer audit (81 parts,
0 violations) and real processes killed with `kill -9`. **Evidence, not
proof**: one machine, at most five members, never hours; the pause test
(`kill -STOP`) is **not done**.
(`docs/tutorial/13-cluster-concepts.md:47-64, 161-189, 413`; `not-done.md:107-124, 145`)

**Does it run on several hosts?**
No: one shared directory only; Phase D (tiered storage) is **not done**, and
it was never tested on a network file system. (`not-done.md:13-17, 123, 138`)

**Network security?**
No TLS; an optional HMAC authenticates, it does not encrypt. Trusted
networks only. (`not-done.md:15, 141, 158`)

**Does it interoperate with Python?**
Yes, with `proto_db` up to 2.0.0rc4: one directory, identical dumps, 27
concurrent-commit scenarios across the two languages. Not with rc5:
`proto_db` 2.0.0rc5 publishes version-7 roots and protoBaseST refuses to open
such a space (checked on 2026-12-12). No mixed clusters.
(`README.md:21-25`; `not-done.md:52-59, 140`; proposal §6)

**How does it persist?**
`proto_db`'s format 4: append-only segments and a `space.root` replaced by an
atomic rename; always `fsync`, no journal (a crash leaves bytes nobody
reads). Every version stays readable for ever.
(`soil.md:48-50`; `README.md:79`; `not-done.md:101`)

**Garbage collection, compaction, backups?**
**Not done**: every version is kept for ever, by design; there is no
compaction and no backup tool. (`gemstone.md:55`; `soil.md:57`)

**Class migration?**
**Not done**: no class versions and no migration; records are recognised by
their registered type name. (`gemstone.md:50`; `README.md:75`)

**Surprises for someone coming from Pharo?**
`add:`, `remove:` and `removeAt:` answer a new collection and leave the
receiver unchanged; `PBList` is zero-based. That is the price of sharing
names and format with `proto_db`. (`README.md:85-116`)

**What is missing?**
hnsw search (refused), `proto_db`'s formats 5 to 7, IANA time zones, writes
to `RepeatedKeysDictionary`, portable pager tokens, GroupBy and Join,
Windows, and outside review. (`not-done.md:10-43, 125-126`)

**Did it help protoST?**
Yes: it found S48 (the buried actor, appendix) and the race in closing one
stream from two threads (protoST#24, protoIO#4). (`not-done.md:160, 165-201`)
