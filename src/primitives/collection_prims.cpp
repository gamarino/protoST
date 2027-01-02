// Track 2, slice a (COL-a): the collection foundation.
//
// Implements the concrete `Array` base operations and the shared, derived
// iteration protocol bound on the abstract `Collection` prototype. The
// abstract prototypes (`Collection`, `SequenceableCollection`,
// `HashedCollection`) and `Array` itself are installed by Bootstrap; this
// file binds the primitives onto them.
//
// Representation — the mutable-holder pattern (from protoPython):
//
//   An `Array` instance is a mutable `ProtoObject` (a `newChild` of the
//   `Array` prototype) whose `__data__` attribute holds an immutable protoCore
//   `ProtoList` (wrapped as a `ProtoObject` via `asList`/`asObject`). protoCore
//   collections are immutable / structural-sharing; a mutation (`at:put:`)
//   replaces `__data__` with the new snapshot the protoCore mutator returns —
//   copy-on-write, O(log n), no per-element rewrite.
//
// Indexing — 1-based (Smalltalk convention). `at: 1` is the first element;
// the C++/protoCore `ProtoList` is 0-based, so every `at:` / `at:put:` /
// error message converts once at the boundary.
//
// Base operations vs. derived protocol:
//   * Base operations (`size`, `at:`, `at:put:`, `do:`, class-side `new:` /
//     `withAll:`) are C++ primitives, thin over the backing `ProtoList`,
//     bound on the `Array` prototype.
//   * The derived protocol (`collect:`, `select:`, `reject:`, `detect:`,
//     `detect:ifNone:`, `inject:into:`, `do:separatedBy:`, `count:`,
//     `anySatisfy:`, `allSatisfy:`, `,`, `asArray`, `isEmpty`, `notEmpty`,
//     `size`, `species`) is written once, bound on `Collection`, inherited by
//     every collection. It is built on the `forEachElement` helper plus the
//     user block. `forEachElement` dispatches on the receiver's collection
//     kind — for COL-a only `Array` is concrete; COL-b..e (OrderedCollection,
//     Set, Bag, Dictionary, Interval) extend the dispatch.
//
// Errors — `at:` out of range and `detect:` with no match throw a
// `std::runtime_error`. The engine wraps every primitive call in
// `translateNativeException`, which turns that into a catchable protoST
// `Error`, so `[ ... ] on: Error do: [ ... ]` guards it (Track 1).

#include "protoST/STRuntime.h"
#include "runtime/NativeError.h"
#include "runtime/ClassedErrorSignal.h"
#include "runtime/ExecutionEngine.h"
#include "runtime/BlockCode.h"
#include "runtime/BytecodeModule.h"
#include "protoST/primitives.h"
#include "primitives/CollectionSupport.h"
#include "primitives/FractionSupport.h"
#include "primitives/IndexArg.h"
#include "primitives/state_prims.h"
#include "debugger/DebuggerRuntime.h"
#include "runtime/Bootstrap.h"
#include "runtime/InstanceTemplate.h"
#include "runtime/ConstantConstructor.h"
#include "runtime/TransientPin.h"
#include "runtime/ValueClass.h"
#include "modules/STModuleProvider.h"
#include "protoCore.h"

#include <atomic>
#include <cstring>
#include <stdexcept>
#include <string>
#include <bit>
#include <new>
#include <utility>
#include <algorithm>
#include <vector>
#include <cstdint>
#include <functional>

