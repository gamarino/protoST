# Hard questions — honest answers (FAST, December 17, 2026)

Each answer says what is verified and where. If the answer is "we do not
know" or "it does not work yet", it says so. References to protoCore are to
version 3.6.2; those to protoST, to 0.17.4.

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
what it costs in CPython (CHANGELOG 0.10.0, not re-measured).

**What about `thisContext`? `become:`?**
Neither exists. Frames are ranges of slots, not objects; the actors' yield
already serializes frames into objects (`snapshotFrames`), which is a
precedent. A `become:` of a value is impossible by the model; one of a mutable
identity could be done by changing the table entry, and nobody has tried.

**How far does it scale?**
Primes up to 120,000 in 12 actors: 3.7 to 3.8 times one thread with 8 workers,
on a loaded 6-core machine (exercise 10, November 23). It is an order of
magnitude, not a curve, and we did not measure beyond 8 cores.

**Is it faster than Pharo, Cuis or VAST?**
We did not measure it. On a single thread it is slower than CPython and has no
JIT. The proposal is not speed: it is that the same code uses several cores
without locks.

**Do value classes exist yet?**
No. They are a proposal for 0.18.0. What shipped in 0.17.0 are the `constant`,
`writeOnce` and `atomic` modifiers, with `update:with:` and
`compareAndSet:from:to:`.

## protoBaseST

**Is protoBaseST a product?**
No: it is a prototype for discussion. It reads and writes the same bytes on
disk as `proto_db` (format 4, verified with its conformance vectors and with
round trips) and is 3.5 to 35 times slower than `proto_db` in every operation
measured (`docs/deviations.md` of protoBaseST). The cluster was tested in a
simulator and with real processes killed with `kill -9`, on a single machine:
it is evidence, not proof.

**Is it a GemStone?**
No. It is in the tradition that GemStone opened (perennial objects,
optimistic transactions), but it is neither a successor nor a clone, and it
does not have its maturity. The rest is a topic for the next talk.