namespace protoST {

// invokeBlock — defined in block_prims.cpp. Runs a BlockClosure synchronously
// in a nested ExecutionEngine with the supplied arguments.
const proto::ProtoObject* invokeBlock(STRuntime& rt, proto::ProtoContext* ctx,
                                       const proto::ProtoObject* block,
                                       const proto::ProtoObject* const* args, int argc);
// Defined in object_prims.cpp: the hash of a native number (`hash`).
long long numericHash(proto::ProtoContext* ctx, const proto::ProtoObject* r);
// Defined in object_prims.cpp: run a method by name, as a send does.
const proto::ProtoObject* sendDynamic(STRuntime& rt, proto::ProtoContext* ctx,
                                      const proto::ProtoObject* recv,
                                      const proto::ProtoString* selector,
                                      const proto::ProtoObject* const* args, int argc,
                                      bool* understood);

namespace {

// Attribute keys. protoCore interns symbols per ProtoSpace, so a
// function-local static would bind to the first runtime's space and dangle
// for every later STRuntime; each key is the one the runtime interned at
// bootstrap (Bootstrap::sym). Interning it on every call instead cost a
// symbol-table probe per collection access (0.10.0).
const proto::ProtoString* dataKey(STRuntime& rt) {
    return rt.bootstrap().sym.data;
}

// The selector of `Array with:...` taking `argc` arguments.
std::string withSelector(int argc) {
    std::string sel;
    for (int i = 0; i < argc; ++i) sel += "with:";
    return sel;
}

// A class-side constructor bound on a built-in collection class also serves
// its user subclasses (`OrderedCollection subclass: #Stack`, then
// `Stack new`). The primitive builds a built-in instance; when the receiver is
// a user subclass, the result is re-made as a child of that class with the
// same own attributes (the backing data), and receives `initialize`, as `new`
// sends it for every other class.
// A user subclass with constants then gets the end-of-construction check
// (M13, explicit-state spec §6.2) naming `selector`, as `new` and the
// generated constructor run it; it answers nothing (nil) when a constant is
// unset.
} // namespace (the definitions below are exported through CollectionSupport.h)

const proto::ProtoObject* instantiateAs(STRuntime& rt, proto::ProtoContext* ctx,
                                        const proto::ProtoObject* cls,
                                        const proto::ProtoObject* base,
                                        const proto::ProtoObject* inst,
                                        const std::string& selector) {
    if (!cls || cls == base || cls == PROTO_NONE || !inst) return inst;
    const proto::ProtoObject* own =
        cls->getOwnAttributeDirect(ctx, rt.bootstrap().sym.className);
    if (!own || own == PROTO_NONE) return inst;
    // A value class is made only by its generated constructor (V5, addendum
    // A8), never by a kernel class-side constructor it reaches.
    if (isValueClass(rt, ctx, cls))
        throw ClassedErrorSignal("Error", valueInstantiationRefusalText(rt, ctx, cls));
    TransientPin pinInst(ctx, inst);
    // An instance of the user subclass, from its instance template
    // (InstanceTemplate.h), carrying the built-in instance's attributes.
    const proto::ProtoObject* out = newInstance(rt, ctx, cls);
    TransientPin pinOut(ctx, out);
    struct Sink { const proto::ProtoObject* out; };
    Sink sink{out};
    inst->processOwnAttributes(ctx, &sink,
        [](proto::ProtoContext* c, void* self, const proto::ProtoString* key,
           const proto::ProtoObject* value) {
            static_cast<Sink*>(self)->out->setAttribute(c, key, value);
        });
    bool understood = false;
    sendDynamic(rt, ctx, out, rt.bootstrap().sym.initialize,
                nullptr, 0, &understood);
    if (cls->getAttribute(ctx, rt.bootstrap().sym.hasConstants) == PROTO_TRUE)
        return checkConstantsSet(rt, ctx, cls, out, selector);
    return out;
}

namespace {

// The same, with the key the runtime interned at bootstrap (Bootstrap::sym):
// the hot primitives (at:, at:put:, size, new:) have the runtime at hand and
// skip interning "__data__" on every call (0.10.0; the interning was a sixth
// of `anArray at: i`).
const proto::ProtoList* arrayData(STRuntime& rt, proto::ProtoContext* ctx,
                                  const proto::ProtoObject* arr) {
    const proto::ProtoObject* d =
        arr ? arr->getAttribute(ctx, rt.bootstrap().sym.data) : nullptr;
    if (!d || d == PROTO_NONE) return ctx->newList();
    const proto::ProtoList* l = d->asList(ctx);
    return l ? l : ctx->newList();
}

// The backing ProtoList of any list-backed collection instance — `Array` and
// `OrderedCollection` share the exact same `__data__` representation.
const proto::ProtoList* listData(STRuntime& rt, proto::ProtoContext* ctx,
                                 const proto::ProtoObject* coll) {
    return arrayData(rt, ctx, coll);
}

// --- Hashed collections: Set and Dictionary over protoCore's ProtoMap ------
//
// **D32 decision (2026-09-24).** `LANGUAGE.md` §9.6-9.8 never said which
// equality decides membership in a hashed collection, and the three hashed
// collections disagreed: a `Bag` compared with `=`, a `Set` with protoCore's
// hash, and a `Dictionary` bucketed by protoCore's hash and only then compared
// with `=` inside the bucket. The decision taken is the first of the three
// options D32 listed: **the language's `=`, with identity as a fast path,
// decides membership everywhere, and the hash is numeric-aware so that equal
// numbers of different kinds share a bucket.** So a `Set` holding `1` includes
// `1.0` (because `1 = 1.0`), a `Dictionary` keyed by `1` answers for `1.0`, and
// a `Bag` is unchanged because that is already what it did. A NaN is equal to
// nothing, itself included (D31), so it is found only by identity: a `Set` that
// holds one NaN does NOT include a different NaN object, which is the opposite
// of the old hash-only behaviour and is what `Float nan = Float nan` being
// false requires. The argument and the cost of reversing it are in
// docs/STATUS.md, marked [agent, pending review].
//
// **Representation.** Both `Set` and `Dictionary` keep a protoCore `ProtoMap`
// under `__data__` and reach it only through protoCore's hashed-collection
// helper (`hashedPut` / `hashedGet` / `hashedRemove` / `hashedForEach`), which
// takes the language's semantics as a `KeySemantics`. A `Set` is the
// degenerate map that stores each element under itself. That is the "one
// mechanism" this migration exists for: one hash, one equality, one collision
// policy, shared with protoScala and protoClojure, instead of a ProtoSet here
// and a hand-rolled hash-to-bucket ProtoSparseList there.
//
// The two kinds are told apart by PROTOTYPE, not by the shape of `__data__`,
// because the shape is now the same for both.

// The number of entries, kept in `__size__`.
//
// It is stored rather than counted because `ProtoMap::getSize` counts SLOTS,
// and one slot holds every key whose hash collides. The two numbers agree
// until they do not, and a `size` that is silently wrong only when a hash
// collides is precisely the kind of defect a black-box test cannot see -- the
// language cannot tell a collision from a non-collision. `test_collections.cpp`
// therefore checks the stored count against a recount over forced collisions.
const proto::ProtoString* sizeKey(STRuntime& rt) {
    return rt.bootstrap().sym.size;
}

// protoST's equality for hashed membership: identity first, then the
// language's `=`.
//
// Identity first is what makes a NaN findable at all: `partialCompare` reports
// a NaN as unordered with everything including itself (IEEE 754, D31), so a
// value-only comparison could never find a NaN that is in the collection. This
// is the same predicate `indexOfEqual` uses for `Bag` and `OrderedCollection`,
// which is how all four collections come to agree.
// A heap object whose class may define = and hash: anything but a number, a
// string or symbol, a character, a Boolean or nil. For these the hashed
// collections send = and hash, so a class's own equality decides membership
// (it used to be identity for every object that was not a primitive value).
STRuntime* runtimeForUserEquality(proto::ProtoContext* ctx, const proto::ProtoObject* o) {
    if (!o || o == PROTO_NONE || o == PROTO_TRUE || o == PROTO_FALSE) return nullptr;
    if (o->isInteger(ctx) || o->isDouble(ctx) || o->asString(ctx)) return nullptr;
    STRuntime* rt = stRuntimeForSpace(ctx->space);
    if (!rt || isCharacterValue(ctx, o)) return nullptr;
    return rt;
}

bool stKeyEquals(proto::ProtoContext* ctx, const proto::ProtoObject* a,
                 const proto::ProtoObject* b) {
    if (a == b) return true;
    if (!a) a = PROTO_NONE;
    if (!b) return false;
    if (STRuntime* rt = runtimeForUserEquality(ctx, a)) {
        bool understood = false;
        const proto::ProtoObject* args1[1] = { b };
        const proto::ProtoObject* r = sendDynamic(
            *rt, ctx, a, rt->bootstrap().sym.equal, args1, 1, &understood);
        if (understood) return r == PROTO_TRUE;
    }
    // A native key against an object with its own =, such as a Float against
    // an equal Fraction: ask that object (= is symmetric).
    if (STRuntime* rt = runtimeForUserEquality(ctx, b)) {
        bool understood = false;
        const proto::ProtoObject* args1[1] = { a };
        const proto::ProtoObject* r = sendDynamic(
            *rt, ctx, b, rt->bootstrap().sym.equal, args1, 1, &understood);
        if (understood) return r == PROTO_TRUE;
    }
    return a->partialCompare(ctx, b) == 0;
}

// Canonical hash for any object used as a hashed-collection key.
//
// Strings route through the symbol table (2026-05-24): protoCore's ProtoString
// hash is structural for ropes, so a `'memb' , 'ers'` rope and a `'members'`
// leaf are byte-equal and `=`, yet hash differently. Interning collapses equal
// content to one canonical symbol whose pointer is the hash. Numbers take the
// numeric path above. Everything else keeps its own hash protocol, which for a
// plain object is identity -- and identity is what `=` means for it.
// The slot word of a hash value. protoCore keys a slot by the low 54 bits of
// the word, and a numeric hash (CPython's, R3) keeps the fraction bits of a
// dyadic Float in its high bits -- 0.5 hashes to 2^60, 1.25 to 1 + 2^59 --
// so every Float with few fraction bits would share the slot of its integer
// part, and a combined hash of such values (a Point, an Array) would collapse
// the same way. The bits above the slot's 54 are therefore folded into it,
// multiplied by a large odd constant (Fibonacci hashing) so that each of
// their values moves the slot far from small integers; only the bucket
// changes, never the value `hash` answers. A hash below 2^54 (every
// SmallInteger, every symbol's address) keeps its slot word unchanged: a full
// mix of the word would scatter consecutive integer keys over the map and
// cost them their locality (200,000 integer keys took 50 % more cycles with
// splitmix64's finalizer, the first version of this fold).
static proto::proto_ulong slotWord(std::uint64_t h) {
    const std::uint64_t high = h >> 54;
    return static_cast<proto::proto_ulong>(h ^ ((high * 0x9E3779B97F4A7C15ULL) >> 10));
}

proto::proto_ulong stKeyHash(proto::ProtoContext* ctx, const proto::ProtoObject* key) {
    if (!key || key == PROTO_NONE) return 0;
    if (key->isString(ctx)) {
        const proto::ProtoString* s = key->asString(ctx);
        if (s && !s->isSymbol()) {
            // Materialise once and intern. Rope strings cost an O(N) byte walk
            // on this path; an equal-content key then hits the symbol-table
            // cache in O(1) pointer-compare.
            std::string utf8 = s->toStdString(ctx);
            const proto::ProtoString* sym =
                proto::ProtoString::createSymbol(ctx, utf8);
            return reinterpret_cast<proto::proto_ulong>(sym);
        }
        if (s && s->isSymbol()) {
            return reinterpret_cast<proto::proto_ulong>(s);
        }
    }
    // A number takes the numeric hash (CPython's, R3): equal numbers of any
    // kind hash alike, and a Fraction or a Decimal, whose `hash` computes the
    // same function in the kernel, lands in the same slot as an equal native
    // number. A NaN hashes by identity, the only way one is ever found.
    if (key->isInteger(ctx) || key->isDouble(ctx))
        return slotWord(static_cast<std::uint64_t>(numericHash(ctx, key)));
    if (STRuntime* rt = runtimeForUserEquality(ctx, key)) {
        bool understood = false;
        const proto::ProtoObject* h = sendDynamic(
            *rt, ctx, key, rt->bootstrap().sym.hash, nullptr, 0, &understood);
        // Any Integer is a usable hash, negative ones included (the numeric
        // hash of a negative number is negative). A LargeInteger is reduced
        // as the hash of that Integer, so equal hashes stay equal.
        if (understood && h && h->isInteger(ctx))
            return slotWord(static_cast<std::uint64_t>(
                proto::isSmallInt(h) ? h->asLong(ctx) : numericHash(ctx, h)));
    }
    return key->getHash(ctx);
}

// Every key takes the helper's value-equality path.
//
// Answering true for some keys would put them in a slot of their own, keyed by
// the key object's own word, and `=` would never be consulted for them. protoST
// has one equality for every object -- `Object>>=` is identity, and a class
// that overrides `=` means it -- so classifying keys would only introduce a
// second, invisible rule.
bool stIsIdentityKey(proto::ProtoContext*, const proto::ProtoObject*) {
    return false;
}

} // namespace (the definitions below are exported through CollectionSupport.h)

const proto::KeySemantics& stKeySemantics() {
    // Function pointers only: no ProtoSpace-bound state, so a static is safe
    // here where a cached symbol would not be (deviation D2).
    static const proto::KeySemantics semantics{
        stIsIdentityKey, stKeyHash, stKeyEquals};
    return semantics;
}

namespace {

// The backing ProtoMap of a Set or Dictionary instance. A missing or nil
// `__data__` yields a fresh empty map -- defensive, like arrayData.
const proto::ProtoMap* mapData(STRuntime& rt, proto::ProtoContext* ctx,
                               const proto::ProtoObject* coll) {
    const proto::ProtoObject* d =
        coll ? coll->getAttribute(ctx, dataKey(rt)) : nullptr;
    if (!d || d == PROTO_NONE) return ctx->newMap();
    const proto::ProtoMap* m = d->asMap(ctx);
    return m ? m : ctx->newMap();
}

long long hashedSize(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* coll) {
    const proto::ProtoObject* n =
        coll ? coll->getAttribute(ctx, sizeKey(rt)) : nullptr;
    if (!n || n == PROTO_NONE) return 0;
    return n->asLong(ctx);
}

// The single write point for both hashed collections: the new map and the new
// entry count are published together, so no mutator can update one and forget
// the other.
} // namespace (the definitions below are exported through CollectionSupport.h)

void setHashedData(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* coll,
                   const proto::ProtoMap* updated, long long size, const char* selector) {
    TransientPin pinUpdated(
        ctx, reinterpret_cast<const proto::ProtoObject*>(updated));
    const proto::ProtoObject* sizeVal = ctx->fromLong(size);
    TransientPin pinSize(ctx, sizeVal);
    // One setAttributes: one snapshot, one compare-and-swap, so no reader
    // sees the new map with the old count (#40).
    const proto::ProtoString* names[2] = {dataKey(rt), sizeKey(rt)};
    const proto::ProtoObject* values[2] = {updated->asObject(ctx), sizeVal};
    // An immutable receiver answers another object: the write is refused,
    // never lost silently (addendum §5.3, D-m).
    if (coll->setAttributes(ctx, 2, names, values) != coll)
        refuseImmutableCollectionWrite(rt, ctx, coll, selector);
}

namespace {

// True when `obj` descends from `target`, stopping at protoST's Object root
// (the protoCore prototypes above it have a self-referential root, so an
// unbounded walk would spin -- the same bound speciesProtoOf uses).
bool descendsFrom(proto::ProtoContext* ctx, const proto::ProtoObject* obj,
                  const proto::ProtoObject* target,
                  const proto::ProtoObject* objectProto) {
    const proto::ProtoObject* prev = nullptr;
    for (const proto::ProtoObject* p = obj; p && p != PROTO_NONE && p != prev;
         prev = p, p = p->getPrototype(ctx)) {
        if (p == target) return true;
        if (p == objectProto) break;
    }
    return false;
}

} // namespace (the definitions below are exported through CollectionSupport.h)

bool isClassObject(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* obj) {
    if (!obj || !proto::ProtoObject::isCellPointer(obj) || obj->isInteger(ctx) || obj->isFloat(ctx))
        return false;
    const proto::ProtoObject* own = obj->getOwnAttributeDirect(ctx, rt.bootstrap().sym.className);
    return own && own != PROTO_NONE;
}

// True when `obj` is a `Set` instance (or a Set subclass instance); the class
// object is not one.

bool isSetBacked(STRuntime& rt, proto::ProtoContext* ctx,
                 const proto::ProtoObject* obj) {
    if (!obj) return false;
    return descendsFrom(ctx, obj, rt.bootstrap().setProto, rt.bootstrap().objectProto)
        && !isClassObject(rt, ctx, obj);
}

// True when `obj` is a `Dictionary` instance (or a Dictionary subclass one),
// not the class object.
bool isDictBacked(STRuntime& rt, proto::ProtoContext* ctx,
                  const proto::ProtoObject* obj) {
    if (!obj) return false;
    return descendsFrom(ctx, obj, rt.bootstrap().dictionaryProto, rt.bootstrap().objectProto)
        && !isClassObject(rt, ctx, obj);
}

namespace {

using HashedEntry = std::pair<const proto::ProtoObject*, const proto::ProtoObject*>;

void collectHashedEntry(proto::ProtoContext*, void* self,
                        const proto::ProtoObject* k, const proto::ProtoObject* v) {
    static_cast<std::vector<HashedEntry>*>(self)->emplace_back(
        k ? k : PROTO_NONE, v ? v : PROTO_NONE);
}

// A snapshot of a hashed collection's entries, in protoCore's ascending
// slot-hash order.
//
// It is a snapshot, and a vector rather than a live walk, for two reasons: the
// helper's iteration takes a C callback and cannot stop early, and the caller
// runs user blocks that may mutate the receiver. Both the old ProtoSet and the
// old ProtoSparseList walks iterated a captured immutable version too, so the
// observable rule is unchanged: iteration sees the collection as it was when
// iteration began. The map is pinned for the walk, because the caller's own
// reference to it is a C++ local.
//
// The ENTRIES, however, outlive this call: they are raw pointers into the
// snapshot map, which stays alive only while something references it, and a
// block that replaces the receiver's `__data__` drops the last reference. So
// the function answers the snapshot map, and the caller keeps it pinned
// (TransientPin) for as long as it uses `out`.
const proto::ProtoObject* hashedEntries(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* coll,
                   std::vector<HashedEntry>& out) {
    const proto::ProtoMap* data = mapData(rt, ctx, coll);
    TransientPin pinData(
        ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    out.reserve(static_cast<size_t>(data->getSize(ctx)));
    proto::hashedForEach(ctx, data, &out, collectHashedEntry);
    return reinterpret_cast<const proto::ProtoObject*>(data);
}

// True when `obj` is a list-backed collection instance — it carries `__data__`
// reachable through the prototype chain holding a ProtoList. `Array`,
// `OrderedCollection` and `Bag` all answer true, so forEachElement's single
// ProtoList arm covers them. A `Set` or `Dictionary` instance also carries
// `__data__`, but holding a ProtoMap — so this checks the backing IS a
// ProtoList. (The two hashed kinds are told apart from each other by
// prototype, because their backings are now the same shape.)
//
// `Bag` is intentionally ProtoList-backed (one slot per occurrence) rather
// than ProtoMultiset-backed: protoCore's ProtoMultiset counts occurrences of a
// POINTER (since protoCore 3.5.0 it keeps the elements and its iterator returns
// them; through 3.4.0 it kept only element->count keyed by the hash), while a
// Bag counts objects that are equal under Smalltalk's `=`. A ProtoList of
// occurrences, compared with `indexOfEqual`, gives correct `do:` /
// `occurrencesOf:` / derived-protocol behaviour. `species` still resolves `Bag` by prototype identity, so a Bag's
// `collect:`/`select:` still yields a Bag.
//
// An instance of one of those three classes (or of a subclass) whose
// `__data__` was never set is list-backed too, and empty: `basicNew` makes
// such an instance (`Array basicNew`, the `SortedCollection` that
// `sortBlock:` builds), and `arrayData` already reads an absent store as the
// empty list for `size`, `at:` and `isEmpty`. Before 0.14.0 (S42) only the
// store made an object list-backed, so iterating a storeless instance took the
// user-collection path of forEachElement, whose `do:` is the native `do:`
// itself, and recursed until the stack depth was exceeded. The class is read
// only when the store is absent, so a filled collection costs nothing more.
// A class object is not an instance, so it is never list-backed (S53).
} // namespace (the definitions below are exported through CollectionSupport.h)

bool isListBacked(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* obj) {
    if (!obj) return false;
    const proto::ProtoObject* d = obj->getAttribute(ctx, dataKey(rt));
    if (d && d != PROTO_NONE) return d->asList(ctx) != nullptr;
    if (isClassObject(rt, ctx, obj)) return false;
    const Bootstrap& b = rt.bootstrap();
    return descendsFrom(ctx, obj, b.arrayProto, b.objectProto)
        || descendsFrom(ctx, obj, b.orderedCollectionProto, b.objectProto)
        || descendsFrom(ctx, obj, b.bagProto, b.objectProto);
}

// Replace a list-backed collection's `__data__` with a fresh snapshot. Every
// mutator (`add:`, `at:put:`, `removeFirst`, …) ends here. The new list is
// pinned across the key interning + setAttribute, both of which allocate.
void setData(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* coll,
             const proto::ProtoList* updated, const char* selector) {
    TransientPin pinUpdated(
        ctx, reinterpret_cast<const proto::ProtoObject*>(updated));
    // An immutable receiver answers another object: the write is refused,
    // never lost silently (addendum §5.3, D-m).
    if (const_cast<proto::ProtoObject*>(coll)->setAttribute(
            ctx, dataKey(rt), updated->asObject(ctx)) != coll)
        refuseImmutableCollectionWrite(rt, ctx, coll, selector);
}

namespace {

// --- Interval backing — a LAZY collection (no `__data__`) ------------------
//
// Track 2 slice e (COL-e): an `Interval` (`1 to: 10 [by: 2]`) does NOT store
// its elements. An instance is an immutable child of `intervalProto` carrying
// three integer attributes — `start`, `stop`, `step` — and computes each
// element on demand. There is no `__data__`; iteration strides from `start`
// by `step` while not past `stop`.

const proto::ProtoString* intervalStartKey(STRuntime& rt) {
    return rt.bootstrap().sym.intervalStart;
}
const proto::ProtoString* intervalStopKey(STRuntime& rt) {
    return rt.bootstrap().sym.intervalStop;
}
const proto::ProtoString* intervalStepKey(STRuntime& rt) {
    return rt.bootstrap().sym.intervalStep;
}

// Read one integer Interval bound; a missing/nil attribute defaults to `dflt`.
long long intervalAttr(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* iv,
                        const proto::ProtoString* key, long long dflt) {
    const proto::ProtoObject* v = iv ? iv->getAttribute(ctx, key) : nullptr;
    if (!v || v == PROTO_NONE) return dflt;
    return v->asLong(ctx);
}

// The element count of an Interval. For `step > 0`: max(0, (stop-start)/step+1);
// the analogous count for `step < 0`. Integer arithmetic, never negative.
long long intervalSize(long long start, long long stop, long long step) {
    if (step == 0) return 0;                       // degenerate — empty
    if (step > 0) {
        if (stop < start) return 0;
        return (stop - start) / step + 1;
    }
    if (stop > start) return 0;
    return (start - stop) / (-step) + 1;
}

// True when `obj` descends from `intervalProto` — an `Interval` instance. An
// Interval has no `__data__`, so forEachElement detects it by prototype
// identity rather than by a backing-store probe.
//
// The walk is bounded: it stops at `objectProto`, the root of the protoST
// class tree. Walking past it into the protoCore built-in prototypes is both
// pointless (no Interval lives there) and unsafe — the protoCore root's
// `getPrototype` is self-referential, so an unbounded walk that never matches
// would spin forever. `speciesProtoOf` escapes that only because it always
// finds a concrete collection prototype before reaching the cycle.
bool isIntervalBacked(STRuntime& rt, proto::ProtoContext* ctx,
                      const proto::ProtoObject* obj) {
    const proto::ProtoObject* ivProto  = rt.bootstrap().intervalProto;
    const proto::ProtoObject* objProto = rt.bootstrap().objectProto;
    const proto::ProtoObject* prev     = nullptr;
    for (const proto::ProtoObject* p = obj; p && p != PROTO_NONE && p != prev;
         prev = p, p = p->getPrototype(ctx)) {
        if (p == ivProto) return true;
        if (p == objProto) break;   // reached the protoST root — no Interval above
    }
    return false;
}

// The native `start` bound of an Interval, or nullptr when it carries none:
// the kernel's NumericInterval (an Interval subclass holding its bounds in
// instance variables) has no native bounds, and reading the defaults would
// answer no element. Such an Interval is read by computedIntervalElements.
const proto::ProtoObject* nativeIntervalStart(STRuntime& rt, proto::ProtoContext* ctx,
                                              const proto::ProtoObject* iv) {
    const proto::ProtoObject* start = iv->getAttribute(ctx, intervalStartKey(rt));
    return start == PROTO_NONE ? nullptr : start;
}

// The elements of an Interval without native bounds (Float or Fraction bounds,
// or an empty interval), computed by its own `size` and `at:` into an
// immutable list the caller pins. Answers false for the class object, which
// is no collection, for a receiver whose `size` is not an Integer, and for
// one that does not understand `at:` (a broken subclass), so the caller
// refuses it rather than reading nils.
bool computedIntervalElements(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* iv,
                              const proto::ProtoList*& computed) {
    if (isClassObject(rt, ctx, iv)) return false;
    bool understood = false;
    const proto::ProtoObject* sizeObj = sendDynamic(
        rt, ctx, iv, proto::ProtoString::createSymbol(ctx, "size"), nullptr, 0, &understood);
    if (!understood || !sizeObj || !sizeObj->isInteger(ctx)) return false;
    const long long n = sizeObj->asLong(ctx);
    const proto::ProtoString* atSel = proto::ProtoString::createSymbol(ctx, "at:");
    computed = ctx->newList();
    TransientPin pinComputed(ctx, reinterpret_cast<const proto::ProtoObject*>(computed));
    for (long long i = 1; i <= n; ++i) {
        const proto::ProtoObject* index = ctx->fromLong(i);
        const proto::ProtoObject* e = sendDynamic(rt, ctx, iv, atSel, &index, 1, &understood);
        if (!understood) return false;
        computed = computed->appendLast(ctx, e ? e : PROTO_NONE);
        pinComputed.reset(reinterpret_cast<const proto::ProtoObject*>(computed));
    }
    return true;
}

} // namespace

// --- makeIntervalInstance — the canonical Interval constructor -------------
//
// Builds a fresh lazy Interval: an immutable child of `intervalProto` carrying
// the three integer bounds, written in one setAttributes (addendum §5.5: the
// language cannot write an Interval, so it needs no mutable). No `__data__` —
// elements are computed on demand.
// Exposed (non-anonymous) so `Number>>to:` / `to:by:` can call it.
const proto::ProtoObject* makeIntervalInstance(STRuntime& rt,
                                               proto::ProtoContext* ctx,
                                               long long start,
                                               long long stop,
                                               long long step) {
    // A bound beyond the SmallInteger range is a cell: each stays pinned
    // across the allocations that follow it.
    const proto::ProtoObject* values[3];
    values[0] = ctx->fromLong(start);
    TransientPin pinStart(ctx, values[0]);
    values[1] = ctx->fromLong(stop);
    TransientPin pinStop(ctx, values[1]);
    values[2] = ctx->fromLong(step);
    TransientPin pinStep(ctx, values[2]);
    const proto::ProtoString* keys[3] = {intervalStartKey(rt), intervalStopKey(rt),
                                         intervalStepKey(rt)};
    const proto::ProtoObject* bare =
        rt.bootstrap().intervalProto->newChild(ctx, /*isMutable=*/false);
    TransientPin pinBare(ctx, bare);
    return const_cast<proto::ProtoObject*>(bare)->setAttributes(ctx, 3, keys, values);
}

// The immutable Array over `data`: the Array template with `__data__`
// replaced. The caller pins `data` (setAttribute allocates) and keeps the
// answer reachable. Shared by makeArrayInstance, which clones it, and
// makeImmutableArrayInstance, which answers it; no check or pin of its own,
// so the mutable Array birth keeps its pre-0.20.0 instruction sequence.
namespace {
inline const proto::ProtoObject* arrayFromTemplate(STRuntime& rt, proto::ProtoContext* ctx,
                                                   const proto::ProtoList* data) {
    return rt.bootstrap().arrayTemplate->setAttribute(ctx, rt.bootstrap().sym.data, data->asObject(ctx));
}
} // namespace

// --- makeArrayInstance — the canonical Array constructor -------------------
//
// Builds a fresh Array instance: a mutable child of the `Array` prototype with
// its `__data__` attribute set to `data` (wrapped as a ProtoObject). This is
// the single place an Array is materialised — the MAKE_ARRAY opcode, the
// class-side `new:` / `withAll:`, and every derived primitive that produces a
// new collection all route through here.
//
// Exposed (non-anonymous, declared in ExecutionEngine.cpp) so the MAKE_ARRAY
// opcode handler can call it.
const proto::ProtoObject* makeArrayInstance(STRuntime& rt,
                                            proto::ProtoContext* ctx,
                                            const proto::ProtoList* data) {
    if (!data) data = ctx->newList();
    // Pin the backing list across newChild + the key interning + setAttribute,
    // all of which allocate.
    TransientPin pinData(
        ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    // Built immutable with its data, then made mutable by `clone` (0.10.0).
    // A mutable object's first write publishes a state into protoCore's
    // global mutable table (a path copy of a shard); one born with its
    // attributes has nothing to publish until its first at:put:. The
    // immutable version is the Array template (Bootstrap.h) with `__data__`
    // replaced, so every Array shares the template's parent link and shape;
    // the clone is its sibling: same parents, same attributes.
    const proto::ProtoObject* born = arrayFromTemplate(rt, ctx, data);
    TransientPin pinBorn(ctx, born);
    return born->clone(ctx, /*isMutable=*/true);
}

// --- makeImmutableArrayInstance — a read-only Array (addendum §5.3, C2) -----
//
// The immutable `born` object above, without the clone: an Array (same
// template, so the same parent link and shape) that creates no mutable. The
// MAKE_LITERAL_ARRAY opcode builds every literal array `#(…)` with it. Its
// readers are the Array ones; its writers (at:put:, sort, sort:, any write of
// `__data__`) are refused by the write sites, which compare the answer of the
// write with the receiver (refuseImmutableCollectionWrite).
const proto::ProtoObject* makeImmutableArrayInstance(STRuntime& rt, proto::ProtoContext* ctx,
                                                     const proto::ProtoList* data) {
    if (!data) data = ctx->newList();
    // Pin the backing list across the setAttribute, which allocates.
    TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    return arrayFromTemplate(rt, ctx, data);
}

// --- refuseImmutableCollectionWrite — a write the receiver refused ----------
//
// Cold: reached only after a write site saw protoCore's setAttribute /
// setAttributes answer another object than the receiver (an immutable
// receiver). The text is chosen by the receiver's kind on this path only
// (plan D-m, pre-flight D6): VC4 for an Array (a read-only literal), the
// generic VC1 for a value collection, VC5 for an Association (addendum §7).
// No class test sits on the write path itself, so a mutable instance of any
// subclass keeps writing.
[[noreturn]] void refuseImmutableCollectionWrite(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* receiver, const char* selector) {
    const Bootstrap& b = rt.bootstrap();
    const std::string sel = selector ? selector : "a write";
    if (descendsFrom(ctx, receiver, b.arrayProto, b.objectProto))
        throw ClassedErrorSignal("ModificationForbidden",
            "a literal Array is read-only: " + sel + " cannot change it; send copy for a writable Array");
    const char* valueClass = isValueSequence(rt, ctx, receiver) ? "ValueSequence"
                           : isValueMap(rt, ctx, receiver)      ? "ValueMap"
                           : isValueSet(rt, ctx, receiver)      ? "ValueSet"
                           : nullptr;
    if (valueClass)
        throw ClassedErrorSignal("ModificationForbidden",
            std::string("a ") + valueClass + " is a value: " + sel
            + " cannot change it; build a new one with the with\u2026 messages");
    if (isAssociation(rt, ctx, receiver)) {
        const std::string alternative = sel == "key:" ? "withKey:" : sel == "value:" ? "withValue:" : "->";
        throw ClassedErrorSignal("ModificationForbidden",
            "an Association is a value: " + sel + " cannot change it; answer a new one with " + alternative);
    }
    throw ClassedErrorSignal("ModificationForbidden",
        "this collection is read-only: " + sel + " cannot change it; send copy for a writable one");
}

// --- makeValueSequence — the canonical ValueSequence constructor -----------
//
// A ValueSequence is the `born` object above, from the ValueSequence template
// and without the clone (addendum §4.3): one immutable object over `data`. No
// mutable is made, so no state is ever published into protoCore's global
// mutable table. Every ValueSequence birth (constructors, updates,
// conversions, derived results) routes through here.
const proto::ProtoObject* makeValueSequence(STRuntime& rt, proto::ProtoContext* ctx,
                                            const proto::ProtoList* data) {
    if (!data) data = ctx->newList();
    TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    return rt.bootstrap().valueSequenceTemplate->setAttribute(ctx, rt.bootstrap().sym.data,
                                                              data->asObject(ctx));
}

bool isValueSequence(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* o) {
    if (!o || o == PROTO_NONE || !proto::ProtoObject::isCellPointer(o)) return false;
    const Bootstrap& b = rt.bootstrap();
    return o != b.valueSequenceProto && descendsFrom(ctx, o, b.valueSequenceProto, b.objectProto);
}

// --- makeValueMap / makeValueSet — the canonical hashed value constructors --
//
// A ValueMap or ValueSet is its template (Bootstrap.h) with `__data__` and
// `__size__` replaced in one setAttributes (addendum §4.3): one immutable
// object over the map, which is used only through protoCore's hashed helper
// with stKeySemantics(). No mutable is made. Every birth of either class
// (constructors, updates, conversions, derived results) routes through here.
namespace {
const proto::ProtoObject* makeHashedValue(STRuntime& rt, proto::ProtoContext* ctx,
                                          const proto::ProtoObject* tmpl, const proto::ProtoMap* data,
                                          long long size) {
    if (!data) { data = ctx->newMap(); size = 0; }
    TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    const proto::ProtoObject* sizeVal = ctx->fromLong(size);
    TransientPin pinSize(ctx, sizeVal);
    const proto::ProtoString* names[2] = {dataKey(rt), sizeKey(rt)};
    const proto::ProtoObject* values[2] = {data->asObject(ctx), sizeVal};
    return tmpl->setAttributes(ctx, 2, names, values);
}

// True for an instance (not the class object) of the value collection whose
// class prototype is `cls`. The value collections cannot be subclassed (VC2),
// so an instance's first parent is the class itself.
bool isInstanceOfValueClass(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* o,
                            const proto::ProtoObject* cls) {
    if (!o || o == PROTO_NONE || !proto::ProtoObject::isCellPointer(o)) return false;
    if (o->isInteger(ctx) || o->isFloat(ctx) || o == cls) return false;
    return descendsFrom(ctx, o, cls, rt.bootstrap().objectProto) && !isClassObject(rt, ctx, o);
}
} // namespace

const proto::ProtoObject* makeValueMap(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoMap* data,
                                       long long size) {
    return makeHashedValue(rt, ctx, rt.bootstrap().valueMapTemplate, data, size);
}

const proto::ProtoObject* makeValueSet(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoMap* data,
                                       long long size) {
    return makeHashedValue(rt, ctx, rt.bootstrap().valueSetTemplate, data, size);
}

bool isValueMap(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* o) {
    return isInstanceOfValueClass(rt, ctx, o, rt.bootstrap().valueMapProto);
}

bool isValueSet(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* o) {
    return isInstanceOfValueClass(rt, ctx, o, rt.bootstrap().valueSetProto);
}

const proto::ProtoMap* hashedMapOf(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* coll) {
    return mapData(rt, ctx, coll);
}

long long hashedSizeOf(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* coll) {
    return hashedSize(rt, ctx, coll);
}

// --- dedupIntoMap — the one set-building loop -------------------------------
//
// Adds each of the `n` elements (nil for an absent one) to `start` (nullptr:
// a new empty map) under itself, skipping an element already present by the
// language's `=`, and counts the additions into `size`. The shared loop of
// the Set and ValueSet species and of ValueSet's constructors and updates.
// The caller keeps the elements alive (they are arguments, or point into a
// pinned list). Each new map version is pinned at once, because the helper's
// = and hash callbacks run user code, which may collect; the answer is
// unpinned, so the caller stores or pins it before its next allocation.
// Answers `start` itself, allocating nothing, when every element was already
// present (the identity rule of addendum §4.5).
const proto::ProtoMap* dedupIntoMap(proto::ProtoContext* ctx, const proto::ProtoMap* start,
                                    const proto::ProtoObject* const* elements, std::size_t n, long long& size) {
    const proto::ProtoMap* set = start ? start : ctx->newMap();
    TransientPin pinSet(ctx, reinterpret_cast<const proto::ProtoObject*>(set));
    for (std::size_t i = 0; i < n; ++i) {
        const proto::ProtoObject* e = elements[i] ? elements[i] : PROTO_NONE;
        if (proto::hashedGet(ctx, set, stKeySemantics(), e) != nullptr) continue;
        set = proto::hashedPut(ctx, set, stKeySemantics(), e, e);
        pinSet.reset(reinterpret_cast<const proto::ProtoObject*>(set));
        ++size;
    }
    return set;
}

// The same over the elements of a list (nullptr: none). The list is pinned
// before anything is allocated, so a fresh list needs no pin of the caller's.
const proto::ProtoMap* dedupIntoMap(proto::ProtoContext* ctx, const proto::ProtoMap* start,
                                    const proto::ProtoList* data, long long& size) {
    TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    std::vector<const proto::ProtoObject*> elements;
    const proto::proto_ulong n = data ? data->getSize(ctx) : 0;
    elements.reserve(static_cast<std::size_t>(n));
    for (proto::proto_ulong i = 0; i < n; ++i) elements.push_back(data->getAt(ctx, listIndex(i)));
    return dedupIntoMap(ctx, start, elements.data(), elements.size(), size);
}

// --- makeInstanceOfSpecies — wrap accumulated elements as the target class --
//
// The derived protocol (`collect:`/`select:`/`reject:`/`,`) accumulates result
// elements into a `ProtoList`, then calls this once at the end of iteration to
// materialise an instance of the receiver's `species`. List-backed species
// (`Array`, `OrderedCollection`, `Bag`) wrap the `ProtoList` directly — for
// `Array` that is exactly makeArrayInstance, and a `Bag` stores one slot per
// occurrence so the list IS its backing. A `Set` species converts: it builds a
// fresh `ProtoMap` by adding each accumulated element under itself, which
// deduplicates by the language's `=`. One end-of-collection conversion — the
// derived primitives never change how they accumulate.
const proto::ProtoObject* makeInstanceOfSpecies(STRuntime& rt,
                                                proto::ProtoContext* ctx,
                                                const proto::ProtoObject* classProto,
                                                const proto::ProtoList* data) {
    if (!data) data = ctx->newList();
    TransientPin pinData(
        ctx, reinterpret_cast<const proto::ProtoObject*>(data));

    // A value species is born immutable, never through newChild(ctx, true)
    // (plan decision D-g): the accumulated list is its snapshot.
    if (classProto == rt.bootstrap().valueSequenceProto)
        return makeValueSequence(rt, ctx, data);
    // A ValueSet species deduplicates the accumulated elements into a map,
    // as the Set species below does, and is born once from it.
    if (classProto == rt.bootstrap().valueSetProto) {
        long long size = 0;
        const proto::ProtoMap* set = dedupIntoMap(ctx, nullptr, data, size);
        return makeValueSet(rt, ctx, set, size);
    }

    // Set species: convert the accumulated ProtoList into a deduplicating
    // ProtoMap, then store that (with its entry count) under `__data__`.
    if (classProto == rt.bootstrap().setProto) {
        const proto::ProtoObject* inst =
            const_cast<proto::ProtoObject*>(classProto)
                ->newChild(ctx, /*isMutable=*/true);
        TransientPin pinInst(ctx, inst);
        long long size = 0;
        const proto::ProtoMap* set = dedupIntoMap(ctx, nullptr, data, size);
        setHashedData(rt, ctx, inst, set, size, "new");
        return inst;
    }

    // List-backed species (`Array`, `OrderedCollection`, `Bag`): wrap directly.
    const proto::ProtoObject* inst =
        const_cast<proto::ProtoObject*>(classProto)
            ->newChild(ctx, /*isMutable=*/true);
    TransientPin pinInst(ctx, inst);
    if (const_cast<proto::ProtoObject*>(inst)->setAttribute(
            ctx, dataKey(rt), data->asObject(ctx)) != inst)
        refuseImmutableCollectionWrite(rt, ctx, inst, "new");
    return inst;
}

namespace {

// --- speciesProtoOf — the class to build derived results from --------------
//
// `species` answers the receiver's own concrete class so a derived operation
// (collect:/select:/reject:/,) yields a collection of the same kind. We resolve
// it by walking the receiver's prototype chain: the first known concrete
// collection prototype it descends from IS its species. A receiver that is none
// of them (an abstract `Collection`, or some hand-built object) falls back to
// `Array` — the sensible default the spec mandates.
//
// COL-e: an `Interval` is lazy and read-only — a `collect:`/`select:` result
// cannot be an Interval. An Interval matches none of the concrete prototypes
// below, so the walk falls through to the `arrayProto` default — exactly the
// spec's rule that `(1 to: 5) collect: [...]` yields an `Array`. The walk is
// bounded at `objectProto` (the protoST root): without that bound an Interval
// receiver — matching nothing — would walk on into the protoCore built-in
// prototypes, whose root `getPrototype` is self-referential, and spin forever.
//
// COL-d: a `Dictionary` is special. `collect:`/`select:` over a Dictionary map
// or filter its *values* (Dictionary iterates values), and the result cannot
// stay a Dictionary — the keys are gone. The protoST simplification (matching
// the spec) is that a Dictionary's species result-building yields an `Array`:
// `Dictionary` resolves to `arrayProto` here, so `collect:`/`select:` over a
// dictionary's values produce an `Array`. `select:` losing the keys is the
// documented limitation of this slice.
} // namespace (the definitions below are exported through CollectionSupport.h)

const proto::ProtoObject* speciesProtoOf(STRuntime& rt, proto::ProtoContext* ctx,
                                         const proto::ProtoObject* r) {
    const proto::ProtoObject* ocProto    = rt.bootstrap().orderedCollectionProto;
    const proto::ProtoObject* arrayProto = rt.bootstrap().arrayProto;
    const proto::ProtoObject* setProto   = rt.bootstrap().setProto;
    const proto::ProtoObject* bagProto   = rt.bootstrap().bagProto;
    const proto::ProtoObject* dictProto  = rt.bootstrap().dictionaryProto;
    const proto::ProtoObject* vseqProto  = rt.bootstrap().valueSequenceProto;
    const proto::ProtoObject* vmapProto  = rt.bootstrap().valueMapProto;
    const proto::ProtoObject* vsetProto  = rt.bootstrap().valueSetProto;
    const proto::ProtoObject* objProto   = rt.bootstrap().objectProto;
    const proto::ProtoObject* prev       = nullptr;
    for (const proto::ProtoObject* p = r; p && p != PROTO_NONE && p != prev;
         prev = p, p = p->getPrototype(ctx)) {
        if (p == ocProto)    return ocProto;
        // A ValueSequence's derived results are ValueSequences (addendum §4.6).
        if (p == vseqProto)  return vseqProto;
        if (p == arrayProto) return arrayProto;
        if (p == setProto)   return setProto;
        if (p == bagProto)   return bagProto;
        // A Dictionary's derived results lose the keys — build an Array.
        if (p == dictProto)  return arrayProto;
        // A ValueSet's derived results are ValueSets; a ValueMap's lose the
        // keys, as a Dictionary's do, and are a ValueSequence of the values
        // (addendum §4.6).
        if (p == vsetProto)  return vsetProto;
        if (p == vmapProto)  return vseqProto;
        // Reached the protoST root — stop before the protoCore prototypes
        // (whose root is self-referential). An `Interval` falls through here.
        if (p == objProto)   break;
    }
    return arrayProto;
}

namespace {

// --- forEachElement — the shared iteration core ----------------------------
//
// Iterates a collection's elements in order, invoking `fn` for each. The
// dispatch is on the receiver's collection KIND, not its exact class: the
// ProtoList arm covers every list-backed collection — `Array` (COL-a) and
// `OrderedCollection` (COL-b) both flow through it unchanged, because both
// store their elements in a `__data__` ProtoList. The structure (a kind-
// dispatch before iterating) is the extension point for COL-c..e — Set/Bag
// iterate a ProtoMap, Interval computes elements lazily. Adding
// a kind there needs no change to any derived primitive: they all call
// forEachElement.
//
// `fn` returns false to stop early (used by detect:/anySatisfy:/allSatisfy:);
// forEachElement returns true if it ran to completion, false if `fn` stopped it.
template <typename Fn>
bool forEachElement(STRuntime& rt, proto::ProtoContext* ctx,
                    const proto::ProtoObject* collection, Fn&& fn) {
    // COL-e: an `Interval` is LAZY — it has no `__data__`. Detect it by
    // prototype identity and compute each element on demand: stride from
    // `start` by `step` while not past `stop`. After this arm the whole
    // derived protocol (`collect:`/`select:`/`inject:into:`/…) works on it.
    // An Interval without native bounds (NumericInterval) computes its
    // elements itself; one that cannot be read that way is refused here (its
    // inherited do: would come back to this function).
    if (isIntervalBacked(rt, ctx, collection)) {
        if (const proto::ProtoObject* startObj = nativeIntervalStart(rt, ctx, collection)) {
            long long start = startObj->asLong(ctx);
            long long stop  = intervalAttr(rt, ctx, collection, intervalStopKey(rt), 0);
            long long step  = intervalAttr(rt, ctx, collection, intervalStepKey(rt), 1);
            long long n     = intervalSize(start, stop, step);
            long long cur   = start;
            for (long long i = 0; i < n; ++i, cur += step) {
                if (!fn(ctx->fromLong(cur))) return false;
            }
            return true;
        }
        const proto::ProtoList* computed = nullptr;
        if (!computedIntervalElements(rt, ctx, collection, computed))
            throw NativeError("collection does not understand iteration");
        TransientPin pinComputed(ctx, reinterpret_cast<const proto::ProtoObject*>(computed));
        const proto::proto_ulong n = computed->getSize(ctx);
        for (proto::proto_ulong i = 0; i < n; ++i) {
            const proto::ProtoObject* e = computed->getAt(ctx, listIndex(i));
            if (!fn(e ? e : PROTO_NONE)) return false;
        }
        return true;
    }
    if (isListBacked(rt, ctx, collection)) {
        const proto::ProtoList* data = arrayData(rt, ctx, collection);
        // `fn` may run user code that replaces the receiver's `__data__`; the
        // snapshot being walked must not be freed under us.
        TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
        proto::proto_ulong n = data->getSize(ctx);
        for (proto::proto_ulong i = 0; i < n; ++i) {
            const proto::ProtoObject* e = data->getAt(ctx, listIndex(i));
            if (!fn(e ? e : PROTO_NONE)) return false;
        }
        return true;
    }
    // COL-c: a `Set` is ProtoMap-backed, storing each element under itself —
    // iterate the keys, visiting each distinct element once.
    if (isSetBacked(rt, ctx, collection)) {
        std::vector<HashedEntry> entries;
        TransientPin pinSnapshot(ctx, hashedEntries(rt, ctx, collection, entries));
        for (const HashedEntry& e : entries) {
            if (!fn(e.first)) return false;
        }
        return true;
    }
    // COL-d: a `Dictionary` is ProtoMap-backed. Iterating a Dictionary visits
    // its VALUES — consistent with `Dictionary>>do:` and the Smalltalk
    // convention. After this the derived protocol (`inject:into:`, `detect:`,
    // `collect:`, …) works on a Dictionary over its values.
    if (isDictBacked(rt, ctx, collection)) {
        std::vector<HashedEntry> entries;
        TransientPin pinSnapshot(ctx, hashedEntries(rt, ctx, collection, entries));
        for (const HashedEntry& e : entries) {
            if (!fn(e.second)) return false;
        }
        return true;
    }
    // The value collections (addendum §4.6, pre-flight ruling D1): separate
    // arms after the mutable ones, so that iterating a Set or a Dictionary
    // costs no extra chain walk. A ValueSet visits its elements, a ValueMap
    // its values; the map walked is the value's own, which no block can
    // change.
    if (isValueSet(rt, ctx, collection)) {
        std::vector<HashedEntry> entries;
        TransientPin pinSnapshot(ctx, hashedEntries(rt, ctx, collection, entries));
        for (const HashedEntry& e : entries) {
            if (!fn(e.first)) return false;
        }
        return true;
    }
    if (isValueMap(rt, ctx, collection)) {
        std::vector<HashedEntry> entries;
        TransientPin pinSnapshot(ctx, hashedEntries(rt, ctx, collection, entries));
        for (const HashedEntry& e : entries) {
            if (!fn(e.second)) return false;
        }
        return true;
    }
    // COL-c: a `Bag` is ProtoList-backed (one slot per occurrence) — it flows
    // through the ProtoList arm above. COL-e: the `Interval` kind is handled
    // by the lazy arm at the top of this function (it has no `__data__`).
    //
    // Any other collection — a user subclass of Collection with no native
    // store — iterates through its own do:, as in Smalltalk-80, where the
    // whole derived protocol rests on do:. The kernel's
    // Collection>>__elementsForIteration gathers what do: yields.
    bool understood = false;
    const proto::ProtoObject* elements = sendDynamic(
        rt, ctx, collection,
        rt.bootstrap().sym.elementsForIteration,
        nullptr, 0, &understood);
    if (understood && elements && isListBacked(rt, ctx, elements)) {
        TransientPin pinElements(ctx, elements);
        const proto::ProtoList* data = arrayData(rt, ctx, elements);
        TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
        proto::proto_ulong n = data->getSize(ctx);
        for (proto::proto_ulong i = 0; i < n; ++i) {
            const proto::ProtoObject* e = data->getAt(ctx, listIndex(i));
            if (!fn(e ? e : PROTO_NONE)) return false;
        }
        return true;
    }
    throw NativeError("collection does not understand iteration");
}

// =====================  Array base operations  ============================

// anArray size → element count (a SmallInteger)
const proto::ProtoObject* prim_Array_size(STRuntime& rt, proto::ProtoContext* ctx,
                                          const proto::ProtoObject* r,
                                          const proto::ProtoObject* const*, int) {
    return ctx->fromLong(
        static_cast<long long>(arrayData(rt, ctx, r)->getSize(ctx)));
}

// anArray isEmpty → true when size = 0
const proto::ProtoObject* prim_Array_isEmpty(STRuntime& rt, proto::ProtoContext* ctx,
                                             const proto::ProtoObject* r,
                                             const proto::ProtoObject* const*, int) {
    return arrayData(rt, ctx, r)->getSize(ctx) == 0 ? PROTO_TRUE : PROTO_FALSE;
}

// anArray notEmpty → true when size > 0
const proto::ProtoObject* prim_Array_notEmpty(STRuntime& rt, proto::ProtoContext* ctx,
                                              const proto::ProtoObject* r,
                                              const proto::ProtoObject* const*, int) {
    return arrayData(rt, ctx, r)->getSize(ctx) != 0 ? PROTO_TRUE : PROTO_FALSE;
}

// anArray at: index → the element at the 1-based index. Out of range signals
// an Error (via std::runtime_error → translateNativeException).
const proto::ProtoObject* prim_Array_at(STRuntime& rt, proto::ProtoContext* ctx,
                                        const proto::ProtoObject* r,
                                        const proto::ProtoObject* const* a,
                                        int argc) {
    if (argc != 1) throw NativeError("at: expects 1 arg (index)");
    const proto::ProtoList* data = arrayData(rt, ctx, r);
    const IndexArg index = indexArg(ctx, a[0], "Array>>at:");
    long long idx1 = index.value;                    // 1-based
    long long n    = static_cast<long long>(data->getSize(ctx));
    if (idx1 < 1 || idx1 > n) {
        throw ClassedErrorSignal("SubscriptOutOfBounds",
            "Array>>at: index " + index.text(ctx) +
            " out of range 1.." + std::to_string(n));
    }
    const proto::ProtoObject* e =
        data->getAt(ctx, listIndex(idx1 - 1));  // → 0-based
    return e ? e : PROTO_NONE;
}

// anArray at: index put: value → replace the element at the 1-based index by
// swapping `__data__` with the snapshot setAt returns. Returns the stored
// value (Smalltalk at:put: convention). Out of range signals an Error.
const proto::ProtoObject* prim_Array_atPut(STRuntime& rt, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* r,
                                           const proto::ProtoObject* const* a,
                                           int argc) {
    if (argc != 2) throw NativeError("at:put: expects 2 args (index, value)");
    const proto::ProtoList* data = arrayData(rt, ctx, r);
    const IndexArg index = indexArg(ctx, a[0], "Array>>at:put:");
    long long idx1 = index.value;                    // 1-based
    long long n    = static_cast<long long>(data->getSize(ctx));
    if (idx1 < 1 || idx1 > n) {
        throw ClassedErrorSignal("SubscriptOutOfBounds",
            "Array>>at:put: index " + index.text(ctx) +
            " out of range 1.." + std::to_string(n));
    }
    const proto::ProtoObject* value = a[1] ? a[1] : PROTO_NONE;
    const proto::ProtoList* updated =
        data->setAt(ctx, listIndex(idx1 - 1), value);
    // `updated` is a fresh list held across setAttribute, which allocates.
    TransientPin pinUpdated(
        ctx, reinterpret_cast<const proto::ProtoObject*>(updated));
    if (const_cast<proto::ProtoObject*>(r)->setAttribute(
            ctx, rt.bootstrap().sym.data, updated->asObject(ctx)) != r)
        refuseImmutableCollectionWrite(rt, ctx, r, "at:put:");
    return value;
}

// anArray do: aBlock → evaluate the one-arg block for each element, in order.
// Returns the receiver.
const proto::ProtoObject* prim_Array_do(STRuntime& rt, proto::ProtoContext* ctx,
                                        const proto::ProtoObject* r,
                                        const proto::ProtoObject* const* a,
                                        int argc) {
    if (argc != 1) throw NativeError("do: expects 1 arg (block)");
    const proto::ProtoObject* block = a[0];
    TransientPin pinRecv(ctx, r);
    forEachElement(rt, ctx, r, [&](const proto::ProtoObject* e) {
        const proto::ProtoObject* arg0 = e;
        invokeBlock(rt, ctx, block, &arg0, 1);
        return true;
    });
    return r;
}

// =====================  Array class-side constructors  =====================
//
// Class-side methods are bound on `Array`'s metaclass (bindClassPrimitive,
// STATUS D52), where a send to `Array` or to a user subclass looks them up,
// exactly as `Counter class >> startingAt:` is installed.

} // namespace (the definition below is exported through CollectionSupport.h)

// The list of `n` elements, each `element` (nil for a class-side `new:`), of a
// class-side constructor (`who` names it in the errors: "Array new:",
// "ValueSequence new:withAll:"). `element` is an argument of the caller's
// primitive, so the caller's frame keeps it alive.
const proto::ProtoList* newFilledList(proto::ProtoContext* ctx, long long n, const proto::ProtoObject* element,
                                      const char* who) {
    if (!element) element = PROTO_NONE;
    if (n < 0) throw NativeError(std::string(who) + " negative size");
    // A size the heap can never take is refused before anything is allocated
    // (reviews R3-2, R4-1, R5-1, R6-1): `Array new: 3000000000` used to build
    // an 8n-byte vector and then the list, and ended in protoCore's
    // out-of-memory exit or the system's OOM killer instead of an Error the
    // program can handle (Pharo signals OutOfMemory). Two bounds:
    //   1. protoCore's list size, an unsigned: at most 2^32 - 1 elements.
    //   2. The heap ceiling (STRuntime::heapCeilingCells). protoCore builds
    //      an n-element list by appending, and each append path-copies the
    //      spine, so the build holds about n * log2(n) cells until a
    //      collection. Measured on an empty heap: under a 400,000-cell limit
    //      22,500 elements build and 23,000 do not; at 4,000,000, 200,000 and
    //      202,000; at 40,000,000, 1,700,000 and 1,800,000. That is about
    //      bit_width(n) + 2 cells per element at the boundary, so the
    //      estimate n * bit_width(n) stays below the real cost, and a size
    //      whose estimate exceeds the whole ceiling cannot fit even in an
    //      empty heap. Only that is refused. The ceiling is the larger of
    //      the limit and the heap already reserved (see below).
    // Nothing else is: whether a size fits *now* depends on what is live
    // now, and protoST cannot know that without a synchronous collection.
    // The live set of the last collection counts structures dropped since,
    // and the cells handed out before the first one count garbage; refusing
    // on either failed programs that build (reviews R5-1, R6-1). A false
    // refusal fails a program that would have run, so every size that fits
    // in an empty heap goes to protoCore as before the check: it collects,
    // or ends in its out-of-memory exit (from 202,000 elements at a
    // 4,000,000-cell limit, up to the refusal at about 222,000, and below
    // that boundary when other data is live). An exact answer needs a
    // protoCore query of the allocatable cells after a collection, or a
    // catchable out-of-memory; both are queued as protoCore follow-ups
    // (review round 5).
    if (n > static_cast<long long>(UINT32_MAX))
        throw NativeError(std::string(who) + " " + std::to_string(n)
                          + " elements is beyond protoCore's list limit of "
                          + std::to_string(UINT32_MAX));
    // Up to 8 elements (one or two cells) nothing is checked: reading the
    // ceiling takes protoCore's process-wide mutex (adaptiveHeapStats), which
    // 28f8b4b took on every new:. Above 8 it is one uncontended acquisition
    // next to a build of n * log2(n) cell allocations.
    if (n > 8) {
        // A limit below the heap protoCore reserved before the limit was set
        // (while bootstrapping, 262,144 cells measured) is not enforced:
        // protoCore keeps the reserved cells, never grows past them, and
        // collects within them, so they are the real ceiling (review R7-1).
        // heapSize is an int protoCore updates with relaxed atomics; read it
        // the same way, without the lock. std::atomic_ref where the library
        // has it (MSVC, libstdc++); Apple's libc++ before LLVM 19 lacks it and
        // there the compiler builtin does the same, as protoCore's own
        // relaxedLoad does.
#if defined(__cpp_lib_atomic_ref)
        const long long reserved = static_cast<long long>(
            std::atomic_ref<int>(ctx->space->heapSize).load(std::memory_order_relaxed));
#else
        const long long reserved = static_cast<long long>(
            __atomic_load_n(&ctx->space->heapSize, __ATOMIC_RELAXED));
#endif
        const long long limit = STRuntime::heapCeilingCells(ctx);
        const long long ceiling = limit > 0 ? std::max(limit, reserved) : limit;
        const long long need =
            n * static_cast<long long>(std::bit_width(static_cast<unsigned long long>(n)));
        if (ceiling > 0 && need > ceiling)
            throw NativeError(std::string(who) + " " + std::to_string(n) + " elements need about "
                              + std::to_string(need)
                              + " cells while the list is built, more than the whole heap "
                                "can hold (limit " + std::to_string(limit) + " cells"
                              + (reserved > limit
                                     ? ", below the " + std::to_string(reserved)
                                           + " cells protoCore has already reserved, which "
                                             "are the ceiling"
                                     : std::string())
                              + "; PROTOCORE_HEAP_LIMIT_CELLS sets the limit, a cell "
                                "is 64 bytes)");
    }
    // One bulk construction (0.10.0): a single cell up to 5 elements, the
    // protoCore builder beyond, instead of n appendLast copies. The elements
    // are all `element`, which the caller keeps alive.
    const proto::ProtoList* data;
    if (n <= 8) {
        const proto::ProtoObject* nils[8] = { element, element, element, element,
                                              element, element, element, element };
        data = ctx->newList(static_cast<unsigned>(n), nils);
    } else {
        // Within the ceiling the memory may still not be there: the C++
        // allocation failing is an Error too, not a terminate.
        try {
            std::vector<const proto::ProtoObject*> nils(static_cast<std::size_t>(n), element);
            data = ctx->newList(static_cast<unsigned>(n), nils.data());
        } catch (const std::bad_alloc&) {
            throw NativeError(std::string(who) + " not enough memory for " + std::to_string(n)
                              + " elements");
        }
    }
    return data;
}

namespace {

// Array new: n → an Array of `n` nil elements.
const proto::ProtoObject* prim_Array_classNew(STRuntime& rt, proto::ProtoContext* ctx,
                                              const proto::ProtoObject* cls,
                                              const proto::ProtoObject* const* a,
                                              int argc) {
    if (argc != 1) throw NativeError("new: expects 1 arg (size)");
    const proto::ProtoList* data = newFilledList(ctx, a[0]->asLong(ctx), PROTO_NONE, "Array new:");
    return instantiateAs(rt, ctx, cls, rt.bootstrap().arrayProto, makeArrayInstance(rt, ctx, data), "new:");
}

// Array withAll: aCollection → an Array of the elements of `aCollection`. The
// argument may be any collection the iteration protocol understands (an Array
// for COL-a; OrderedCollection/Set/... once they land). This is the
// constructor the literal lowering could target; MAKE_ARRAY goes straight to
// makeArrayInstance, but `withAll:` is the script-visible equivalent.
const proto::ProtoObject* prim_Array_classWithAll(STRuntime& rt, proto::ProtoContext* ctx,
                                                  const proto::ProtoObject* cls,
                                                  const proto::ProtoObject* const* a,
                                                  int argc) {
    if (argc != 1) throw NativeError("withAll: expects 1 arg (collection)");
    const proto::ProtoList* data = ctx->newList();
    TransientPin pinData(
        ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    forEachElement(rt, ctx, a[0], [&](const proto::ProtoObject* e) {
        data = data->appendLast(ctx, e);
        pinData.reset(reinterpret_cast<const proto::ProtoObject*>(data));
        return true;
    });
    return instantiateAs(rt, ctx, cls, rt.bootstrap().arrayProto, makeArrayInstance(rt, ctx, data), "withAll:");
}

// Array with: ... — fixed-arity convenience constructors (1..4 elements).
const proto::ProtoObject* prim_Array_classWith(STRuntime& rt, proto::ProtoContext* ctx,
                                               const proto::ProtoObject* cls,
                                               const proto::ProtoObject* const* a,
                                               int argc) {
    const proto::ProtoList* data = ctx->newList();
    TransientPin pinData(
        ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    for (int i = 0; i < argc; ++i) {
        data = data->appendLast(ctx, a[i] ? a[i] : PROTO_NONE);
        pinData.reset(reinterpret_cast<const proto::ProtoObject*>(data));
    }
    return instantiateAs(rt, ctx, cls, rt.bootstrap().arrayProto, makeArrayInstance(rt, ctx, data), withSelector(argc));
}

// =================  OrderedCollection base operations  =====================
//
// An `OrderedCollection` is the growable sequenceable collection. It shares the
// `Array` mutable-holder representation exactly — a mutable child of the
// `OrderedCollection` prototype with `__data__` = an immutable `ProtoList` —
// but adds growth/shrink: `add:`, `addFirst:`, `removeFirst`, … Every mutator
// swaps `__data__` for the new snapshot a protoCore `ProtoList` mutator returns
// (`appendLast`, `appendFirst`, `removeAt`, …) — copy-on-write, O(log n).
//
// Because the backing store is a ProtoList, `OrderedCollection` flows through
// forEachElement's ProtoList arm with no change, so the whole derived protocol
// (`collect:`/`select:`/`detect:`/`inject:into:`/…) works on it for free.

// anOrderedCollection size → element count.
const proto::ProtoObject* prim_OC_size(STRuntime& rt, proto::ProtoContext* ctx,
                                       const proto::ProtoObject* r,
                                       const proto::ProtoObject* const*, int) {
    return ctx->fromLong(
        static_cast<long long>(listData(rt, ctx, r)->getSize(ctx)));
}

const proto::ProtoObject* prim_OC_isEmpty(STRuntime& rt, proto::ProtoContext* ctx,
                                          const proto::ProtoObject* r,
                                          const proto::ProtoObject* const*, int) {
    return listData(rt, ctx, r)->getSize(ctx) == 0 ? PROTO_TRUE : PROTO_FALSE;
}

const proto::ProtoObject* prim_OC_notEmpty(STRuntime& rt, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* r,
                                           const proto::ProtoObject* const*, int) {
    return listData(rt, ctx, r)->getSize(ctx) != 0 ? PROTO_TRUE : PROTO_FALSE;
}

// anOrderedCollection at: index → element at the 1-based index. Out of range
// signals an Error.
const proto::ProtoObject* prim_OC_at(STRuntime& rt, proto::ProtoContext* ctx,
                                     const proto::ProtoObject* r,
                                     const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("at: expects 1 arg (index)");
    const proto::ProtoList* data = listData(rt, ctx, r);
    const IndexArg index = indexArg(ctx, a[0], "OrderedCollection>>at:");
    long long idx1 = index.value;
    long long n    = static_cast<long long>(data->getSize(ctx));
    if (idx1 < 1 || idx1 > n) {
        throw ClassedErrorSignal("SubscriptOutOfBounds",
            "OrderedCollection>>at: index " + index.text(ctx) +
            " out of range 1.." + std::to_string(n));
    }
    const proto::ProtoObject* e = data->getAt(ctx, listIndex(idx1 - 1));
    return e ? e : PROTO_NONE;
}

// anOrderedCollection at: index put: value → replace the 1-based slot. Returns
// the stored value. Out of range signals an Error.
const proto::ProtoObject* prim_OC_atPut(STRuntime& rt, proto::ProtoContext* ctx,
                                        const proto::ProtoObject* r,
                                        const proto::ProtoObject* const* a, int argc) {
    if (argc != 2) throw NativeError("at:put: expects 2 args (index, value)");
    const proto::ProtoList* data = listData(rt, ctx, r);
    const IndexArg index = indexArg(ctx, a[0], "OrderedCollection>>at:put:");
    long long idx1 = index.value;
    long long n    = static_cast<long long>(data->getSize(ctx));
    if (idx1 < 1 || idx1 > n) {
        throw ClassedErrorSignal("SubscriptOutOfBounds",
            "OrderedCollection>>at:put: index " + index.text(ctx) +
            " out of range 1.." + std::to_string(n));
    }
    const proto::ProtoObject* value = a[1] ? a[1] : PROTO_NONE;
    setData(rt, ctx, r, data->setAt(ctx, listIndex(idx1 - 1), value), "at:put:");
    return value;
}

// anOrderedCollection add: anObject / addLast: anObject → append at the end.
// Returns the added element (Smalltalk `add:` answers its argument).
const proto::ProtoObject* prim_OC_add(STRuntime& rt, proto::ProtoContext* ctx,
                                      const proto::ProtoObject* r,
                                      const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("add: expects 1 arg (element)");
    const proto::ProtoObject* e = a[0] ? a[0] : PROTO_NONE;
    setData(rt, ctx, r, listData(rt, ctx, r)->appendLast(ctx, e), "add:");
    return e;
}

// anOrderedCollection addFirst: anObject → prepend. Returns the added element.
const proto::ProtoObject* prim_OC_addFirst(STRuntime& rt, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* r,
                                           const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("addFirst: expects 1 arg (element)");
    const proto::ProtoObject* e = a[0] ? a[0] : PROTO_NONE;
    setData(rt, ctx, r, listData(rt, ctx, r)->appendFirst(ctx, e), "addFirst:");
    return e;
}

// anOrderedCollection add: anObject beforeIndex: index → insert so that the
// element ends at `index` (1..size+1). Returns the element. One protoCore
// insertAt: O(log n), and one published version, so no other thread sees a
// half-shifted collection. A non-Integer index signals Error; one outside
// 1..size+1 signals SubscriptOutOfBounds (the rule of IndexArg.h).
const proto::ProtoObject* prim_OC_addBeforeIndex(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* r,
                                                 const proto::ProtoObject* const* a, int argc) {
    if (argc != 2) throw NativeError("add:beforeIndex: expects 2 args (element, index)");
    const proto::ProtoList* data = listData(rt, ctx, r);
    const IndexArg index = indexArg(ctx, a[1], "OrderedCollection>>add:beforeIndex:");
    long long idx1 = index.value;
    long long n    = static_cast<long long>(data->getSize(ctx));
    if (idx1 < 1 || idx1 > n + 1) {
        throw ClassedErrorSignal("SubscriptOutOfBounds",
            "OrderedCollection>>add:beforeIndex: index " + index.text(ctx) +
            " out of range 1.." + std::to_string(n + 1));
    }
    const proto::ProtoObject* e = a[0] ? a[0] : PROTO_NONE;
    setData(rt, ctx, r, data->insertAt(ctx, listIndex(idx1 - 1), e), "add:beforeIndex:");
    return e;
}

// anOrderedCollection removeAt: index → remove and return the element at the
// 1-based index. One protoCore removeAt: O(log n), one published version.
// Index errors as in add:beforeIndex:, with the range 1..size.
const proto::ProtoObject* prim_OC_removeAt(STRuntime& rt, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* r,
                                           const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("removeAt: expects 1 arg (index)");
    const proto::ProtoList* data = listData(rt, ctx, r);
    const IndexArg index = indexArg(ctx, a[0], "OrderedCollection>>removeAt:");
    long long idx1 = index.value;
    long long n    = static_cast<long long>(data->getSize(ctx));
    if (idx1 < 1 || idx1 > n) {
        throw ClassedErrorSignal("SubscriptOutOfBounds",
            "OrderedCollection>>removeAt: index " + index.text(ctx) +
            " out of range 1.." + std::to_string(n));
    }
    const proto::ProtoObject* e = data->getAt(ctx, listIndex(idx1 - 1));
    setData(rt, ctx, r, data->removeAt(ctx, listIndex(idx1 - 1)), "removeAt:");
    return e ? e : PROTO_NONE;
}

// anOrderedCollection addAll: aCollection → append every element of the
// argument (any collection the iteration protocol understands). Returns the
// argument (Smalltalk `addAll:` convention).
const proto::ProtoObject* prim_OC_addAll(STRuntime& rt, proto::ProtoContext* ctx,
                                         const proto::ProtoObject* r,
                                         const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("addAll: expects 1 arg (collection)");
    const proto::ProtoList* data = listData(rt, ctx, r);
    TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    forEachElement(rt, ctx, a[0], [&](const proto::ProtoObject* e) {
        data = data->appendLast(ctx, e);
        pinData.reset(reinterpret_cast<const proto::ProtoObject*>(data));
        return true;
    });
    setData(rt, ctx, r, data, "addAll:");
    return a[0] ? a[0] : PROTO_NONE;
}

// anOrderedCollection removeFirst → remove and return the first element. Empty
// receiver signals an Error.
const proto::ProtoObject* prim_OC_removeFirst(STRuntime& rt, proto::ProtoContext* ctx,
                                              const proto::ProtoObject* r,
                                              const proto::ProtoObject* const*, int) {
    const proto::ProtoList* data = listData(rt, ctx, r);
    if (data->getSize(ctx) == 0)
        throw NativeError("OrderedCollection>>removeFirst: collection is empty");
    const proto::ProtoObject* e = data->getFirst(ctx);
    setData(rt, ctx, r, data->removeFirst(ctx), "removeFirst");
    return e ? e : PROTO_NONE;
}

// anOrderedCollection removeLast → remove and return the last element. Empty
// receiver signals an Error.
const proto::ProtoObject* prim_OC_removeLast(STRuntime& rt, proto::ProtoContext* ctx,
                                             const proto::ProtoObject* r,
                                             const proto::ProtoObject* const*, int) {
    const proto::ProtoList* data = listData(rt, ctx, r);
    if (data->getSize(ctx) == 0)
        throw NativeError("OrderedCollection>>removeLast: collection is empty");
    const proto::ProtoObject* e = data->getLast(ctx);
    setData(rt, ctx, r, data->removeLast(ctx), "removeLast");
    return e ? e : PROTO_NONE;
}

// Locate the 0-based index of the first element equal to `value`: identical,
// or equal under protoCore's partialCompare (numbers by value across kinds,
// strings by content; a NaN equals only itself, by identity).
// Returns -1 when no element matches.
int indexOfEqual(proto::ProtoContext* ctx, const proto::ProtoList* data,
                 const proto::ProtoObject* value) {
    if (!value) value = PROTO_NONE;
    proto::proto_ulong n = data->getSize(ctx);
    for (proto::proto_ulong i = 0; i < n; ++i) {
        const proto::ProtoObject* e = data->getAt(ctx, listIndex(i));
        if (!e) e = PROTO_NONE;
        if (e == value) return listIndex(i);
        if (e->partialCompare(ctx, value) == 0) return listIndex(i);
    }
    return -1;
}

// anOrderedCollection remove: anObject → remove the first element equal to the
// argument; return the argument. Not found signals an Error.
const proto::ProtoObject* prim_OC_remove(STRuntime& rt, proto::ProtoContext* ctx,
                                         const proto::ProtoObject* r,
                                         const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("remove: expects 1 arg (element)");
    const proto::ProtoList* data = listData(rt, ctx, r);
    const proto::ProtoObject* value = a[0] ? a[0] : PROTO_NONE;
    int idx = indexOfEqual(ctx, data, value);
    if (idx < 0)
        throw ClassedErrorSignal("NotFound", "OrderedCollection>>remove: element not found");
    setData(rt, ctx, r, data->removeAt(ctx, idx), "remove:");
    return value;
}

// anOrderedCollection remove: anObject ifAbsent: aBlock → as remove:, but on a
// miss evaluate `aBlock` (no args) and return its value instead of signalling.
const proto::ProtoObject* prim_OC_removeIfAbsent(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* r,
                                                 const proto::ProtoObject* const* a,
                                                 int argc) {
    if (argc != 2)
        throw NativeError("remove:ifAbsent: expects 2 args (element, block)");
    const proto::ProtoList* data = listData(rt, ctx, r);
    const proto::ProtoObject* value = a[0] ? a[0] : PROTO_NONE;
    int idx = indexOfEqual(ctx, data, value);
    if (idx < 0) {
        const proto::ProtoObject* fallback = invokeBlock(rt, ctx, a[1], nullptr, 0);
        return fallback ? fallback : PROTO_NONE;
    }
    setData(rt, ctx, r, data->removeAt(ctx, idx), "remove:ifAbsent:");
    return value;
}

// anOrderedCollection first / last → convenience accessors. Empty → Error.
const proto::ProtoObject* prim_OC_first(STRuntime& rt, proto::ProtoContext* ctx,
                                        const proto::ProtoObject* r,
                                        const proto::ProtoObject* const*, int) {
    const proto::ProtoList* data = listData(rt, ctx, r);
    if (data->getSize(ctx) == 0)
        throw NativeError("OrderedCollection>>first: collection is empty");
    const proto::ProtoObject* e = data->getFirst(ctx);
    return e ? e : PROTO_NONE;
}

const proto::ProtoObject* prim_OC_last(STRuntime& rt, proto::ProtoContext* ctx,
                                       const proto::ProtoObject* r,
                                       const proto::ProtoObject* const*, int) {
    const proto::ProtoList* data = listData(rt, ctx, r);
    if (data->getSize(ctx) == 0)
        throw NativeError("OrderedCollection>>last: collection is empty");
    const proto::ProtoObject* e = data->getLast(ctx);
    return e ? e : PROTO_NONE;
}

// anOrderedCollection do: aBlock → evaluate the one-arg block for each element,
// in order. Returns the receiver.
const proto::ProtoObject* prim_OC_do(STRuntime& rt, proto::ProtoContext* ctx,
                                     const proto::ProtoObject* r,
                                     const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("do: expects 1 arg (block)");
    const proto::ProtoObject* block = a[0];
    TransientPin pinRecv(ctx, r);
    forEachElement(rt, ctx, r, [&](const proto::ProtoObject* e) {
        const proto::ProtoObject* arg0 = e;
        invokeBlock(rt, ctx, block, &arg0, 1);
        return true;
    });
    return r;
}

// =================  OrderedCollection class-side constructors  ==============

// OrderedCollection new → a fresh empty OrderedCollection.
const proto::ProtoObject* prim_OC_classNew(STRuntime& rt, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* cls,
                                           const proto::ProtoObject* const*, int) {
    return instantiateAs(rt, ctx, cls, rt.bootstrap().orderedCollectionProto, makeInstanceOfSpecies(rt, ctx, rt.bootstrap().orderedCollectionProto,
                                 ctx->newList()), "new");
}

// OrderedCollection withAll: aCollection → an OrderedCollection of the elements
// of the argument (any collection the iteration protocol understands).
const proto::ProtoObject* prim_OC_classWithAll(STRuntime& rt, proto::ProtoContext* ctx,
                                               const proto::ProtoObject* cls,
                                               const proto::ProtoObject* const* a,
                                               int argc) {
    if (argc != 1) throw NativeError("withAll: expects 1 arg (collection)");
    const proto::ProtoList* data = ctx->newList();
    TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    forEachElement(rt, ctx, a[0], [&](const proto::ProtoObject* e) {
        data = data->appendLast(ctx, e);
        pinData.reset(reinterpret_cast<const proto::ProtoObject*>(data));
        return true;
    });
    return instantiateAs(rt, ctx, cls, rt.bootstrap().orderedCollectionProto, makeInstanceOfSpecies(rt, ctx, rt.bootstrap().orderedCollectionProto, data), "withAll:");
}

// =========================  Set base operations  ===========================
//
// A `Set` is a hashed collection of unique elements. It uses the same
// mutable-holder representation as the sequenceable collections — a mutable
// child of the `Set` prototype with `__data__` — but `__data__` holds an
// immutable protoCore `ProtoMap` storing each element under itself (wrapped via
// `asObject`) rather than a `ProtoList`. Every mutator (`add:`, `remove:`) publishes a new `ProtoMap`
// snapshot and the new entry count through setHashedData. Element equality and
// hashing for membership are the language's, supplied to protoCore's
// hashed-collection helper as stKeySemantics() — see the D32 note above.
//
// Because the backing store is a `ProtoMap`, `Set` flows through
// forEachElement's hashed arm, so the whole derived protocol works on it.

// makeSetInstance — build a fresh Set instance wrapping `data` (`size` entries).
const proto::ProtoObject* makeSetInstance(STRuntime& rt, proto::ProtoContext* ctx,
                                          const proto::ProtoMap* data,
                                          long long size) {
    if (!data) { data = ctx->newMap(); size = 0; }
    TransientPin pinData(
        ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    const proto::ProtoObject* s =
        const_cast<proto::ProtoObject*>(rt.bootstrap().setProto)
            ->newChild(ctx, /*isMutable=*/true);
    TransientPin pinS(ctx, s);
    setHashedData(rt, ctx, s, data, size, "new");
    return s;
}

// aSet add: anObject → add the element; return it. Adding an element the Set
// already holds (by the language's `=`) is a no-op, and keeps the element
// already stored rather than replacing it with the equal one just offered.
const proto::ProtoObject* prim_Set_add(STRuntime& rt, proto::ProtoContext* ctx,
                                       const proto::ProtoObject* r,
                                       const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("add: expects 1 arg (element)");
    const proto::ProtoObject* e = a[0] ? a[0] : PROTO_NONE;
    const proto::ProtoMap* data = mapData(rt, ctx, r);
    TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    if (proto::hashedGet(ctx, data, stKeySemantics(), e) == nullptr) {
        setHashedData(rt, ctx, r,
                      proto::hashedPut(ctx, data, stKeySemantics(), e, e),
                      hashedSize(rt, ctx, r) + 1, "add:");
    }
    return e;
}

// aSet remove: anObject → remove the element; return it. Not present signals
// an Error.
const proto::ProtoObject* prim_Set_remove(STRuntime& rt, proto::ProtoContext* ctx,
                                          const proto::ProtoObject* r,
                                          const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("remove: expects 1 arg (element)");
    const proto::ProtoObject* e = a[0] ? a[0] : PROTO_NONE;
    const proto::ProtoMap* data = mapData(rt, ctx, r);
    TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    if (proto::hashedGet(ctx, data, stKeySemantics(), e) == nullptr)
        throw ClassedErrorSignal("NotFound", "Set>>remove: element not found");
    setHashedData(rt, ctx, r,
                  proto::hashedRemove(ctx, data, stKeySemantics(), e),
                  hashedSize(rt, ctx, r) - 1, "remove:");
    return e;
}

// aSet remove: anObject ifAbsent: aBlock → as remove:, but on a miss evaluate
// `aBlock` (no args) and return its value instead of signalling.
const proto::ProtoObject* prim_Set_removeIfAbsent(STRuntime& rt, proto::ProtoContext* ctx,
                                                  const proto::ProtoObject* r,
                                                  const proto::ProtoObject* const* a,
                                                  int argc) {
    if (argc != 2)
        throw NativeError("remove:ifAbsent: expects 2 args (element, block)");
    const proto::ProtoObject* e = a[0] ? a[0] : PROTO_NONE;
    const proto::ProtoMap* data = mapData(rt, ctx, r);
    TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    if (proto::hashedGet(ctx, data, stKeySemantics(), e) == nullptr) {
        const proto::ProtoObject* fallback = invokeBlock(rt, ctx, a[1], nullptr, 0);
        return fallback ? fallback : PROTO_NONE;
    }
    setHashedData(rt, ctx, r,
                  proto::hashedRemove(ctx, data, stKeySemantics(), e),
                  hashedSize(rt, ctx, r) - 1, "remove:ifAbsent:");
    return e;
}

// aSet includes: anObject → true when the element is a member.
const proto::ProtoObject* prim_Set_includes(STRuntime& rt, proto::ProtoContext* ctx,
                                            const proto::ProtoObject* r,
                                            const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("includes: expects 1 arg (element)");
    const proto::ProtoObject* e = a[0] ? a[0] : PROTO_NONE;
    return proto::hashedGet(ctx, mapData(rt, ctx, r), stKeySemantics(), e) != nullptr
        ? PROTO_TRUE : PROTO_FALSE;
}

// aSet size → number of distinct elements.
const proto::ProtoObject* prim_Set_size(STRuntime& rt, proto::ProtoContext* ctx,
                                        const proto::ProtoObject* r,
                                        const proto::ProtoObject* const*, int) {
    return ctx->fromLong(hashedSize(rt, ctx, r));
}

const proto::ProtoObject* prim_Set_isEmpty(STRuntime& rt, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* r,
                                           const proto::ProtoObject* const*, int) {
    return hashedSize(rt, ctx, r) == 0 ? PROTO_TRUE : PROTO_FALSE;
}

const proto::ProtoObject* prim_Set_notEmpty(STRuntime& rt, proto::ProtoContext* ctx,
                                            const proto::ProtoObject* r,
                                            const proto::ProtoObject* const*, int) {
    return hashedSize(rt, ctx, r) != 0 ? PROTO_TRUE : PROTO_FALSE;
}

// aSet do: aBlock → evaluate the one-arg block once for each distinct element.
const proto::ProtoObject* prim_Set_do(STRuntime& rt, proto::ProtoContext* ctx,
                                      const proto::ProtoObject* r,
                                      const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("do: expects 1 arg (block)");
    const proto::ProtoObject* block = a[0];
    TransientPin pinRecv(ctx, r);
    forEachElement(rt, ctx, r, [&](const proto::ProtoObject* e) {
        const proto::ProtoObject* arg0 = e;
        invokeBlock(rt, ctx, block, &arg0, 1);
        return true;
    });
    return r;
}

// Set new → a fresh empty Set.
const proto::ProtoObject* prim_Set_classNew(STRuntime& rt, proto::ProtoContext* ctx,
                                            const proto::ProtoObject* cls,
                                            const proto::ProtoObject* const*, int) {
    return instantiateAs(rt, ctx, cls, rt.bootstrap().setProto, makeSetInstance(rt, ctx, ctx->newMap(), 0), "new");
}

// Set withAll: aCollection → a Set of the distinct elements of the argument
// (any collection the iteration protocol understands).
const proto::ProtoObject* prim_Set_classWithAll(STRuntime& rt, proto::ProtoContext* ctx,
                                                const proto::ProtoObject* cls,
                                                const proto::ProtoObject* const* a,
                                                int argc) {
    if (argc != 1) throw NativeError("withAll: expects 1 arg (collection)");
    const proto::ProtoMap* data = ctx->newMap();
    TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    long long size = 0;
    forEachElement(rt, ctx, a[0], [&](const proto::ProtoObject* e) {
        if (!e) e = PROTO_NONE;
        if (proto::hashedGet(ctx, data, stKeySemantics(), e) == nullptr) {
            data = proto::hashedPut(ctx, data, stKeySemantics(), e, e);
            pinData.reset(reinterpret_cast<const proto::ProtoObject*>(data));
            ++size;
        }
        return true;
    });
    return instantiateAs(rt, ctx, cls, rt.bootstrap().setProto, makeSetInstance(rt, ctx, data, size), "withAll:");
}

// =========================  Bag base operations  ===========================
//
// A `Bag` is a hashed collection that counts occurrences. It uses the same
// mutable-holder representation, but — unlike `Set` — `__data__` holds a
// `ProtoList` with ONE slot per occurrence (an element added three times
// occupies three slots). protoCore's `ProtoMultiset` does not back a `Bag`:
// it counts occurrences of one pointer (it keeps its elements and iterates them
// since protoCore 3.5.0), whereas a Bag counts occurrences of objects equal
// under `=`, e.g. two distinct Strings with the same characters, or a user
// class with its own `=` and `hash`. A ProtoList of occurrences gives correct `do:` / `occurrencesOf:` and lets
// the whole derived protocol work — `Bag` flows through forEachElement's
// ProtoList arm. Element equality for `remove:` / `occurrencesOf:` uses
// protoCore's object comparison via `indexOfEqual` (declared above).

// makeBagInstance — build a fresh Bag instance wrapping `data` (one slot per
// occurrence). Routed through makeInstanceOfSpecies, which for the Bag
// prototype wraps a ProtoList directly.
const proto::ProtoObject* makeBagInstance(STRuntime& rt, proto::ProtoContext* ctx,
                                          const proto::ProtoList* data) {
    return makeInstanceOfSpecies(rt, ctx, rt.bootstrap().bagProto,
                                 data ? data : ctx->newList());
}

// aBag add: anObject → add one occurrence; return the element.
const proto::ProtoObject* prim_Bag_add(STRuntime& rt, proto::ProtoContext* ctx,
                                       const proto::ProtoObject* r,
                                       const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("add: expects 1 arg (element)");
    const proto::ProtoObject* e = a[0] ? a[0] : PROTO_NONE;
    setData(rt, ctx, r, listData(rt, ctx, r)->appendLast(ctx, e), "add:");
    return e;
}

// aBag add: anObject withOccurrences: n → add N occurrences; return the element.
const proto::ProtoObject* prim_Bag_addWithOccurrences(STRuntime& rt, proto::ProtoContext* ctx,
                                                      const proto::ProtoObject* r,
                                                      const proto::ProtoObject* const* a,
                                                      int argc) {
    if (argc != 2)
        throw NativeError("add:withOccurrences: expects 2 args (element, count)");
    const proto::ProtoObject* e = a[0] ? a[0] : PROTO_NONE;
    long long n = a[1]->asLong(ctx);
    if (n < 0) throw NativeError("Bag>>add:withOccurrences: negative count");
    const proto::ProtoList* data = listData(rt, ctx, r);
    TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    for (long long i = 0; i < n; ++i) {
        data = data->appendLast(ctx, e);
        pinData.reset(reinterpret_cast<const proto::ProtoObject*>(data));
    }
    setData(rt, ctx, r, data, "add:withOccurrences:");
    return e;
}

// aBag remove: anObject → remove one occurrence; return the element. Absent
// signals an Error.
const proto::ProtoObject* prim_Bag_remove(STRuntime& rt, proto::ProtoContext* ctx,
                                          const proto::ProtoObject* r,
                                          const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("remove: expects 1 arg (element)");
    const proto::ProtoObject* e = a[0] ? a[0] : PROTO_NONE;
    const proto::ProtoList* data = listData(rt, ctx, r);
    int idx = indexOfEqual(ctx, data, e);
    if (idx < 0)
        throw ClassedErrorSignal("NotFound", "Bag>>remove: element not found");
    setData(rt, ctx, r, data->removeAt(ctx, idx), "remove:");
    return e;
}

// aBag remove: anObject ifAbsent: aBlock → as remove:, but on a miss evaluate
// `aBlock` (no args) and return its value instead of signalling.
const proto::ProtoObject* prim_Bag_removeIfAbsent(STRuntime& rt, proto::ProtoContext* ctx,
                                                  const proto::ProtoObject* r,
                                                  const proto::ProtoObject* const* a,
                                                  int argc) {
    if (argc != 2)
        throw NativeError("remove:ifAbsent: expects 2 args (element, block)");
    const proto::ProtoObject* e = a[0] ? a[0] : PROTO_NONE;
    const proto::ProtoList* data = listData(rt, ctx, r);
    int idx = indexOfEqual(ctx, data, e);
    if (idx < 0) {
        const proto::ProtoObject* fallback = invokeBlock(rt, ctx, a[1], nullptr, 0);
        return fallback ? fallback : PROTO_NONE;
    }
    setData(rt, ctx, r, data->removeAt(ctx, idx), "remove:ifAbsent:");
    return e;
}

// Count how many slots of `data` are equal to `value` (identity or
// partialCompare equality, as indexOfEqual) — the per-occurrence count.
long long countEqual(proto::ProtoContext* ctx, const proto::ProtoList* data,
                     const proto::ProtoObject* value) {
    if (!value) value = PROTO_NONE;
    long long n = 0;
    proto::proto_ulong sz = data->getSize(ctx);
    for (proto::proto_ulong i = 0; i < sz; ++i) {
        const proto::ProtoObject* e = data->getAt(ctx, listIndex(i));
        if (!e) e = PROTO_NONE;
        if (e == value || e->partialCompare(ctx, value) == 0) ++n;
    }
    return n;
}

// aBag includes: anObject → true when at least one occurrence is present.
const proto::ProtoObject* prim_Bag_includes(STRuntime& rt, proto::ProtoContext* ctx,
                                            const proto::ProtoObject* r,
                                            const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("includes: expects 1 arg (element)");
    const proto::ProtoObject* e = a[0] ? a[0] : PROTO_NONE;
    return indexOfEqual(ctx, listData(rt, ctx, r), e) >= 0 ? PROTO_TRUE : PROTO_FALSE;
}

// aBag occurrencesOf: anObject → the occurrence count for the element.
const proto::ProtoObject* prim_Bag_occurrencesOf(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* r,
                                                 const proto::ProtoObject* const* a,
                                                 int argc) {
    if (argc != 1) throw NativeError("occurrencesOf: expects 1 arg (element)");
    const proto::ProtoObject* e = a[0] ? a[0] : PROTO_NONE;
    return ctx->fromLong(countEqual(ctx, listData(rt, ctx, r), e));
}

// aBag size → total number of elements, duplicates included.
const proto::ProtoObject* prim_Bag_size(STRuntime& rt, proto::ProtoContext* ctx,
                                        const proto::ProtoObject* r,
                                        const proto::ProtoObject* const*, int) {
    return ctx->fromLong(
        static_cast<long long>(listData(rt, ctx, r)->getSize(ctx)));
}

const proto::ProtoObject* prim_Bag_isEmpty(STRuntime& rt, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* r,
                                           const proto::ProtoObject* const*, int) {
    return listData(rt, ctx, r)->getSize(ctx) == 0 ? PROTO_TRUE : PROTO_FALSE;
}

const proto::ProtoObject* prim_Bag_notEmpty(STRuntime& rt, proto::ProtoContext* ctx,
                                            const proto::ProtoObject* r,
                                            const proto::ProtoObject* const*, int) {
    return listData(rt, ctx, r)->getSize(ctx) != 0 ? PROTO_TRUE : PROTO_FALSE;
}

// aBag do: aBlock → evaluate the one-arg block once per occurrence.
const proto::ProtoObject* prim_Bag_do(STRuntime& rt, proto::ProtoContext* ctx,
                                      const proto::ProtoObject* r,
                                      const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("do: expects 1 arg (block)");
    const proto::ProtoObject* block = a[0];
    TransientPin pinRecv(ctx, r);
    forEachElement(rt, ctx, r, [&](const proto::ProtoObject* e) {
        const proto::ProtoObject* arg0 = e;
        invokeBlock(rt, ctx, block, &arg0, 1);
        return true;
    });
    return r;
}

// Bag new → a fresh empty Bag.
const proto::ProtoObject* prim_Bag_classNew(STRuntime& rt, proto::ProtoContext* ctx,
                                            const proto::ProtoObject* cls,
                                            const proto::ProtoObject* const*, int) {
    return instantiateAs(rt, ctx, cls, rt.bootstrap().bagProto, makeBagInstance(rt, ctx, ctx->newList()), "new");
}

// Bag withAll: aCollection → a Bag of every element of the argument (any
// collection the iteration protocol understands), keeping duplicates.
const proto::ProtoObject* prim_Bag_classWithAll(STRuntime& rt, proto::ProtoContext* ctx,
                                                const proto::ProtoObject* cls,
                                                const proto::ProtoObject* const* a,
                                                int argc) {
    if (argc != 1) throw NativeError("withAll: expects 1 arg (collection)");
    const proto::ProtoList* data = ctx->newList();
    TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    forEachElement(rt, ctx, a[0], [&](const proto::ProtoObject* e) {
        data = data->appendLast(ctx, e);
        pinData.reset(reinterpret_cast<const proto::ProtoObject*>(data));
        return true;
    });
    return instantiateAs(rt, ctx, cls, rt.bootstrap().bagProto, makeBagInstance(rt, ctx, data), "withAll:");
}

// =========================  Association  ===================================
//
// An `Association` is a minimal key->value pair — NOT a collection (it is a
// direct child of `Object`). It exists to support `Dictionary>>associationsDo:`
// and the `aKey -> aValue` literal. The key and value are plain attributes
// (`__assoc_key__` / `__assoc_value__`); `key` and `value` read them. Every
// Association the kernel makes is an immutable value (D77, makeAssociation);
// `key:`, `value:` and `key:value:` write only a mutable instance of a user
// subclass and refuse an immutable one (VC5).

const proto::ProtoString* assocKeyKey(STRuntime& rt) {
    return rt.bootstrap().sym.assocKey;
}
const proto::ProtoString* assocValueKey(STRuntime& rt) {
    return rt.bootstrap().sym.assocValue;
}

// makeAssociation — build a fresh Association for `key -> value`.
//
// An Association the kernel makes is a value (addendum §5.4, D77): the
// immutable association template with both attributes written in one
// setAttributes, which answers the new object. No mutable is made, so no
// state is ever published into protoCore's global mutable table. Every
// kernel birth (`->`, `Association key:value:` and `new` sent to Association
// itself, associations, associationsDo:, withKey:, withValue:, the
// MessagePack decoder through makeAssociationValue) routes through here.
} // namespace (the definitions below are exported through CollectionSupport.h)

const proto::ProtoObject* makeAssociation(STRuntime& rt, proto::ProtoContext* ctx,
                                          const proto::ProtoObject* key,
                                          const proto::ProtoObject* value) {
    if (!key)   key   = PROTO_NONE;
    if (!value) value = PROTO_NONE;
    TransientPin pinKey(ctx, key);
    TransientPin pinValue(ctx, value);
    const proto::ProtoString* names[2] = { assocKeyKey(rt), assocValueKey(rt) };
    const proto::ProtoObject* values[2] = { key, value };
    return rt.bootstrap().associationTemplate->setAttributes(ctx, 2, names, values);
}

namespace {

// aKey -> aValue → a fresh Association. Bound as a binary primitive on
// `objectProto`, so any object is a valid association key.
const proto::ProtoObject* prim_Object_arrow(STRuntime& rt, proto::ProtoContext* ctx,
                                            const proto::ProtoObject* r,
                                            const proto::ProtoObject* const* a,
                                            int argc) {
    if (argc != 1) throw NativeError("-> expects 1 arg (value)");
    return makeAssociation(rt, ctx, r, a[0]);
}

// anAssociation key → the key.
const proto::ProtoObject* prim_Assoc_key(STRuntime& rt, proto::ProtoContext* ctx,
                                         const proto::ProtoObject* r,
                                         const proto::ProtoObject* const*, int) {
    const proto::ProtoObject* k = r ? r->getAttribute(ctx, assocKeyKey(rt)) : nullptr;
    return k ? k : PROTO_NONE;
}

// anAssociation value → the value.
const proto::ProtoObject* prim_Assoc_value(STRuntime& rt, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* r,
                                           const proto::ProtoObject* const*, int) {
    const proto::ProtoObject* v = r ? r->getAttribute(ctx, assocValueKey(rt)) : nullptr;
    return v ? v : PROTO_NONE;
}

// anAssociation key: aKey → set the key; return the receiver.
//
// The refusal is by representation (plan D-m): a mutable instance of a user
// subclass made with new answers itself and is written; an Association the
// kernel made is immutable, protoCore answers another object, and the write
// is refused with VC5 (never a silent no-op).
const proto::ProtoObject* prim_Assoc_keyPut(STRuntime& rt, proto::ProtoContext* ctx,
                                            const proto::ProtoObject* r,
                                            const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("key: expects 1 arg");
    const proto::ProtoObject* written = const_cast<proto::ProtoObject*>(r)->setAttribute(
        ctx, assocKeyKey(rt), a[0] ? a[0] : PROTO_NONE);
    if (written != r) refuseImmutableCollectionWrite(rt, ctx, r, "key:");
    return r;
}

// anAssociation value: aValue → set the value; return the receiver (VC5 on
// an immutable Association, as key:).
const proto::ProtoObject* prim_Assoc_valuePut(STRuntime& rt, proto::ProtoContext* ctx,
                                              const proto::ProtoObject* r,
                                              const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("value: expects 1 arg");
    const proto::ProtoObject* written = const_cast<proto::ProtoObject*>(r)->setAttribute(
        ctx, assocValueKey(rt), a[0] ? a[0] : PROTO_NONE);
    if (written != r) refuseImmutableCollectionWrite(rt, ctx, r, "value:");
    return r;
}

// anAssociation key: aKey value: aValue → set both in one write; return the
// receiver. Refused as a whole on an immutable Association, with the VC5
// text that names `->` (pre-flight C18): it does not send key: first, which
// would refuse with the text of key:.
const proto::ProtoObject* prim_Assoc_keyValuePut(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* r,
                                                 const proto::ProtoObject* const* a, int argc) {
    if (argc != 2) throw NativeError("key:value: expects 2 args");
    const proto::ProtoString* names[2] = { assocKeyKey(rt), assocValueKey(rt) };
    const proto::ProtoObject* values[2] = { a[0] ? a[0] : PROTO_NONE, a[1] ? a[1] : PROTO_NONE };
    const proto::ProtoObject* written = const_cast<proto::ProtoObject*>(r)->setAttributes(
        ctx, 2, names, values);
    if (written != r) refuseImmutableCollectionWrite(rt, ctx, r, "key:value:");
    return r;
}

// anAssociation withKey: aKey → a new Association of aKey and the receiver's
// value; the receiver is unchanged (addendum §5.4).
const proto::ProtoObject* prim_Assoc_withKey(STRuntime& rt, proto::ProtoContext* ctx,
                                             const proto::ProtoObject* r,
                                             const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("withKey: expects 1 arg");
    return makeAssociation(rt, ctx, a[0], r->getAttribute(ctx, assocValueKey(rt)));
}

// anAssociation withValue: aValue → a new Association of the receiver's key
// and aValue; the receiver is unchanged.
const proto::ProtoObject* prim_Assoc_withValue(STRuntime& rt, proto::ProtoContext* ctx,
                                               const proto::ProtoObject* r,
                                               const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("withValue: expects 1 arg");
    return makeAssociation(rt, ctx, r->getAttribute(ctx, assocKeyKey(rt)), a[0]);
}

// Association basicNew → nil -> nil, an immutable Association: Association
// itself has no uninitialised mutable form (D77, as ValueSequence basicNew,
// D75). A user subclass's basicNew falls through to the generic allocator
// (newInstance: the class's instance template, whose cold path refuses a
// value class), an ordinary mutable instance.
const proto::ProtoObject* prim_Assoc_classBasicNew(STRuntime& rt, proto::ProtoContext* ctx,
                                                   const proto::ProtoObject* cls,
                                                   const proto::ProtoObject* const*, int) {
    if (cls == rt.bootstrap().associationProto) return kernelImmutableEmptyForm(rt, ctx, cls);
    return newInstance(rt, ctx, cls);
}

// Association new → nil -> nil, an immutable Association (D77), as
// `Association basicNew` and `Association key: nil value: nil` answer. A user
// subclass's new is Object class >> new's: `self basicNew`, then one
// `initialize` send to the result. Both messages are resolved by lookup, as
// the two sends would be: a class-side basicNew the subclass (or a class
// between it and Association) defines is sent, and only when the lookup finds
// Association's own basicNew primitive is the instance allocated here
// directly (the class's instance template, whose cold path refuses a value
// class).
// initialize is resolved the same way: the send is skipped only when the
// method the lookup finds has the body `^ self`, so a non-empty override
// anywhere runs; a receiver that does not understand it gets
// doesNotUnderstand:, as the send in Object class >> new would. A primitive rather than a Smalltalk method with
// `super new`: that cost a subclass two method frames per birth, 4.9 times
// 0.19.3's frame-free new (Task 18). A subclass that owns constants has its
// own generated new, which runs this as its super new and then makes the
// end-of-construction check.
const proto::ProtoObject* prim_Assoc_classNew(STRuntime& rt, proto::ProtoContext* ctx,
                                              const proto::ProtoObject* cls,
                                              const proto::ProtoObject* const*, int) {
    const Bootstrap& b = rt.bootstrap();
    if (cls == b.associationProto) return kernelImmutableEmptyForm(rt, ctx, cls);
    const proto::ProtoObject* out = nullptr;
    const proto::ProtoObject* alloc =
        methodHolder(b, ctx, cls)->getAttribute(ctx, b.sym.basicNew);
    if (alloc && alloc != PROTO_NONE
        && alloc->asMethod(ctx) == primitiveMethod<prim_Assoc_classBasicNew>) {
        out = newInstance(rt, ctx, cls);
    } else {
        bool understood = false;
        out = sendDynamic(rt, ctx, cls, b.sym.basicNew, nullptr, 0, &understood);
        if (!understood)
            out = sendDoesNotUnderstand(rt, ctx, cls, "basicNew", nullptr, 0);
    }
    if (!out) out = PROTO_NONE;
    // The initialize the send would run is looked up first: when it is a
    // method whose whole body is `^ self` (Object >> initialize, or an empty
    // override), the send could change nothing and is skipped, as
    // ExecutionEngine::quickNew skips it. Any other initialize, wherever it
    // is defined, is sent; so is every initialize while a debugger is
    // attached, as the frame-free new then gives it a frame to stop in.
    const proto::ProtoObject* init =
        methodHolder(b, ctx, out)->getAttribute(ctx, b.sym.initialize);
    if (init && init != PROTO_NONE && !rt.debugger().attached())
        if (const proto::ProtoObject* ref = init->getOwnAttributeDirect(ctx, b.sym.bcPtr))
            if (const BytecodeModule* body = blockCodeOfCached(rt, ctx, ref);
                body && body->argCount() == 1
                && body->quickBody().kind == BytecodeModule::Quick::Self)
                return out;
    TransientPin pinOut(ctx, out);
    bool understood = false;
    sendDynamic(rt, ctx, out, b.sym.initialize, nullptr, 0, &understood);
    if (!understood)
        sendDoesNotUnderstand(rt, ctx, out, "initialize", nullptr, 0);
    return out;
}

// Association __key: aKey value: aValue → a new immutable Association
// (private; the class-side key:value: and new of collection.st send it when
// the receiver is Association itself, so the birth does not depend on how
// the key's class answers ->).
const proto::ProtoObject* prim_Assoc_classKeyValue(STRuntime& rt, proto::ProtoContext* ctx,
                                                   const proto::ProtoObject*,
                                                   const proto::ProtoObject* const* a, int argc) {
    if (argc != 2) throw NativeError("__key:value: expects 2 args");
    return makeAssociation(rt, ctx, a[0], a[1]);
}

// =========================  Dictionary base operations  ====================
//
// A `Dictionary` is a hashed key->value map with arbitrary object keys. It uses
// the mutable-holder representation — a mutable child of the `Dictionary`
// prototype — and `__data__` holds a `ProtoMap` reached only through
// protoCore's hashed-collection helper, with `__size__` carrying the entry
// count. Which equality decides key identity is the D32 decision recorded at
// the top of this file: the language's `=`, identity first, with a
// numeric-aware hash.
//
// A key that is absent is distinguished from a key stored with a nil value by
// the helper's nullptr return, not by comparing against PROTO_NONE, so
// `d at: #k put: nil` leaves `d includesKey: #k` true.

// Look up `key` in `data`. On a hit, returns the value and sets `*found`;
// on a miss returns PROTO_NONE with `*found` false.
const proto::ProtoObject* dictLookup(proto::ProtoContext* ctx,
                                     const proto::ProtoMap* data,
                                     const proto::ProtoObject* key, bool* found) {
    *found = false;
    if (!key) key = PROTO_NONE;
    const proto::ProtoObject* v =
        proto::hashedGet(ctx, data, stKeySemantics(), key);
    if (!v) return PROTO_NONE;
    *found = true;
    return v;
}

// makeDictInstance — build a fresh Dictionary instance wrapping `data`.
const proto::ProtoObject* makeDictInstance(STRuntime& rt, proto::ProtoContext* ctx,
                                          const proto::ProtoMap* data,
                                          long long size) {
    if (!data) { data = ctx->newMap(); size = 0; }
    TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    const proto::ProtoObject* d =
        const_cast<proto::ProtoObject*>(rt.bootstrap().dictionaryProto)
            ->newChild(ctx, /*isMutable=*/true);
    TransientPin pinD(ctx, d);
    setHashedData(rt, ctx, d, data, size, "new");
    return d;
}

// Store `key -> value` on `coll`, replacing the value when the key is already
// there (and keeping the key already stored, not the equal one just offered).
void dictStore(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* coll,
               const proto::ProtoObject* key, const proto::ProtoObject* value, const char* selector) {
    if (!key)   key   = PROTO_NONE;
    if (!value) value = PROTO_NONE;
    const proto::ProtoMap* data = mapData(rt, ctx, coll);
    TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    const bool fresh =
        proto::hashedGet(ctx, data, stKeySemantics(), key) == nullptr;
    setHashedData(rt, ctx, coll,
                  proto::hashedPut(ctx, data, stKeySemantics(), key, value),
                  hashedSize(rt, ctx, coll) + (fresh ? 1 : 0), selector);
}

// Remove `key` from `coll`. On a hit returns the value it held; on a miss
// returns nullptr and leaves `coll` untouched.
const proto::ProtoObject* dictRemove(STRuntime& rt, proto::ProtoContext* ctx,
                                     const proto::ProtoObject* coll,
                                     const proto::ProtoObject* key, const char* selector) {
    if (!key) key = PROTO_NONE;
    const proto::ProtoMap* data = mapData(rt, ctx, coll);
    TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    const proto::ProtoObject* v =
        proto::hashedGet(ctx, data, stKeySemantics(), key);
    if (!v) return nullptr;
    TransientPin pinValue(ctx, v);
    setHashedData(rt, ctx, coll,
                  proto::hashedRemove(ctx, data, stKeySemantics(), key),
                  hashedSize(rt, ctx, coll) - 1, selector);
    return v;
}

// aDictionary at: key → the value. Absent key signals an Error (catchable).
const proto::ProtoObject* prim_Dict_at(STRuntime& rt, proto::ProtoContext* ctx,
                                       const proto::ProtoObject* r,
                                       const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("at: expects 1 arg (key)");
    bool found = false;
    const proto::ProtoObject* v = dictLookup(ctx, mapData(rt, ctx, r), a[0], &found);
    if (!found) throw ClassedErrorSignal("KeyNotFound", "Dictionary>>at: key not found");
    return v;
}

// aDictionary at: key ifAbsent: aBlock → the value, or aBlock value on a miss.
const proto::ProtoObject* prim_Dict_atIfAbsent(STRuntime& rt, proto::ProtoContext* ctx,
                                               const proto::ProtoObject* r,
                                               const proto::ProtoObject* const* a, int argc) {
    if (argc != 2)
        throw NativeError("at:ifAbsent: expects 2 args (key, block)");
    bool found = false;
    const proto::ProtoObject* v = dictLookup(ctx, mapData(rt, ctx, r), a[0], &found);
    if (found) return v;
    const proto::ProtoObject* fallback = invokeBlock(rt, ctx, a[1], nullptr, 0);
    return fallback ? fallback : PROTO_NONE;
}

// aDictionary at: key ifAbsentPut: aBlock → the value if present, else store
// `aBlock value` under `key` and return it.
const proto::ProtoObject* prim_Dict_atIfAbsentPut(STRuntime& rt, proto::ProtoContext* ctx,
                                                  const proto::ProtoObject* r,
                                                  const proto::ProtoObject* const* a, int argc) {
    if (argc != 2)
        throw NativeError("at:ifAbsentPut: expects 2 args (key, block)");
    bool found = false;
    const proto::ProtoObject* v = dictLookup(ctx, mapData(rt, ctx, r), a[0], &found);
    if (found) return v;
    const proto::ProtoObject* fresh = invokeBlock(rt, ctx, a[1], nullptr, 0);
    if (!fresh) fresh = PROTO_NONE;
    TransientPin pinFresh(ctx, fresh);
    // The map is re-read after the block ran: the block is user code and may
    // have stored into this very dictionary.
    dictStore(rt, ctx, r, a[0], fresh, "at:ifAbsentPut:");
    return fresh;
}

// aDictionary at: key put: value → store the entry; return `value`.
const proto::ProtoObject* prim_Dict_atPut(STRuntime& rt, proto::ProtoContext* ctx,
                                          const proto::ProtoObject* r,
                                          const proto::ProtoObject* const* a, int argc) {
    if (argc != 2)
        throw NativeError("at:put: expects 2 args (key, value)");
    const proto::ProtoObject* value = a[1] ? a[1] : PROTO_NONE;
    dictStore(rt, ctx, r, a[0], value, "at:put:");
    return value;
}

// aDictionary removeKey: key → remove the entry, return the value. Absent key
// signals an Error.
const proto::ProtoObject* prim_Dict_removeKey(STRuntime& rt, proto::ProtoContext* ctx,
                                              const proto::ProtoObject* r,
                                              const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("removeKey: expects 1 arg (key)");
    const proto::ProtoObject* removed = dictRemove(rt, ctx, r, a[0], "removeKey:");
    if (!removed) throw ClassedErrorSignal("KeyNotFound", "Dictionary>>removeKey: key not found");
    return removed;
}

// aDictionary removeKey: key ifAbsent: aBlock → as removeKey:, but on a miss
// evaluate `aBlock` (no args) and return its value.
const proto::ProtoObject* prim_Dict_removeKeyIfAbsent(STRuntime& rt, proto::ProtoContext* ctx,
                                                      const proto::ProtoObject* r,
                                                      const proto::ProtoObject* const* a,
                                                      int argc) {
    if (argc != 2)
        throw NativeError("removeKey:ifAbsent: expects 2 args (key, block)");
    const proto::ProtoObject* removed = dictRemove(rt, ctx, r, a[0], "removeKey:ifAbsent:");
    if (!removed) {
        const proto::ProtoObject* fallback = invokeBlock(rt, ctx, a[1], nullptr, 0);
        return fallback ? fallback : PROTO_NONE;
    }
    return removed;
}

// aDictionary includesKey: key → true when the key has an entry.
const proto::ProtoObject* prim_Dict_includesKey(STRuntime& rt, proto::ProtoContext* ctx,
                                                const proto::ProtoObject* r,
                                                const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("includesKey: expects 1 arg (key)");
    bool found = false;
    dictLookup(ctx, mapData(rt, ctx, r), a[0], &found);
    return found ? PROTO_TRUE : PROTO_FALSE;
}

// aDictionary includes: value → true when at least one entry has that value.
const proto::ProtoObject* prim_Dict_includes(STRuntime& rt, proto::ProtoContext* ctx,
                                             const proto::ProtoObject* r,
                                             const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("includes: expects 1 arg (value)");
    const proto::ProtoObject* value = a[0] ? a[0] : PROTO_NONE;
    bool hit = false;
    forEachElement(rt, ctx, r, [&](const proto::ProtoObject* v) {
        if (v == value || v->partialCompare(ctx, value) == 0) { hit = true; return false; }
        return true;
    });
    return hit ? PROTO_TRUE : PROTO_FALSE;
}

// aDictionary size → number of entries.
const proto::ProtoObject* prim_Dict_size(STRuntime& rt, proto::ProtoContext* ctx,
                                         const proto::ProtoObject* r,
                                         const proto::ProtoObject* const*, int) {
    return ctx->fromLong(hashedSize(rt, ctx, r));
}

const proto::ProtoObject* prim_Dict_isEmpty(STRuntime& rt, proto::ProtoContext* ctx,
                                            const proto::ProtoObject* r,
                                            const proto::ProtoObject* const*, int) {
    return hashedSize(rt, ctx, r) == 0 ? PROTO_TRUE : PROTO_FALSE;
}

const proto::ProtoObject* prim_Dict_notEmpty(STRuntime& rt, proto::ProtoContext* ctx,
                                             const proto::ProtoObject* r,
                                             const proto::ProtoObject* const*, int) {
    return hashedSize(rt, ctx, r) != 0 ? PROTO_TRUE : PROTO_FALSE;
}

// dictForEachEntry — the shared entry walk for keysDo:/valuesDo:/etc. Calls
// `fn(key, value)` for every entry; `fn` returns false to stop early. The walk
// is over a snapshot (hashedEntries), in protoCore's ascending slot-hash order.
template <typename Fn>
void dictForEachEntry(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r, Fn&& fn) {
    std::vector<HashedEntry> entries;
    TransientPin pinSnapshot(ctx, hashedEntries(rt, ctx, r, entries));
    for (const HashedEntry& e : entries) {
        if (!fn(e.first, e.second)) return;
    }
}

// aDictionary keysDo: aBlock → evaluate the one-arg block for each key.
const proto::ProtoObject* prim_Dict_keysDo(STRuntime& rt, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* r,
                                           const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("keysDo: expects 1 arg (block)");
    const proto::ProtoObject* block = a[0];
    TransientPin pinRecv(ctx, r);
    dictForEachEntry(rt, ctx, r, [&](const proto::ProtoObject* k,
                                 const proto::ProtoObject*) {
        const proto::ProtoObject* arg0 = k;
        invokeBlock(rt, ctx, block, &arg0, 1);
        return true;
    });
    return r;
}

// aDictionary valuesDo: aBlock → evaluate the one-arg block for each value.
const proto::ProtoObject* prim_Dict_valuesDo(STRuntime& rt, proto::ProtoContext* ctx,
                                             const proto::ProtoObject* r,
                                             const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("valuesDo: expects 1 arg (block)");
    const proto::ProtoObject* block = a[0];
    TransientPin pinRecv(ctx, r);
    dictForEachEntry(rt, ctx, r, [&](const proto::ProtoObject*,
                                 const proto::ProtoObject* v) {
        const proto::ProtoObject* arg0 = v;
        invokeBlock(rt, ctx, block, &arg0, 1);
        return true;
    });
    return r;
}

// aDictionary do: aBlock → iterates the VALUES (Smalltalk convention).
const proto::ProtoObject* prim_Dict_do(STRuntime& rt, proto::ProtoContext* ctx,
                                       const proto::ProtoObject* r,
                                       const proto::ProtoObject* const* a, int argc) {
    return prim_Dict_valuesDo(rt, ctx, r, a, argc);
}

// aDictionary keysAndValuesDo: aBlock → evaluate the two-arg block (key, value)
// for each entry.
const proto::ProtoObject* prim_Dict_keysAndValuesDo(STRuntime& rt, proto::ProtoContext* ctx,
                                                    const proto::ProtoObject* r,
                                                    const proto::ProtoObject* const* a,
                                                    int argc) {
    if (argc != 1)
        throw NativeError("keysAndValuesDo: expects 1 arg (block)");
    const proto::ProtoObject* block = a[0];
    TransientPin pinRecv(ctx, r);
    dictForEachEntry(rt, ctx, r, [&](const proto::ProtoObject* k,
                                 const proto::ProtoObject* v) {
        const proto::ProtoObject* args[2] = { k, v };
        invokeBlock(rt, ctx, block, args, 2);
        return true;
    });
    return r;
}

// aDictionary associationsDo: aBlock → evaluate the one-arg block for each
// entry, passing a fresh Association.
const proto::ProtoObject* prim_Dict_associationsDo(STRuntime& rt, proto::ProtoContext* ctx,
                                                   const proto::ProtoObject* r,
                                                   const proto::ProtoObject* const* a,
                                                   int argc) {
    if (argc != 1)
        throw NativeError("associationsDo: expects 1 arg (block)");
    const proto::ProtoObject* block = a[0];
    TransientPin pinRecv(ctx, r);
    dictForEachEntry(rt, ctx, r, [&](const proto::ProtoObject* k,
                                 const proto::ProtoObject* v) {
        const proto::ProtoObject* assoc = makeAssociation(rt, ctx, k, v);
        const proto::ProtoObject* arg0 = assoc;
        invokeBlock(rt, ctx, block, &arg0, 1);
        return true;
    });
    return r;
}

// aDictionary keys → a Set of the keys.
const proto::ProtoObject* prim_Dict_keys(STRuntime& rt, proto::ProtoContext* ctx,
                                         const proto::ProtoObject* r,
                                         const proto::ProtoObject* const*, int) {
    const proto::ProtoMap* set = ctx->newMap();
    TransientPin pinSet(ctx, reinterpret_cast<const proto::ProtoObject*>(set));
    long long size = 0;
    dictForEachEntry(rt, ctx, r, [&](const proto::ProtoObject* k,
                                 const proto::ProtoObject*) {
        // Distinct dictionary keys are distinct Set elements by construction —
        // both collections decide membership with the same predicate — so the
        // count needs no presence probe.
        set = proto::hashedPut(ctx, set, stKeySemantics(), k, k);
        pinSet.reset(reinterpret_cast<const proto::ProtoObject*>(set));
        ++size;
        return true;
    });
    return makeSetInstance(rt, ctx, set, size);
}

// aDictionary values → an Array of the values.
const proto::ProtoObject* prim_Dict_values(STRuntime& rt, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* r,
                                           const proto::ProtoObject* const*, int) {
    const proto::ProtoList* out = ctx->newList();
    TransientPin pinOut(ctx, reinterpret_cast<const proto::ProtoObject*>(out));
    dictForEachEntry(rt, ctx, r, [&](const proto::ProtoObject*,
                                 const proto::ProtoObject* v) {
        out = out->appendLast(ctx, v);
        pinOut.reset(reinterpret_cast<const proto::ProtoObject*>(out));
        return true;
    });
    return makeArrayInstance(rt, ctx, out);
}

// aDictionary associations → an Array of Associations.
const proto::ProtoObject* prim_Dict_associations(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* r,
                                                 const proto::ProtoObject* const*, int) {
    const proto::ProtoList* out = ctx->newList();
    TransientPin pinOut(ctx, reinterpret_cast<const proto::ProtoObject*>(out));
    dictForEachEntry(rt, ctx, r, [&](const proto::ProtoObject* k,
                                 const proto::ProtoObject* v) {
        const proto::ProtoObject* assoc = makeAssociation(rt, ctx, k, v);
        out = out->appendLast(ctx, assoc);
        pinOut.reset(reinterpret_cast<const proto::ProtoObject*>(out));
        return true;
    });
    return makeArrayInstance(rt, ctx, out);
}

// Dictionary new → a fresh empty Dictionary.
const proto::ProtoObject* prim_Dict_classNew(STRuntime& rt, proto::ProtoContext* ctx,
                                             const proto::ProtoObject* cls,
                                             const proto::ProtoObject* const*, int) {
    return instantiateAs(rt, ctx, cls, rt.bootstrap().dictionaryProto, makeDictInstance(rt, ctx, ctx->newMap(), 0), "new");
}

// =====================  Value conversions (addendum §4.8)  ==================
//
// A Dictionary or Set and its value counterpart hold the same immutable
// snapshot: a ProtoMap reached through the hashed helper, and its entry count.
// Each conversion is one new object over that snapshot (O(1), no element is
// copied). A later write into the mutable side replaces its own `__data__`
// and never reaches the value.

// aDictionary asValueMap → a ValueMap sharing the map and the count.
const proto::ProtoObject* prim_Dict_asValueMap(STRuntime& rt, proto::ProtoContext* ctx,
                                               const proto::ProtoObject* r,
                                               const proto::ProtoObject* const*, int) {
    return makeValueMap(rt, ctx, mapData(rt, ctx, r), hashedSize(rt, ctx, r));
}

// aSet asValueSet → a ValueSet sharing the map and the count.
const proto::ProtoObject* prim_Set_asValueSet(STRuntime& rt, proto::ProtoContext* ctx,
                                              const proto::ProtoObject* r,
                                              const proto::ProtoObject* const*, int) {
    return makeValueSet(rt, ctx, mapData(rt, ctx, r), hashedSize(rt, ctx, r));
}

// aValueMap asDictionary → a new mutable Dictionary sharing the map and count.
const proto::ProtoObject* prim_ValueMap_asDictionary(STRuntime& rt, proto::ProtoContext* ctx,
                                                     const proto::ProtoObject* r,
                                                     const proto::ProtoObject* const*, int) {
    return makeDictInstance(rt, ctx, mapData(rt, ctx, r), hashedSize(rt, ctx, r));
}

// aValueSet asSet → a new mutable Set sharing the map and count.
const proto::ProtoObject* prim_ValueSet_asSet(STRuntime& rt, proto::ProtoContext* ctx,
                                              const proto::ProtoObject* r,
                                              const proto::ProtoObject* const*, int) {
    return makeSetInstance(rt, ctx, mapData(rt, ctx, r), hashedSize(rt, ctx, r));
}

// =====================  Derived iteration protocol  ========================
//
// Bound on `Collection`, inherited by every collection. Each is built on
// forEachElement + the user block.

// aCollection species → the receiver's own concrete class — the class the
// derived protocol (collect:/select:/reject:/,) builds its results from. As of
// COL-b there are two concrete sequenceable classes, so `species` is per-class:
// `Array>>species` → `Array`, `OrderedCollection>>species` → `OrderedCollection`.
// An abstract `Collection` receiver (or any object that is neither) defaults to
// `Array`. Each derived result-builder accumulates into a ProtoList and wraps it
// as an instance of this class via makeInstanceOfSpecies.
const proto::ProtoObject* prim_Collection_species(STRuntime& rt, proto::ProtoContext* ctx,
                                                  const proto::ProtoObject* r,
                                                  const proto::ProtoObject* const*, int) {
    return speciesProtoOf(rt, ctx, r);
}

// aCollection size → generic element count via forEachElement. `Array` has its
// own faster direct primitive; this serves any future collection without one.
const proto::ProtoObject* prim_Collection_size(STRuntime& rt, proto::ProtoContext* ctx,
                                               const proto::ProtoObject* r,
                                               const proto::ProtoObject* const*, int) {
    long long count = 0;
    forEachElement(rt, ctx, r, [&](const proto::ProtoObject*) {
        ++count;
        return true;
    });
    return ctx->fromLong(count);
}

const proto::ProtoObject* prim_Collection_isEmpty(STRuntime& rt, proto::ProtoContext* ctx,
                                                  const proto::ProtoObject* r,
                                                  const proto::ProtoObject* const*, int) {
    bool empty = true;
    forEachElement(rt, ctx, r, [&](const proto::ProtoObject*) {
        empty = false;
        return false;  // stop at the first element
    });
    return empty ? PROTO_TRUE : PROTO_FALSE;
}

const proto::ProtoObject* prim_Collection_notEmpty(STRuntime& rt, proto::ProtoContext* ctx,
                                                   const proto::ProtoObject* r,
                                                   const proto::ProtoObject* const*, int) {
    bool empty = true;
    forEachElement(rt, ctx, r, [&](const proto::ProtoObject*) {
        empty = false;
        return false;
    });
    return empty ? PROTO_FALSE : PROTO_TRUE;
}

// aCollection collect: aBlock → a new collection of `aBlock value: each`. The
// result is of the receiver's `species` — an OrderedCollection collect: yields
// an OrderedCollection, an Array's an Array.
const proto::ProtoObject* prim_Collection_collect(STRuntime& rt, proto::ProtoContext* ctx,
                                                  const proto::ProtoObject* r,
                                                  const proto::ProtoObject* const* a,
                                                  int argc) {
    if (argc != 1) throw NativeError("collect: expects 1 arg (block)");
    const proto::ProtoObject* block = a[0];
    const proto::ProtoList* out = ctx->newList();
    TransientPin pinOut(ctx, reinterpret_cast<const proto::ProtoObject*>(out));
    forEachElement(rt, ctx, r, [&](const proto::ProtoObject* e) {
        const proto::ProtoObject* arg0 = e;
        const proto::ProtoObject* mapped = invokeBlock(rt, ctx, block, &arg0, 1);
        out = out->appendLast(ctx, mapped ? mapped : PROTO_NONE);
        pinOut.reset(reinterpret_cast<const proto::ProtoObject*>(out));
        return true;
    });
    return makeInstanceOfSpecies(rt, ctx, speciesProtoOf(rt, ctx, r), out);
}

// aCollection select: aBlock → a new collection (of the receiver's `species`)
// of the elements for which the block answers true. `reject:` keeps the
// elements for which it answers false.
const proto::ProtoObject* selectReject(STRuntime& rt, proto::ProtoContext* ctx,
                                       const proto::ProtoObject* r,
                                       const proto::ProtoObject* const* a, int argc,
                                       bool keepWhenTrue, const char* sel) {
    if (argc != 1) throw NativeError(std::string(sel) + " expects 1 arg (block)");
    const proto::ProtoObject* block = a[0];
    const proto::ProtoList* out = ctx->newList();
    TransientPin pinOut(ctx, reinterpret_cast<const proto::ProtoObject*>(out));
    forEachElement(rt, ctx, r, [&](const proto::ProtoObject* e) {
        const proto::ProtoObject* arg0 = e;
        const proto::ProtoObject* keep = invokeBlock(rt, ctx, block, &arg0, 1);
        bool isTrue = (keep == PROTO_TRUE);
        if (isTrue == keepWhenTrue) {
            out = out->appendLast(ctx, e);
            pinOut.reset(reinterpret_cast<const proto::ProtoObject*>(out));
        }
        return true;
    });
    return makeInstanceOfSpecies(rt, ctx, speciesProtoOf(rt, ctx, r), out);
}

const proto::ProtoObject* prim_Collection_select(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* r,
                                                 const proto::ProtoObject* const* a,
                                                 int argc) {
    return selectReject(rt, ctx, r, a, argc, /*keepWhenTrue=*/true, "select:");
}

const proto::ProtoObject* prim_Collection_reject(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* r,
                                                 const proto::ProtoObject* const* a,
                                                 int argc) {
    return selectReject(rt, ctx, r, a, argc, /*keepWhenTrue=*/false, "reject:");
}

// aCollection detect: aBlock → the first element the block answers true for.
// No match signals an Error (catchable by `on: Error do:`).
const proto::ProtoObject* prim_Collection_detect(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* r,
                                                 const proto::ProtoObject* const* a,
                                                 int argc) {
    if (argc != 1) throw NativeError("detect: expects 1 arg (block)");
    const proto::ProtoObject* block = a[0];
    const proto::ProtoObject* found = nullptr;
    forEachElement(rt, ctx, r, [&](const proto::ProtoObject* e) {
        const proto::ProtoObject* arg0 = e;
        if (invokeBlock(rt, ctx, block, &arg0, 1) == PROTO_TRUE) {
            found = e;
            return false;  // stop
        }
        return true;
    });
    if (!found)
        throw ClassedErrorSignal("NotFound", "detect: no element satisfies the block");
    return found;
}

// aCollection detect: aBlock ifNone: noneBlock → the first match, or the value
// of `noneBlock` when nothing matches.
const proto::ProtoObject* prim_Collection_detectIfNone(STRuntime& rt, proto::ProtoContext* ctx,
                                                       const proto::ProtoObject* r,
                                                       const proto::ProtoObject* const* a,
                                                       int argc) {
    if (argc != 2)
        throw NativeError("detect:ifNone: expects 2 args (block, none-block)");
    const proto::ProtoObject* block     = a[0];
    const proto::ProtoObject* noneBlock = a[1];
    const proto::ProtoObject* found = nullptr;
    forEachElement(rt, ctx, r, [&](const proto::ProtoObject* e) {
        const proto::ProtoObject* arg0 = e;
        if (invokeBlock(rt, ctx, block, &arg0, 1) == PROTO_TRUE) {
            found = e;
            return false;
        }
        return true;
    });
    if (found) return found;
    const proto::ProtoObject* fallback = invokeBlock(rt, ctx, noneBlock, nullptr, 0);
    return fallback ? fallback : PROTO_NONE;
}

// aCollection inject: start into: aBlock → fold. `acc` starts at `start`; each
// element updates it via `aBlock value: acc value: each`.
const proto::ProtoObject* prim_Collection_injectInto(STRuntime& rt, proto::ProtoContext* ctx,
                                                     const proto::ProtoObject* r,
                                                     const proto::ProtoObject* const* a,
                                                     int argc) {
    if (argc != 2)
        throw NativeError("inject:into: expects 2 args (start, block)");
    const proto::ProtoObject* acc   = a[0] ? a[0] : PROTO_NONE;
    const proto::ProtoObject* block = a[1];
    TransientPin pinAcc(ctx, acc);
    forEachElement(rt, ctx, r, [&](const proto::ProtoObject* e) {
        const proto::ProtoObject* args2[2] = { acc, e };
        const proto::ProtoObject* next = invokeBlock(rt, ctx, block, args2, 2);
        acc = next ? next : PROTO_NONE;
        pinAcc.reset(acc);
        return true;
    });
    return acc;
}

// aSequence sort: aBlock (sort, with no argument: <=) → sorts an Array or an
// OrderedCollection in place, stably, and answers it. aBlock answers true when
// its first argument may precede its second (Pharo's sortBlock); the strict
// order std::stable_sort needs is "b may not precede a". The elements are
// copied into a C++ vector for the sort; the list they came from is pinned
// for the whole sort (see prim_Seq_sort), since the sort block may store into
// the receiver and leave that list reachable from nothing else.
const proto::ProtoObject* sendDynamicForSort(STRuntime& rt, proto::ProtoContext* ctx,
                                             const proto::ProtoObject* recv,
                                             const proto::ProtoObject* arg) {
    bool understood = false;
    const proto::ProtoObject* args1[1] = { arg };
    const proto::ProtoObject* r = sendDynamic(
        rt, ctx, recv, rt.bootstrap().sym.lessOrEqual, args1, 1, &understood);
    if (!understood) throw NativeError("sort: elements do not understand <=");
    return r;
}

const proto::ProtoObject* prim_Seq_sort(STRuntime& rt, proto::ProtoContext* ctx,
                                        const proto::ProtoObject* r,
                                        const proto::ProtoObject* const* a, int argc) {
    if (!isListBacked(rt, ctx, r))
        throw NativeError("sort: needs an Array or an OrderedCollection (use sorted)");
    const proto::ProtoObject* block = (argc >= 1 && a[0] && a[0] != PROTO_NONE) ? a[0] : nullptr;
    const char* selector = block ? "sort:" : "sort";
    // A read-only receiver (a literal Array, D76) is refused before the sort
    // block runs, so none of its side effects happen; the comparison of the
    // write's answer below still guards every other receiver.
    if (!receiverIsWritable(rt, ctx, r)) refuseImmutableCollectionWrite(rt, ctx, r, selector);
    const proto::ProtoList* sorted = sortedListOf(rt, ctx, arrayData(rt, ctx, r), block);
    TransientPin pinSorted(ctx, reinterpret_cast<const proto::ProtoObject*>(sorted));
    if (const_cast<proto::ProtoObject*>(r)->setAttribute(ctx, dataKey(rt), sorted->asObject(ctx)) != r)
        refuseImmutableCollectionWrite(rt, ctx, r, selector);
    return r;
}

// =====================  Range replacement  ================================
//
// replaceFrom:to:with: (and its startingAt: variant) and
// copyReplaceFrom:to:with: build one new store per call out of protoCore
// slices: getSlice of the elements before the range, the replacement, and
// getSlice of the elements after it, joined with extend. The kept elements are
// shared, never copied one by one.

// The arguments `start` and `stop` checked against a receiver of `n` elements:
// 1 <= start <= n + 1 and start - 1 <= stop <= n (stop = start - 1 is the
// empty range before start). `who` names the method in the error text.
void replaceRange(proto::ProtoContext* ctx, const proto::ProtoObject* startArg,
                  const proto::ProtoObject* stopArg, long long n, const std::string& who,
                  long long& start, long long& stop) {
    const IndexArg from = indexArg(ctx, startArg, who.c_str());
    const IndexArg to = indexArg(ctx, stopArg, who.c_str());
    start = from.value;
    stop = to.value;
    if (start < 1 || start > n + 1 || stop < start - 1 || stop > n)
        throw ClassedErrorSignal("SubscriptOutOfBounds",
            who + " range " + from.text(ctx) + " to " + to.text(ctx) +
            " out of bounds (size " + std::to_string(n) + ")");
}

// The elements of a replacement as a list, read without creating a mutable.
// Only a sequence has an order to write: an Array or OrderedCollection (or a
// subclass of either) and a ValueSequence answer the list they hold (no
// per-element work), and an Interval is read as
// collectionElementsWithoutMutable reads it. Any other collection (Set, Bag,
// Dictionary, the hashed values, a String, a ByteArray, a user collection) is
// refused with a hint to send it asArray, and so is anything that is no
// collection at all. The answer is unpinned: the caller pins it before
// allocating.
const proto::ProtoList* replacementList(STRuntime& rt, proto::ProtoContext* ctx,
                                        const proto::ProtoObject* replacement, const std::string& who) {
    const Bootstrap& b = rt.bootstrap();
    if (replacement && replacement != PROTO_NONE && !isClassObject(rt, ctx, replacement)) {
        if (isArrayOrOrdered(rt, ctx, replacement) || isValueSequence(rt, ctx, replacement))
            return arrayData(rt, ctx, replacement);
        if (isIntervalBacked(rt, ctx, replacement)) {
            std::vector<const proto::ProtoObject*> elements;
            const proto::ProtoObject* snapshot = nullptr;
            if (collectionElementsWithoutMutable(rt, ctx, replacement, elements, snapshot)) {
                TransientPin pinSnapshot(ctx, snapshot);
                const proto::ProtoList* list = ctx->newList();
                TransientPin pinList(ctx, reinterpret_cast<const proto::ProtoObject*>(list));
                for (const proto::ProtoObject* e : elements) {
                    list = list->appendLast(ctx, e);
                    pinList.reset(reinterpret_cast<const proto::ProtoObject*>(list));
                }
                return list;
            }
        }
        if (proto::ProtoObject::isStringTagFast(replacement)
            || descendsFrom(ctx, replacement, b.byteArrayProto, b.objectProto)
            || descendsFrom(ctx, replacement, b.collectionProto, b.objectProto))
            throw ClassedErrorSignal("InvalidArgument",
                who + " the replacement is not a sequence; send it asArray first");
    }
    throw ClassedErrorSignal("InvalidArgument", who + " the replacement: a sequence was expected");
}

// "1 element", "2 elements".
std::string elementCount(long long n) {
    return std::to_string(n) + (n == 1 ? " element" : " elements");
}

// `data` with the elements start..stop (1-based, already checked) replaced by
// the elements of `middle`. The answer is unpinned.
const proto::ProtoList* spliceList(proto::ProtoContext* ctx, const proto::ProtoList* data,
                                   long long start, long long stop, const proto::ProtoList* middle) {
    const proto::ProtoList* head = data->getSlice(ctx, 0, listIndex(start - 1));
    TransientPin pinHead(ctx, reinterpret_cast<const proto::ProtoObject*>(head));
    const proto::ProtoList* joined = head->extend(ctx, middle);
    TransientPin pinJoined(ctx, reinterpret_cast<const proto::ProtoObject*>(joined));
    const proto::ProtoList* tail =
        data->getSlice(ctx, listIndex(stop), listIndex(static_cast<long long>(data->getSize(ctx))));
    TransientPin pinTail(ctx, reinterpret_cast<const proto::ProtoObject*>(tail));
    return joined->extend(ctx, tail);
}

// anArray replaceFrom: start to: stop with: replacement [startingAt: repStart]
// → the receiver, its elements start..stop replaced by stop - start + 1
// elements of the replacement: all of it (its size must match), or those from
// repStart on. The store is rebound once, so a read-only literal Array refuses
// the whole write.
const proto::ProtoObject* prim_Seq_replaceFromTo(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* r,
                                                 const proto::ProtoObject* const* a, int argc) {
    if (argc != 3 && argc != 4)
        throw NativeError("replaceFrom:to:with: expects 3 or 4 args");
    const char* selector = argc == 4 ? "replaceFrom:to:with:startingAt:" : "replaceFrom:to:with:";
    const std::string who = std::string("SequenceableCollection>>") + selector;
    if (!isListBacked(rt, ctx, r))
        throw NativeError(who + " needs an Array or an OrderedCollection");
    const proto::ProtoList* data = arrayData(rt, ctx, r);
    TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    long long start = 0;
    long long stop = 0;
    replaceRange(ctx, a[0], a[1], static_cast<long long>(data->getSize(ctx)), who, start, stop);
    const long long count = stop - start + 1;
    const proto::ProtoList* replacement = replacementList(rt, ctx, a[2], who);
    TransientPin pinReplacement(ctx, reinterpret_cast<const proto::ProtoObject*>(replacement));
    const long long size = static_cast<long long>(replacement->getSize(ctx));
    if (argc == 4) {
        const IndexArg repStart = indexArg(ctx, a[3], who.c_str());
        if (repStart.value < 1 || repStart.value - 1 > size - count)
            throw ClassedErrorSignal("SubscriptOutOfBounds",
                who + " " + elementCount(count) + " from " + repStart.text(ctx) +
                " out of bounds (replacement size " + std::to_string(size) + ")");
        replacement = replacement->getSlice(ctx, listIndex(repStart.value - 1),
                                            listIndex(repStart.value - 1 + count));
        pinReplacement.reset(reinterpret_cast<const proto::ProtoObject*>(replacement));
    } else if (size != count) {
        throw NativeError(who + " the replacement has " + elementCount(size) +
                          " but the range " + std::to_string(start) + " to " +
                          std::to_string(stop) + " holds " + std::to_string(count));
    }
    setData(rt, ctx, r, spliceList(ctx, data, start, stop, replacement), selector);
    return r;
}

// aCollection copyReplaceFrom: start to: stop with: replacement → a new
// collection of the receiver's species (never the receiver) with the elements
// start..stop replaced by all the elements of the replacement, whatever its
// size. Bound on Array, OrderedCollection and ValueSequence.
const proto::ProtoObject* prim_Seq_copyReplaceFromTo(STRuntime& rt, proto::ProtoContext* ctx,
                                                     const proto::ProtoObject* r,
                                                     const proto::ProtoObject* const* a, int argc) {
    if (argc != 3) throw NativeError("copyReplaceFrom:to:with: expects 3 args");
    const std::string who = "SequenceableCollection>>copyReplaceFrom:to:with:";
    if (!isListBacked(rt, ctx, r))
        throw NativeError(who + " needs an Array, an OrderedCollection or a ValueSequence");
    const proto::ProtoList* data = arrayData(rt, ctx, r);
    TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    long long start = 0;
    long long stop = 0;
    replaceRange(ctx, a[0], a[1], static_cast<long long>(data->getSize(ctx)), who, start, stop);
    const proto::ProtoList* replacement = replacementList(rt, ctx, a[2], who);
    TransientPin pinReplacement(ctx, reinterpret_cast<const proto::ProtoObject*>(replacement));
    const proto::ProtoList* spliced = spliceList(ctx, data, start, stop, replacement);
    TransientPin pinSpliced(ctx, reinterpret_cast<const proto::ProtoObject*>(spliced));
    return makeInstanceOfSpecies(rt, ctx, speciesProtoOf(rt, ctx, r), spliced);
}

// aCollection do: aBlock separatedBy: sepBlock → run `aBlock` for each element;
// run `sepBlock` (no args) between consecutive elements. Returns the receiver.
const proto::ProtoObject* prim_Collection_doSeparatedBy(STRuntime& rt, proto::ProtoContext* ctx,
                                                        const proto::ProtoObject* r,
                                                        const proto::ProtoObject* const* a,
                                                        int argc) {
    if (argc != 2)
        throw NativeError("do:separatedBy: expects 2 args (block, sep-block)");
    const proto::ProtoObject* block    = a[0];
    const proto::ProtoObject* sepBlock = a[1];
    TransientPin pinRecv(ctx, r);
    bool first = true;
    forEachElement(rt, ctx, r, [&](const proto::ProtoObject* e) {
        if (!first) invokeBlock(rt, ctx, sepBlock, nullptr, 0);
        first = false;
        const proto::ProtoObject* arg0 = e;
        invokeBlock(rt, ctx, block, &arg0, 1);
        return true;
    });
    return r;
}

// aCollection count: aBlock → how many elements the block answers true for.
const proto::ProtoObject* prim_Collection_count(STRuntime& rt, proto::ProtoContext* ctx,
                                                const proto::ProtoObject* r,
                                                const proto::ProtoObject* const* a,
                                                int argc) {
    if (argc != 1) throw NativeError("count: expects 1 arg (block)");
    const proto::ProtoObject* block = a[0];
    long long n = 0;
    forEachElement(rt, ctx, r, [&](const proto::ProtoObject* e) {
        const proto::ProtoObject* arg0 = e;
        if (invokeBlock(rt, ctx, block, &arg0, 1) == PROTO_TRUE) ++n;
        return true;
    });
    return ctx->fromLong(n);
}

// aCollection anySatisfy: aBlock → true if the block answers true for any
// element. allSatisfy: → true if it answers true for every element.
const proto::ProtoObject* prim_Collection_anySatisfy(STRuntime& rt, proto::ProtoContext* ctx,
                                                     const proto::ProtoObject* r,
                                                     const proto::ProtoObject* const* a,
                                                     int argc) {
    if (argc != 1) throw NativeError("anySatisfy: expects 1 arg (block)");
    const proto::ProtoObject* block = a[0];
    bool any = false;
    forEachElement(rt, ctx, r, [&](const proto::ProtoObject* e) {
        const proto::ProtoObject* arg0 = e;
        if (invokeBlock(rt, ctx, block, &arg0, 1) == PROTO_TRUE) {
            any = true;
            return false;
        }
        return true;
    });
    return any ? PROTO_TRUE : PROTO_FALSE;
}

const proto::ProtoObject* prim_Collection_allSatisfy(STRuntime& rt, proto::ProtoContext* ctx,
                                                     const proto::ProtoObject* r,
                                                     const proto::ProtoObject* const* a,
                                                     int argc) {
    if (argc != 1) throw NativeError("allSatisfy: expects 1 arg (block)");
    const proto::ProtoObject* block = a[0];
    bool all = true;
    forEachElement(rt, ctx, r, [&](const proto::ProtoObject* e) {
        const proto::ProtoObject* arg0 = e;
        if (invokeBlock(rt, ctx, block, &arg0, 1) != PROTO_TRUE) {
            all = false;
            return false;
        }
        return true;
    });
    return all ? PROTO_TRUE : PROTO_FALSE;
}

// aCollection , aCollection → a new collection (of the receiver's `species`)
// with the receiver's elements followed by the argument's.
const proto::ProtoObject* prim_Collection_concat(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* r,
                                                 const proto::ProtoObject* const* a,
                                                 int argc) {
    if (argc != 1) throw NativeError(", expects 1 arg (collection)");
    const proto::ProtoList* out = ctx->newList();
    TransientPin pinOut(ctx, reinterpret_cast<const proto::ProtoObject*>(out));
    forEachElement(rt, ctx, r, [&](const proto::ProtoObject* e) {
        out = out->appendLast(ctx, e);
        pinOut.reset(reinterpret_cast<const proto::ProtoObject*>(out));
        return true;
    });
    forEachElement(rt, ctx, a[0], [&](const proto::ProtoObject* e) {
        out = out->appendLast(ctx, e);
        pinOut.reset(reinterpret_cast<const proto::ProtoObject*>(out));
        return true;
    });
    return makeInstanceOfSpecies(rt, ctx, speciesProtoOf(rt, ctx, r), out);
}

// aCollection asArray → a new Array of the receiver's elements. For an Array
// receiver this is a copy; for any other collection it is the canonical
// conversion into the sequenceable world.
const proto::ProtoObject* prim_Collection_asArray(STRuntime& rt, proto::ProtoContext* ctx,
                                                  const proto::ProtoObject* r,
                                                  const proto::ProtoObject* const*, int) {
    const proto::ProtoList* out = ctx->newList();
    TransientPin pinOut(ctx, reinterpret_cast<const proto::ProtoObject*>(out));
    forEachElement(rt, ctx, r, [&](const proto::ProtoObject* e) {
        out = out->appendLast(ctx, e);
        pinOut.reset(reinterpret_cast<const proto::ProtoObject*>(out));
        return true;
    });
    return makeArrayInstance(rt, ctx, out);
}

// =====================  Interval base operations  ==========================
//
// COL-e: an `Interval` is LAZY and READ-ONLY — no `add:` / `at:put:`. Each
// base operation reads the `start`/`stop`/`step` bounds and computes its
// answer; no element is ever materialised except by `do:` (one at a time) or
// the derived protocol (via `forEachElement`'s lazy arm).

// anInterval size → element count (a SmallInteger), never negative.
const proto::ProtoObject* prim_Interval_size(STRuntime& rt, proto::ProtoContext* ctx,
                                             const proto::ProtoObject* r,
                                             const proto::ProtoObject* const*, int) {
    long long start = intervalAttr(rt, ctx, r, intervalStartKey(rt), 1);
    long long stop  = intervalAttr(rt, ctx, r, intervalStopKey(rt), 0);
    long long step  = intervalAttr(rt, ctx, r, intervalStepKey(rt), 1);
    return ctx->fromLong(intervalSize(start, stop, step));
}

// anInterval isEmpty → true when size = 0.
const proto::ProtoObject* prim_Interval_isEmpty(STRuntime& rt, proto::ProtoContext* ctx,
                                                const proto::ProtoObject* r,
                                                const proto::ProtoObject* const*, int) {
    long long start = intervalAttr(rt, ctx, r, intervalStartKey(rt), 1);
    long long stop  = intervalAttr(rt, ctx, r, intervalStopKey(rt), 0);
    long long step  = intervalAttr(rt, ctx, r, intervalStepKey(rt), 1);
    return intervalSize(start, stop, step) == 0 ? PROTO_TRUE : PROTO_FALSE;
}

// anInterval notEmpty → true when size > 0.
const proto::ProtoObject* prim_Interval_notEmpty(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* r,
                                                 const proto::ProtoObject* const*, int) {
    long long start = intervalAttr(rt, ctx, r, intervalStartKey(rt), 1);
    long long stop  = intervalAttr(rt, ctx, r, intervalStopKey(rt), 0);
    long long step  = intervalAttr(rt, ctx, r, intervalStepKey(rt), 1);
    return intervalSize(start, stop, step) != 0 ? PROTO_TRUE : PROTO_FALSE;
}

// anInterval at: index → the 1-based element `start + (index-1)*step`. Out of
// range `1..size` signals an Error (via std::runtime_error → translate).
const proto::ProtoObject* prim_Interval_at(STRuntime& rt, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* r,
                                           const proto::ProtoObject* const* a,
                                           int argc) {
    if (argc != 1) throw NativeError("at: expects 1 arg (index)");
    long long start = intervalAttr(rt, ctx, r, intervalStartKey(rt), 1);
    long long stop  = intervalAttr(rt, ctx, r, intervalStopKey(rt), 0);
    long long step  = intervalAttr(rt, ctx, r, intervalStepKey(rt), 1);
    long long n     = intervalSize(start, stop, step);
    const IndexArg index = indexArg(ctx, a[0], "Interval>>at:");
    long long idx1  = index.value;                   // 1-based
    if (idx1 < 1 || idx1 > n) {
        throw ClassedErrorSignal("SubscriptOutOfBounds",
            "Interval>>at: index " + index.text(ctx) +
            " out of range 1.." + std::to_string(n));
    }
    return ctx->fromLong(start + (idx1 - 1) * step);
}

// anInterval first → the first element (`start`). An empty Interval signals
// an Error.
const proto::ProtoObject* prim_Interval_first(STRuntime& rt, proto::ProtoContext* ctx,
                                              const proto::ProtoObject* r,
                                              const proto::ProtoObject* const*, int) {
    long long start = intervalAttr(rt, ctx, r, intervalStartKey(rt), 1);
    long long stop  = intervalAttr(rt, ctx, r, intervalStopKey(rt), 0);
    long long step  = intervalAttr(rt, ctx, r, intervalStepKey(rt), 1);
    if (intervalSize(start, stop, step) == 0)
        throw NativeError("Interval>>first: interval is empty");
    return ctx->fromLong(start);
}

// anInterval last → the last element (`start + (size-1)*step`). An empty
// Interval signals an Error.
const proto::ProtoObject* prim_Interval_last(STRuntime& rt, proto::ProtoContext* ctx,
                                             const proto::ProtoObject* r,
                                             const proto::ProtoObject* const*, int) {
    long long start = intervalAttr(rt, ctx, r, intervalStartKey(rt), 1);
    long long stop  = intervalAttr(rt, ctx, r, intervalStopKey(rt), 0);
    long long step  = intervalAttr(rt, ctx, r, intervalStepKey(rt), 1);
    long long n     = intervalSize(start, stop, step);
    if (n == 0)
        throw NativeError("Interval>>last: interval is empty");
    return ctx->fromLong(start + (n - 1) * step);
}

// anInterval do: aBlock → lazily evaluate the one-arg block for each element,
// striding from `start` by `step`. Returns the receiver.
const proto::ProtoObject* prim_Interval_do(STRuntime& rt, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* r,
                                           const proto::ProtoObject* const* a,
                                           int argc) {
    if (argc != 1) throw NativeError("do: expects 1 arg (block)");
    const proto::ProtoObject* block = a[0];
    TransientPin pinRecv(ctx, r);
    forEachElement(rt, ctx, r, [&](const proto::ProtoObject* e) {
        const proto::ProtoObject* arg0 = e;
        invokeBlock(rt, ctx, block, &arg0, 1);
        return true;
    });
    return r;
}

// =====================  Interval copies and basicNew  ======================
//
// The generic basicNew answers a mutable object; for Interval itself it
// answers an immutable one (addendum §5.5), and so does Interval's
// shallowCopy, whose copy is still another object, as before. The generic
// shallowCopy, which a super send from an extension method reaches, answers
// an immutable Interval itself (S59). An instance of a program's subclass of
// Interval is an ordinary mutable object and keeps the generic behaviour.

// anInterval __copyInterval → another immutable Interval with the same bounds
// (private; Interval>>shallowCopy of collection.st sends it when the receiver's
// class is Interval itself).
const proto::ProtoObject* prim_Interval_copy(STRuntime& rt, proto::ProtoContext* ctx,
                                             const proto::ProtoObject* r,
                                             const proto::ProtoObject* const*, int) {
    const proto::ProtoObject* start = nativeIntervalStart(rt, ctx, r);
    // Interval basicNew: no bounds to copy.
    if (!start) return kernelImmutableEmptyForm(rt, ctx, rt.bootstrap().intervalProto);
    return makeIntervalInstance(rt, ctx, start->asLong(ctx),
                                intervalAttr(rt, ctx, r, intervalStopKey(rt), 0),
                                intervalAttr(rt, ctx, r, intervalStepKey(rt), 1));
}

// Interval basicNew → an immutable Interval without bounds, which reads as
// empty, as the mutable one did. A user subclass's basicNew falls through to
// the generic allocator (the instance template, whose cold path refuses a
// value class).
const proto::ProtoObject* prim_Interval_classBasicNew(STRuntime& rt, proto::ProtoContext* ctx,
                                                      const proto::ProtoObject* cls,
                                                      const proto::ProtoObject* const*, int) {
    if (cls == rt.bootstrap().intervalProto) return kernelImmutableEmptyForm(rt, ctx, cls);
    return newInstance(rt, ctx, cls);
}

// aClass __immutableIntervalFrom: start to: stop by: step → an immutable
// instance of aClass whose instance variables start, stop and step hold the
// arguments, written in one setAttributes on the class's immutable instance
// template (the value template, cached on the class), so the birth makes no
// mutable (0.20.1, maintainer decision 3b; addendum §5.5). Private: the
// kernel's NumericInterval class sends it for NumericInterval itself (its
// from:to:by:, basicNew and shallowCopy); a program's subclass keeps the
// mutable instance basicNew makes. A nil argument leaves its variable unset,
// as basicNew does. The arguments stay rooted by the sender's frame.
//
// No rule reserves `__` selectors, so a program can send it too: every
// receiver but the kernel's NumericInterval, compared by identity with the
// class captured at kernel load, is refused (Interval and a program's
// subclass of either would get a malformed or an immutable instance), and so
// is a zero SmallInteger or Float step, with from:to:by:'s text. A zero of
// another numeric kind is left to from:to:by:, the only kernel sender that
// passes a program's step, whose `aStep = 0` test runs first.
const proto::ProtoObject* prim_Interval_classImmutableFrom(STRuntime& rt, proto::ProtoContext* ctx,
                                                           const proto::ProtoObject* cls,
                                                           const proto::ProtoObject* const* a,
                                                           int argc) {
    if (argc != 3) throw NativeError("__immutableIntervalFrom:to:by: expects 3 args");
    const Bootstrap& b = rt.bootstrap();
    if (!b.numericIntervalClass || cls != b.numericIntervalClass) {
        const proto::ProtoObject* n = cls ? cls->getOwnAttributeDirect(ctx, b.sym.className) : nullptr;
        const proto::ProtoString* str = n && n != PROTO_NONE ? n->asString(ctx) : nullptr;
        throw ClassedErrorSignal("Error",
            "__immutableIntervalFrom:to:by: builds only the kernel's NumericInterval, not "
            + (str ? str->toStdString(ctx) : std::string("this class")) + "; send from:to:by:");
    }
    const proto::ProtoObject* step = a[2];
    if (step && step != PROTO_NONE
        && ((step->isInteger(ctx) && proto::isSmallInt(step) && proto::asSmallInt(step) == 0)
            || (step->isFloat(ctx) && step->asDouble(ctx) == 0.0)))
        throw ClassedErrorSignal("Error", "the step of an Interval must not be zero");
    const proto::ProtoObject* tmpl = valueTemplate(rt, ctx, cls);
    if (!tmpl) throw NativeError("__immutableIntervalFrom:to:by: expects a class");
    TransientPin pinTmpl(ctx, tmpl);
    static const char* const names[3] = {"_iv_start", "_iv_stop", "_iv_step"};
    const proto::ProtoString* keys[3];
    const proto::ProtoObject* values[3];
    unsigned n = 0;
    for (int i = 0; i < 3; ++i) {
        if (!a[i] || a[i] == PROTO_NONE) continue;
        keys[n] = proto::ProtoString::createSymbol(ctx, names[i]);   // interned: perennial
        values[n] = a[i];
        ++n;
    }
    if (n == 0) return tmpl->newClone(ctx, /*isMutable=*/false);
    return tmpl->setAttributes(ctx, n, keys, values);
}

} // namespace (the definition below is exported through CollectionSupport.h)

const proto::ProtoObject* copyNumericIntervalWithFields(STRuntime& rt, proto::ProtoContext* ctx,
                                                        const proto::ProtoObject* r,
                                                        const std::vector<const proto::ProtoString*>& keys,
                                                        const std::vector<const proto::ProtoObject*>& values) {
    static const char* const names[3] = {"_iv_start", "_iv_stop", "_iv_step"};
    const proto::ProtoObject* args[3];
    for (int i = 0; i < 3; ++i) {
        const proto::ProtoString* key = proto::ProtoString::createSymbol(ctx, names[i]);
        const proto::ProtoObject* v = r->getOwnAttributeDirect(ctx, key);
        for (std::size_t j = 0; j < keys.size(); ++j)
            if (keys[j] == key) v = values[j];
        args[i] = v ? v : PROTO_NONE;
    }
    return prim_Interval_classImmutableFrom(rt, ctx, rt.bootstrap().numericIntervalClass, args, 3);
}

const proto::ProtoObject* kernelImmutableEmptyForm(STRuntime& rt, proto::ProtoContext* ctx,
                                                   const proto::ProtoObject* cls) {
    const Bootstrap& b = rt.bootstrap();
    if (!cls || cls == PROTO_NONE) return nullptr;
    if (cls == b.associationProto) return makeAssociation(rt, ctx, PROTO_NONE, PROTO_NONE);
    if (cls == b.intervalProto) return b.intervalProto->newChild(ctx, /*isMutable=*/false);
    if (b.numericIntervalClass && cls == b.numericIntervalClass) {
        const proto::ProtoObject* none[3] = {PROTO_NONE, PROTO_NONE, PROTO_NONE};
        return prim_Interval_classImmutableFrom(rt, ctx, cls, none, 3);
    }
    // The kernel's Fraction, by identity, and a class that inherits from it
    // (a program's subclass, a class given it as a mixin), by a chain read
    // on this cold path: the immutable Fraction without parts, of that class
    // (D84, the String rule of S60).
    if (b.fractionClass && isFractionClass(rt, ctx, cls))
        return makeImmutableFraction(rt, ctx, cls, PROTO_NONE, PROTO_NONE);
    if (cls == b.valueSequenceProto) return makeValueSequence(rt, ctx, ctx->newList());
    if (cls == b.valueMapProto) return makeValueMap(rt, ctx, ctx->newMap(), 0);
    if (cls == b.valueSetProto) return makeValueSet(rt, ctx, ctx->newMap(), 0);
    // String, Symbol and a program's subclass of either: a string cell,
    // whose class is always String (S60). A chain read, past the identity
    // tests: no ordinary class reaches it on a warm path.
    if (b.stringProto && inheritsFromProto(ctx, cls, b.stringProto, b.objectProto))
        return ctx->fromUTF8String("");
    return nullptr;
}

namespace {

// String basicNew (and Symbol's, and a program subclass's) → '' (S60): a
// String has no uninitialised form, and protoST has no empty Symbol, so a
// Symbol answers the empty String, as Symbol new does.
const proto::ProtoObject* prim_String_classBasicNew(STRuntime& rt, proto::ProtoContext* ctx,
                                                    const proto::ProtoObject*,
                                                    const proto::ProtoObject* const*, int) {
    return kernelImmutableEmptyForm(rt, ctx, rt.bootstrap().stringProto);
}

// =====================  Number iteration — to:/to:by:/to:do:/to:by:do:  ====
//
// COL-e: bound on `numberProto` so every numeric receiver inherits them
// (protoST currently has integers only, but the binding follows the shared
// prototype rather than `smallIntegerProto`). `to:` / `to:by:` build a lazy
// `Interval`; `to:do:` / `to:by:do:` iterate inline — the common Smalltalk
// loop — and return the receiver.

// aNumber to: stop → an Interval [receiver .. stop] with step 1.
const proto::ProtoObject* prim_Number_to(STRuntime& rt, proto::ProtoContext* ctx,
                                         const proto::ProtoObject* r,
                                         const proto::ProtoObject* const* a,
                                         int argc) {
    if (argc != 1) throw NativeError("to: expects 1 arg (stop)");
    return makeIntervalInstance(rt, ctx, r->asLong(ctx), a[0]->asLong(ctx), 1);
}

// aNumber to: stop by: step → an Interval with the given stride.
const proto::ProtoObject* prim_Number_toBy(STRuntime& rt, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* r,
                                           const proto::ProtoObject* const* a,
                                           int argc) {
    if (argc != 2) throw NativeError("to:by: expects 2 args (stop, step)");
    return makeIntervalInstance(rt, ctx,
                                r->asLong(ctx), a[0]->asLong(ctx), a[1]->asLong(ctx));
}

// aNumber to: stop do: aBlock → iterate from the receiver by 1 while <= stop,
// evaluating `aBlock value: i`. Returns the receiver.
const proto::ProtoObject* prim_Number_toDo(STRuntime& rt, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* r,
                                           const proto::ProtoObject* const* a,
                                           int argc) {
    if (argc != 2) throw NativeError("to:do: expects 2 args (stop, block)");
    long long start = r->asLong(ctx);
    long long stop  = a[0]->asLong(ctx);
    const proto::ProtoObject* block = a[1];
    TransientPin pinRecv(ctx, r);
    for (long long i = start; i <= stop; ++i) {
        const proto::ProtoObject* arg0 = ctx->fromLong(i);
        invokeBlock(rt, ctx, block, &arg0, 1);
    }
    return r;
}

// aNumber to: stop by: step do: aBlock → iterate with an explicit stride. For
// `step > 0` while <= stop, for `step < 0` while >= stop. Returns the receiver.
const proto::ProtoObject* prim_Number_toByDo(STRuntime& rt, proto::ProtoContext* ctx,
                                             const proto::ProtoObject* r,
                                             const proto::ProtoObject* const* a,
                                             int argc) {
    if (argc != 3)
        throw NativeError("to:by:do: expects 3 args (stop, step, block)");
    long long start = r->asLong(ctx);
    long long stop  = a[0]->asLong(ctx);
    long long step  = a[1]->asLong(ctx);
    const proto::ProtoObject* block = a[2];
    if (step == 0) throw NativeError("to:by:do: step must be non-zero");
    TransientPin pinRecv(ctx, r);
    if (step > 0) {
        for (long long i = start; i <= stop; i += step) {
            const proto::ProtoObject* arg0 = ctx->fromLong(i);
            invokeBlock(rt, ctx, block, &arg0, 1);
        }
    } else {
        for (long long i = start; i >= stop; i += step) {
            const proto::ProtoObject* arg0 = ctx->fromLong(i);
            invokeBlock(rt, ctx, block, &arg0, 1);
        }
    }
    return r;
}

} // namespace

void installCollectionPrimitives(STRuntime& rt) {
    auto& b   = rt.bootstrap();

    // --- Array base operations — bound on the Array prototype --------------
    bindPrimitive(rt, b.arrayProto, "size",
                  primitiveMethod<prim_Array_size>);
    bindPrimitive(rt, b.arrayProto, "isEmpty",
                  primitiveMethod<prim_Array_isEmpty>);
    bindPrimitive(rt, b.arrayProto, "notEmpty",
                  primitiveMethod<prim_Array_notEmpty>);
    bindPrimitive(rt, b.arrayProto, "at:",
                  primitiveMethod<prim_Array_at>);
    bindPrimitive(rt, b.arrayProto, "at:put:",
                  primitiveMethod<prim_Array_atPut>);
    bindPrimitive(rt, b.arrayProto, "do:",
                  primitiveMethod<prim_Array_do>);

    // --- Array class-side constructors — bound on Array's metaclass -------
    bindClassPrimitive(rt, b.arrayProto, "new:",
                  primitiveMethod<prim_Array_classNew>);
    bindClassPrimitive(rt, b.arrayProto, "withAll:",
                  primitiveMethod<prim_Array_classWithAll>);
    {
        const proto::ProtoMethod classWith = primitiveMethod<prim_Array_classWith>;
        bindClassPrimitive(rt, b.arrayProto, "with:",                   classWith);
        bindClassPrimitive(rt, b.arrayProto, "with:with:",              classWith);
        bindClassPrimitive(rt, b.arrayProto, "with:with:with:",         classWith);
        bindClassPrimitive(rt, b.arrayProto, "with:with:with:with:",    classWith);
    }

    // --- OrderedCollection base operations — bound on the OC prototype -----
    bindPrimitive(rt, b.orderedCollectionProto, "size",
                  primitiveMethod<prim_OC_size>);
    bindPrimitive(rt, b.orderedCollectionProto, "isEmpty",
                  primitiveMethod<prim_OC_isEmpty>);
    bindPrimitive(rt, b.orderedCollectionProto, "notEmpty",
                  primitiveMethod<prim_OC_notEmpty>);
    bindPrimitive(rt, b.orderedCollectionProto, "at:",
                  primitiveMethod<prim_OC_at>);
    bindPrimitive(rt, b.orderedCollectionProto, "at:put:",
                  primitiveMethod<prim_OC_atPut>);
    bindPrimitive(rt, b.orderedCollectionProto, "do:",
                  primitiveMethod<prim_OC_do>);
    {
        const proto::ProtoMethod ocAdd = primitiveMethod<prim_OC_add>;
        bindPrimitive(rt, b.orderedCollectionProto, "add:",     ocAdd);
        bindPrimitive(rt, b.orderedCollectionProto, "addLast:", ocAdd);
    }
    bindPrimitive(rt, b.orderedCollectionProto, "addFirst:",
                  primitiveMethod<prim_OC_addFirst>);
    bindPrimitive(rt, b.orderedCollectionProto, "addAll:",
                  primitiveMethod<prim_OC_addAll>);
    bindPrimitive(rt, b.orderedCollectionProto, "removeFirst",
                  primitiveMethod<prim_OC_removeFirst>);
    bindPrimitive(rt, b.orderedCollectionProto, "removeLast",
                  primitiveMethod<prim_OC_removeLast>);
    bindPrimitive(rt, b.orderedCollectionProto, "add:beforeIndex:",
                  primitiveMethod<prim_OC_addBeforeIndex>);
    bindPrimitive(rt, b.orderedCollectionProto, "removeAt:",
                  primitiveMethod<prim_OC_removeAt>);
    bindPrimitive(rt, b.orderedCollectionProto, "remove:",
                  primitiveMethod<prim_OC_remove>);
    bindPrimitive(rt, b.orderedCollectionProto, "remove:ifAbsent:",
                  primitiveMethod<prim_OC_removeIfAbsent>);
    bindPrimitive(rt, b.orderedCollectionProto, "first",
                  primitiveMethod<prim_OC_first>);
    bindPrimitive(rt, b.orderedCollectionProto, "last",
                  primitiveMethod<prim_OC_last>);

    // --- OrderedCollection class-side constructors -------------------------
    // A class object IS its prototype, so a send to `OrderedCollection`
    // resolves these. `new` / `withAll:` build a fresh empty / filled instance.
    bindClassPrimitive(rt, b.orderedCollectionProto, "new",
                  primitiveMethod<prim_OC_classNew>);
    bindClassPrimitive(rt, b.orderedCollectionProto, "withAll:",
                  primitiveMethod<prim_OC_classWithAll>);

    // --- Interval base operations — bound on the Interval prototype --------
    // COL-e: a lazy, read-only sequenceable collection — no add:/at:put:.
    bindPrimitive(rt, b.intervalProto, "size",
                  primitiveMethod<prim_Interval_size>);
    bindPrimitive(rt, b.intervalProto, "isEmpty",
                  primitiveMethod<prim_Interval_isEmpty>);
    bindPrimitive(rt, b.intervalProto, "notEmpty",
                  primitiveMethod<prim_Interval_notEmpty>);
    bindPrimitive(rt, b.intervalProto, "at:",
                  primitiveMethod<prim_Interval_at>);
    bindPrimitive(rt, b.intervalProto, "first",
                  primitiveMethod<prim_Interval_first>);
    bindPrimitive(rt, b.intervalProto, "last",
                  primitiveMethod<prim_Interval_last>);
    bindPrimitive(rt, b.intervalProto, "do:",
                  primitiveMethod<prim_Interval_do>);
    bindPrimitive(rt, b.intervalProto, "__copyInterval",
                  primitiveMethod<prim_Interval_copy>);
    bindClassPrimitive(rt, b.intervalProto, "basicNew",
                  primitiveMethod<prim_Interval_classBasicNew>);
    bindClassPrimitive(rt, b.intervalProto, "__immutableIntervalFrom:to:by:",
                  primitiveMethod<prim_Interval_classImmutableFrom>);

    // --- Number iteration — bound on numberProto, inherited by all numbers -
    // COL-e: `to:` / `to:by:` build a lazy Interval; `to:do:` / `to:by:do:`
    // iterate inline. Bound on `numberProto` (the shared numeric prototype)
    // so integers — and any future Float — inherit them uniformly.
    bindPrimitive(rt, b.numberProto, "to:",
                  primitiveMethod<prim_Number_to>);
    bindPrimitive(rt, b.numberProto, "to:by:",
                  primitiveMethod<prim_Number_toBy>);
    bindPrimitive(rt, b.numberProto, "to:do:",
                  primitiveMethod<prim_Number_toDo>);
    bindPrimitive(rt, b.numberProto, "to:by:do:",
                  primitiveMethod<prim_Number_toByDo>);

    // --- Set base operations — bound on the Set prototype ------------------
    bindPrimitive(rt, b.setProto, "add:",
                  primitiveMethod<prim_Set_add>);
    bindPrimitive(rt, b.setProto, "remove:",
                  primitiveMethod<prim_Set_remove>);
    bindPrimitive(rt, b.setProto, "remove:ifAbsent:",
                  primitiveMethod<prim_Set_removeIfAbsent>);
    bindPrimitive(rt, b.setProto, "includes:",
                  primitiveMethod<prim_Set_includes>);
    bindPrimitive(rt, b.setProto, "size",
                  primitiveMethod<prim_Set_size>);
    bindPrimitive(rt, b.setProto, "isEmpty",
                  primitiveMethod<prim_Set_isEmpty>);
    bindPrimitive(rt, b.setProto, "notEmpty",
                  primitiveMethod<prim_Set_notEmpty>);
    bindPrimitive(rt, b.setProto, "do:",
                  primitiveMethod<prim_Set_do>);
    // --- Set class-side constructors — bound on Set's metaclass -----------
    bindClassPrimitive(rt, b.setProto, "new",
                  primitiveMethod<prim_Set_classNew>);
    bindClassPrimitive(rt, b.setProto, "withAll:",
                  primitiveMethod<prim_Set_classWithAll>);

    // --- Bag base operations — bound on the Bag prototype ------------------
    bindPrimitive(rt, b.bagProto, "add:",
                  primitiveMethod<prim_Bag_add>);
    bindPrimitive(rt, b.bagProto, "add:withOccurrences:",
                  primitiveMethod<prim_Bag_addWithOccurrences>);
    bindPrimitive(rt, b.bagProto, "remove:",
                  primitiveMethod<prim_Bag_remove>);
    bindPrimitive(rt, b.bagProto, "remove:ifAbsent:",
                  primitiveMethod<prim_Bag_removeIfAbsent>);
    bindPrimitive(rt, b.bagProto, "includes:",
                  primitiveMethod<prim_Bag_includes>);
    bindPrimitive(rt, b.bagProto, "occurrencesOf:",
                  primitiveMethod<prim_Bag_occurrencesOf>);
    bindPrimitive(rt, b.bagProto, "size",
                  primitiveMethod<prim_Bag_size>);
    bindPrimitive(rt, b.bagProto, "isEmpty",
                  primitiveMethod<prim_Bag_isEmpty>);
    bindPrimitive(rt, b.bagProto, "notEmpty",
                  primitiveMethod<prim_Bag_notEmpty>);
    bindPrimitive(rt, b.bagProto, "do:",
                  primitiveMethod<prim_Bag_do>);
    // --- Bag class-side constructors — bound on Bag's metaclass -----------
    bindClassPrimitive(rt, b.bagProto, "new",
                  primitiveMethod<prim_Bag_classNew>);
    bindClassPrimitive(rt, b.bagProto, "withAll:",
                  primitiveMethod<prim_Bag_classWithAll>);

    // --- Dictionary base operations — bound on the Dictionary prototype ----
    // The sharing conversions between the hashed collections and their
    // values (addendum §4.8).
    bindPrimitive(rt, b.dictionaryProto, "asValueMap", primitiveMethod<prim_Dict_asValueMap>);
    bindPrimitive(rt, b.setProto, "asValueSet", primitiveMethod<prim_Set_asValueSet>);
    bindPrimitive(rt, b.valueMapProto, "asDictionary", primitiveMethod<prim_ValueMap_asDictionary>);
    bindPrimitive(rt, b.valueSetProto, "asSet", primitiveMethod<prim_ValueSet_asSet>);
    bindPrimitive(rt, b.dictionaryProto, "at:",
                  primitiveMethod<prim_Dict_at>);
    bindPrimitive(rt, b.dictionaryProto, "at:ifAbsent:",
                  primitiveMethod<prim_Dict_atIfAbsent>);
    bindPrimitive(rt, b.dictionaryProto, "at:ifAbsentPut:",
                  primitiveMethod<prim_Dict_atIfAbsentPut>);
    bindPrimitive(rt, b.dictionaryProto, "at:put:",
                  primitiveMethod<prim_Dict_atPut>);
    bindPrimitive(rt, b.dictionaryProto, "removeKey:",
                  primitiveMethod<prim_Dict_removeKey>);
    bindPrimitive(rt, b.dictionaryProto, "removeKey:ifAbsent:",
                  primitiveMethod<prim_Dict_removeKeyIfAbsent>);
    bindPrimitive(rt, b.dictionaryProto, "includesKey:",
                  primitiveMethod<prim_Dict_includesKey>);
    bindPrimitive(rt, b.dictionaryProto, "includes:",
                  primitiveMethod<prim_Dict_includes>);
    bindPrimitive(rt, b.dictionaryProto, "size",
                  primitiveMethod<prim_Dict_size>);
    bindPrimitive(rt, b.dictionaryProto, "isEmpty",
                  primitiveMethod<prim_Dict_isEmpty>);
    bindPrimitive(rt, b.dictionaryProto, "notEmpty",
                  primitiveMethod<prim_Dict_notEmpty>);
    bindPrimitive(rt, b.dictionaryProto, "do:",
                  primitiveMethod<prim_Dict_do>);
    bindPrimitive(rt, b.dictionaryProto, "keysDo:",
                  primitiveMethod<prim_Dict_keysDo>);
    bindPrimitive(rt, b.dictionaryProto, "valuesDo:",
                  primitiveMethod<prim_Dict_valuesDo>);
    bindPrimitive(rt, b.dictionaryProto, "keysAndValuesDo:",
                  primitiveMethod<prim_Dict_keysAndValuesDo>);
    bindPrimitive(rt, b.dictionaryProto, "associationsDo:",
                  primitiveMethod<prim_Dict_associationsDo>);
    bindPrimitive(rt, b.dictionaryProto, "keys",
                  primitiveMethod<prim_Dict_keys>);
    bindPrimitive(rt, b.dictionaryProto, "values",
                  primitiveMethod<prim_Dict_values>);
    bindPrimitive(rt, b.dictionaryProto, "associations",
                  primitiveMethod<prim_Dict_associations>);
    // --- Dictionary class-side constructor ---------------------------------
    bindClassPrimitive(rt, b.dictionaryProto, "new",
                  primitiveMethod<prim_Dict_classNew>);

    // --- Association — bound on the Association prototype ------------------
    bindPrimitive(rt, b.associationProto, "key",
                  primitiveMethod<prim_Assoc_key>);
    bindPrimitive(rt, b.associationProto, "value",
                  primitiveMethod<prim_Assoc_value>);
    bindPrimitive(rt, b.associationProto, "key:",
                  primitiveMethod<prim_Assoc_keyPut>);
    bindPrimitive(rt, b.associationProto, "value:",
                  primitiveMethod<prim_Assoc_valuePut>);
    bindPrimitive(rt, b.associationProto, "key:value:",
                  primitiveMethod<prim_Assoc_keyValuePut>);
    bindPrimitive(rt, b.associationProto, "withKey:",
                  primitiveMethod<prim_Assoc_withKey>);
    bindPrimitive(rt, b.associationProto, "withValue:",
                  primitiveMethod<prim_Assoc_withValue>);
    bindClassPrimitive(rt, b.associationProto, "__key:value:",
                       primitiveMethod<prim_Assoc_classKeyValue>);
    bindClassPrimitive(rt, b.associationProto, "basicNew",
                       primitiveMethod<prim_Assoc_classBasicNew>);
    bindClassPrimitive(rt, b.stringProto, "basicNew",
                       primitiveMethod<prim_String_classBasicNew>);
    bindClassPrimitive(rt, b.associationProto, "new",
                       primitiveMethod<prim_Assoc_classNew>);
    // `aKey -> aValue` builds an Association — bound on Object so any object
    // is a valid association key.
    bindPrimitive(rt, b.objectProto, "->",
                  primitiveMethod<prim_Object_arrow>);

    // --- Derived iteration protocol — bound on Collection, inherited by all -
    bindPrimitive(rt, b.collectionProto, "species",
                  primitiveMethod<prim_Collection_species>);
    bindPrimitive(rt, b.collectionProto, "size",
                  primitiveMethod<prim_Collection_size>);
    bindPrimitive(rt, b.collectionProto, "isEmpty",
                  primitiveMethod<prim_Collection_isEmpty>);
    bindPrimitive(rt, b.collectionProto, "notEmpty",
                  primitiveMethod<prim_Collection_notEmpty>);
    bindPrimitive(rt, b.collectionProto, "collect:",
                  primitiveMethod<prim_Collection_collect>);
    bindPrimitive(rt, b.collectionProto, "select:",
                  primitiveMethod<prim_Collection_select>);
    bindPrimitive(rt, b.collectionProto, "reject:",
                  primitiveMethod<prim_Collection_reject>);
    bindPrimitive(rt, b.collectionProto, "detect:",
                  primitiveMethod<prim_Collection_detect>);
    bindPrimitive(rt, b.collectionProto, "detect:ifNone:",
                  primitiveMethod<prim_Collection_detectIfNone>);
    bindPrimitive(rt, b.collectionProto, "inject:into:",
                  primitiveMethod<prim_Collection_injectInto>);
    bindPrimitive(rt, b.collectionProto, "do:separatedBy:",
                  primitiveMethod<prim_Collection_doSeparatedBy>);
    bindPrimitive(rt, b.collectionProto, "count:",
                  primitiveMethod<prim_Collection_count>);
    bindPrimitive(rt, b.collectionProto, "anySatisfy:",
                  primitiveMethod<prim_Collection_anySatisfy>);
    bindPrimitive(rt, b.collectionProto, "allSatisfy:",
                  primitiveMethod<prim_Collection_allSatisfy>);
    bindPrimitive(rt, b.collectionProto, ",",
                  primitiveMethod<prim_Collection_concat>);
{
        const proto::ProtoMethod seqSort = primitiveMethod<prim_Seq_sort>;
        bindPrimitive(rt, b.sequenceableCollectionProto, "sort:", seqSort);
        bindPrimitive(rt, b.sequenceableCollectionProto, "sort", seqSort);
    }
    // Range replacement (the writers on Array and OrderedCollection; a
    // ValueSequence refuses them in lib/kernel/values.st and copies only).
    {
        const proto::ProtoMethod replace = primitiveMethod<prim_Seq_replaceFromTo>;
        const proto::ProtoMethod copyReplace = primitiveMethod<prim_Seq_copyReplaceFromTo>;
        for (const proto::ProtoObject* proto : {b.arrayProto, b.orderedCollectionProto}) {
            bindPrimitive(rt, proto, "replaceFrom:to:with:", replace);
            bindPrimitive(rt, proto, "replaceFrom:to:with:startingAt:", replace);
            bindPrimitive(rt, proto, "copyReplaceFrom:to:with:", copyReplace);
        }
        bindPrimitive(rt, b.valueSequenceProto, "copyReplaceFrom:to:with:", copyReplace);
    }
        bindPrimitive(rt, b.collectionProto, "asArray",
                  primitiveMethod<prim_Collection_asArray>);
}

// --- the narrow surface other primitive files use (CollectionSupport.h) -----

bool forEachCollectionElement(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* collection,
                              const std::function<bool(const proto::ProtoObject*)>& fn) {
    return forEachElement(rt, ctx, collection, fn);
}

bool inheritsFromProto(proto::ProtoContext* ctx, const proto::ProtoObject* obj,
                       const proto::ProtoObject* target, const proto::ProtoObject* objectProto) {
    return descendsFrom(ctx, obj, target, objectProto);
}

const proto::ProtoObject* makeEmptyDictionary(STRuntime& rt, proto::ProtoContext* ctx) {
    return makeDictInstance(rt, ctx, nullptr, 0);
}

void dictionaryPut(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* dict,
                   const proto::ProtoObject* key, const proto::ProtoObject* value) {
    dictStore(rt, ctx, dict, key, value, "at:put:");
}

bool collectionElementsWithoutMutable(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* coll,
                                      std::vector<const proto::ProtoObject*>& out,
                                      const proto::ProtoObject*& snapshot) {
    snapshot = nullptr;
    if (!coll || coll == PROTO_NONE) return false;
    // The same arms as forEachElement, without its last one (a user
    // collection iterated through its do:, which gathers into a mutable).
    if (isIntervalBacked(rt, ctx, coll)) {
        if (const proto::ProtoObject* startObj = nativeIntervalStart(rt, ctx, coll)) {
            const long long start = startObj->asLong(ctx);
            const long long stop  = intervalAttr(rt, ctx, coll, intervalStopKey(rt), 0);
            const long long step  = intervalAttr(rt, ctx, coll, intervalStepKey(rt), 1);
            const long long n     = intervalSize(start, stop, step);
            long long cur = start;
            for (long long i = 0; i < n; ++i, cur += step) out.push_back(ctx->fromLong(cur));
            return true;
        }
        // Computed elements are kept in an immutable list, answered as the
        // snapshot the caller pins.
        const proto::ProtoList* computed = nullptr;
        if (!computedIntervalElements(rt, ctx, coll, computed)) return false;
        snapshot = reinterpret_cast<const proto::ProtoObject*>(computed);
        TransientPin pinComputed(ctx, snapshot);
        const proto::proto_ulong n = computed->getSize(ctx);
        out.reserve(static_cast<size_t>(n));
        for (proto::proto_ulong i = 0; i < n; ++i) {
            const proto::ProtoObject* e = computed->getAt(ctx, listIndex(i));
            out.push_back(e ? e : PROTO_NONE);
        }
        return true;
    }
    if (isListBacked(rt, ctx, coll)) {
        const proto::ProtoList* data = arrayData(rt, ctx, coll);
        snapshot = reinterpret_cast<const proto::ProtoObject*>(data);
        const proto::proto_ulong n = data->getSize(ctx);
        out.reserve(static_cast<size_t>(n));
        for (proto::proto_ulong i = 0; i < n; ++i) {
            const proto::ProtoObject* e = data->getAt(ctx, listIndex(i));
            out.push_back(e ? e : PROTO_NONE);
        }
        return true;
    }
    if (const bool set = isSetBacked(rt, ctx, coll); set || isDictBacked(rt, ctx, coll)) {
        std::vector<HashedEntry> entries;
        snapshot = hashedEntries(rt, ctx, coll, entries);
        for (const HashedEntry& e : entries) out.push_back(set ? e.first : e.second);
        return true;
    }
    if (const bool set = isValueSet(rt, ctx, coll); set || isValueMap(rt, ctx, coll)) {
        std::vector<HashedEntry> entries;
        snapshot = hashedEntries(rt, ctx, coll, entries);
        for (const HashedEntry& e : entries) out.push_back(set ? e.first : e.second);
        return true;
    }
    return false;
}

const proto::ProtoObject* hashedCollectionEntries(
    STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* coll,
    std::vector<std::pair<const proto::ProtoObject*, const proto::ProtoObject*>>& out) {
    return hashedEntries(rt, ctx, coll, out);
}

// The elements of `data` in the order `block` gives (nil: <=), stably, as a
// new list; `data` is unchanged. `elems` is a C++ copy of `data`, held
// across the sort block (or the <= sends), which runs bytecode and so
// reaches safepoints, so `data` is pinned for the whole sort: the block may
// store into the collection `data` came from, after which nothing else
// holds the elements.
const proto::ProtoList* sortedListOf(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoList* data,
                                     const proto::ProtoObject* block) {
    TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    std::vector<const proto::ProtoObject*> elems;
    elems.reserve(data->getSize(ctx));
    for (proto::proto_ulong i = 0; i < data->getSize(ctx); ++i)
        elems.push_back(data->getAt(ctx, listIndex(i)));
    auto mayPrecede = [&](const proto::ProtoObject* x, const proto::ProtoObject* y) {
        if (block) {
            const proto::ProtoObject* args2[2] = { x, y };
            return invokeBlock(rt, ctx, block, args2, 2) == PROTO_TRUE;
        }
        return sendDynamicForSort(rt, ctx, x, y) == PROTO_TRUE;
    };
    std::stable_sort(elems.begin(), elems.end(),
                     [&](const proto::ProtoObject* x, const proto::ProtoObject* y) {
                         return !mayPrecede(y, x);
                     });
    // The elements stay reachable from the pinned `data` while the list is
    // built, and no user code runs from here on.
    if (elems.empty()) return ctx->newList();
    return ctx->newList(static_cast<unsigned>(elems.size()), elems.data());
}

const proto::ProtoList* pinnedPairList(
    proto::ProtoContext* ctx,
    const std::vector<std::pair<const proto::ProtoObject*, const proto::ProtoObject*>>& pairs) {
    if (pairs.empty()) return ctx->newList();
    std::vector<const proto::ProtoObject*> flat;
    flat.reserve(pairs.size() * 2);
    for (const auto& [key, value] : pairs) {
        flat.push_back(key ? key : PROTO_NONE);
        flat.push_back(value ? value : PROTO_NONE);
    }
    return ctx->newList(static_cast<unsigned>(flat.size()), flat.data());
}

bool isArrayOrOrdered(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* o) {
    if (!o || o == PROTO_NONE || isClassObject(rt, ctx, o)) return false;
    const Bootstrap& b = rt.bootstrap();
    return descendsFrom(ctx, o, b.arrayProto, b.objectProto)
        || descendsFrom(ctx, o, b.orderedCollectionProto, b.objectProto);
}

const proto::ProtoList* arrayOrOrderedElements(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* o) {
    return listData(rt, ctx, o);
}

const proto::ProtoObject* asRootable(const proto::ProtoList* list) {
    return reinterpret_cast<const proto::ProtoObject*>(list);
}

bool isDictionary(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* o) {
    return o && o != PROTO_NONE && isDictBacked(rt, ctx, o);
}

const proto::ProtoObject* dictionaryEntries(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* dict,
                       std::vector<std::pair<const proto::ProtoObject*, const proto::ProtoObject*>>& out) {
    return hashedEntries(rt, ctx, dict, out);
}

const proto::ProtoObject* makeAssociationValue(STRuntime& rt, proto::ProtoContext* ctx,
                                               const proto::ProtoObject* key,
                                               const proto::ProtoObject* value) {
    return makeAssociation(rt, ctx, key, value);
}

bool isAssociation(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* o) {
    // The class object Association (or a subclass's) is no Association.
    return o && o != PROTO_NONE && !isClassObject(rt, ctx, o)
        && descendsFrom(ctx, o, rt.bootstrap().associationProto, rt.bootstrap().objectProto);
}

const proto::ProtoObject* associationKey(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* assoc) {
    const proto::ProtoObject* k = assoc->getAttribute(ctx, assocKeyKey(rt));
    return k ? k : PROTO_NONE;
}

const proto::ProtoObject* associationValue(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* assoc) {
    const proto::ProtoObject* v = assoc->getAttribute(ctx, assocValueKey(rt));
    return v ? v : PROTO_NONE;
}

} // namespace protoST
