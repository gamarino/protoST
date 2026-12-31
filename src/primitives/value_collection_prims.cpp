// Explicit state II (addendum §4): the value collections.
//
// A ValueSequence is an immutable protoCore object, a clone of
// Bootstrap::valueSequenceTemplate whose `__data__` is the same immutable
// ProtoList an Array holds (addendum §4.3). The receiver never changes: every
// update below calls the protoCore persistent operation named in addendum
// §4.5 and births one new value through makeValueSequence
// (CollectionSupport.h), or answers the receiver when the update changes
// nothing (the identity rule). No path here makes a mutable object.
//
// Conversions share the snapshot (addendum §4.8): `anArray asValueSequence`
// is one immutable object over the Array's list, and `aValueSequence asArray`
// one mutable Array over the value's list. A later write into the Array
// replaces the Array's `__data__` and never reaches the value.
//
// A ValueMap or ValueSet is an immutable clone of its template holding the
// same snapshot a Dictionary or Set holds: a ProtoMap reached only through
// protoCore's hashed helper (hashedPut / hashedGet / hashedRemove /
// hashedForEach) with stKeySemantics(), and its entry count in `__size__`,
// both set in one setAttributes (makeValueMap / makeValueSet). A ValueSet
// stores each element under itself, as a Set does. The helper answers the
// map it was given when a put or a remove changes nothing, which is the
// identity rule of addendum §4.5.
//
// The mutators a value refuses (VC1), `species`, the copies and the derived
// protocol written in Smalltalk live in lib/kernel/values.st; the iteration
// core (forEachCollectionElement, makeInstanceOfSpecies, speciesProtoOf) is
// collection_prims.cpp's, exported through CollectionSupport.h.

#include "protoST/STRuntime.h"
#include "protoST/primitives.h"
#include "primitives/BytesSupport.h"
#include "primitives/CollectionSupport.h"
#include "primitives/IndexArg.h"
#include "runtime/Bootstrap.h"
#include "runtime/ClassedErrorSignal.h"
#include "runtime/NativeError.h"
#include "runtime/TransientPin.h"
#include "runtime/ValueFormat.h"
#include "protoCore.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace protoST {

// Defined in block_prims.cpp.
const proto::ProtoObject* invokeBlock(STRuntime& rt, proto::ProtoContext* ctx,
                                      const proto::ProtoObject* block,
                                      const proto::ProtoObject* const* args, int argc);
// Defined in object_prims.cpp: run a method by name, as a send does.
const proto::ProtoObject* sendDynamic(STRuntime& rt, proto::ProtoContext* ctx,
                                      const proto::ProtoObject* recv,
                                      const proto::ProtoString* selector,
                                      const proto::ProtoObject* const* args, int argc,
                                      bool* understood);

namespace {

const proto::ProtoObject* asObj(const proto::ProtoList* l) {
    return reinterpret_cast<const proto::ProtoObject*>(l);
}

// The elements of a ValueSequence (or of any list-backed collection). The
// receiver is immutable, so its list is the value's for its whole life.
const proto::ProtoList* seqData(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r) {
    const proto::ProtoObject* d = r ? r->getAttribute(ctx, rt.bootstrap().sym.data) : nullptr;
    if (!d || d == PROTO_NONE) return ctx->newList();
    const proto::ProtoList* l = d->asList(ctx);
    return l ? l : ctx->newList();
}

const proto::ProtoObject* orNil(const proto::ProtoObject* e) { return e ? e : PROTO_NONE; }

[[noreturn]] void outOfBounds(const char* selector, const IndexArg& index, proto::ProtoContext* ctx,
                              long long low, long long high) {
    throw ClassedErrorSignal("SubscriptOutOfBounds",
                             std::string("ValueSequence>>") + selector + " index " + index.text(ctx)
                                 + " out of range " + std::to_string(low) + ".." + std::to_string(high));
}

// A 1-based index argument within low..high, as a 0-based ProtoList index.
int checkedIndex(proto::ProtoContext* ctx, const proto::ProtoObject* arg, const char* selector,
                 long long low, long long high) {
    const IndexArg index = indexArg(ctx, arg, (std::string("ValueSequence>>") + selector).c_str());
    if (index.value < low || index.value > high) outOfBounds(selector, index, ctx, low, high);
    return listIndex(index.value - 1);
}

// The answer of an update: the receiver when the list is unchanged (the
// identity rule, addendum §4.5), else a new value over `updated`.
const proto::ProtoObject* answer(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                 const proto::ProtoList* data, const proto::ProtoList* updated) {
    if (updated == data) return r;
    return makeValueSequence(rt, ctx, updated);
}

// The elements of a collection (or a String) as a ProtoList, read without
// making a mutable (addendum §4.8; fix round 1 of Task 8):
// - a list-backed collection answers its own list (shared, O(1));
// - a Set, a Dictionary or an Interval (native, or the kernel's
//   NumericInterval through its own `size` and `at:`), its elements read by
//   collectionElementsWithoutMutable, the reader a value class's withAll:
//   shares, so both value paths read a collection alike;
// - a String or Symbol, its characters (immediates), through ProtoString;
// - a ByteArray, its bytes as SmallIntegers (immediates).
// Any other collection has no native store and could only be walked through
// its do:, which gathers into a mutable, so it is refused (VC6), naming
// asArray as the way out, as a value class's withAll: refuses it (V17); an
// argument that is no collection is refused too. `selector` names the
// message the program sent.
//
// `associations` is set when the elements must be key -> value Associations
// (ValueMap's withAll: and asValueMap): an argument that is no collection is
// then refused with VC3's text, which names what the message expects.
const proto::ProtoList* elementsOf(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* coll,
                                   const char* selector, bool associations = false) {
    if (!coll) coll = PROTO_NONE;
    if (isListBacked(rt, ctx, coll)) return seqData(rt, ctx, coll);
    std::vector<const proto::ProtoObject*> elements;
    const proto::ProtoObject* snapshot = nullptr;
    if (collectionElementsWithoutMutable(rt, ctx, coll, elements, snapshot)) {
        TransientPin pinSnapshot(ctx, snapshot);
        if (elements.empty()) return ctx->newList();
        return ctx->newList(static_cast<unsigned>(elements.size()), elements.data());
    }
    const Bootstrap& b = rt.bootstrap();
    if (proto::ProtoObject::isCellPointer(coll) && !isClassObject(rt, ctx, coll)
        && coll->asByteBuffer(ctx) != nullptr) {
        // A ByteArray is immutable (bytes_prims.cpp); each byte is a
        // SmallInteger, an immediate value: nothing to pin.
        const std::string_view bytes = bytesView(ctx, coll);
        if (bytes.empty()) return ctx->newList();
        elements.reserve(bytes.size());
        for (const char c : bytes) elements.push_back(ctx->fromLong(static_cast<unsigned char>(c)));
        return ctx->newList(static_cast<unsigned>(elements.size()), elements.data());
    }
    if (const proto::ProtoString* str = coll->asString(ctx)) {
        // Each character is an immediate value: nothing to pin.
        const proto::proto_ulong n = str->getSize(ctx);
        elements.reserve(static_cast<size_t>(n));
        for (proto::proto_ulong i = 0; i < n; ++i) elements.push_back(orNil(str->getAt(ctx, listIndex(i))));
        if (elements.empty()) return ctx->newList();
        return ctx->newList(static_cast<unsigned>(elements.size()), elements.data());
    }
    const bool cell = proto::ProtoObject::isCellPointer(coll) && !coll->isInteger(ctx) && !coll->isFloat(ctx);
    if (cell && !isClassObject(rt, ctx, coll) && inheritsFromProto(ctx, coll, b.collectionProto, b.objectProto)) {
        // The name of its class: the nearest `__class_name__` of its chain.
        const proto::ProtoObject* n = coll->getAttribute(ctx, b.sym.className);
        const proto::ProtoString* nameStr = n && n != PROTO_NONE ? n->asString(ctx) : nullptr;
        const std::string name = nameStr ? nameStr->toStdString(ctx) : std::string("Collection");
        const char* article = !name.empty() && std::strchr("AEIOU", name[0]) ? "an " : "a ";
        throw ClassedErrorSignal("InvalidArgument", std::string(selector)
                                                        + " expects a collection with a native store, not "
                                                        + article + name + "; send it asArray first");
    }
    throw ClassedErrorSignal("InvalidArgument",
                             std::string(selector)
                                 + (associations ? " expects key -> value Associations, not "
                                                 : " expects a collection, not ")
                                 + formatValue(rt, ctx, coll));
}

// =====================  Reads  ==============================================

const proto::ProtoObject* prim_VSeq_size(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                         const proto::ProtoObject* const*, int) {
    return ctx->fromLong(static_cast<long long>(seqData(rt, ctx, r)->getSize(ctx)));
}

const proto::ProtoObject* prim_VSeq_isEmpty(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                            const proto::ProtoObject* const*, int) {
    return seqData(rt, ctx, r)->getSize(ctx) == 0 ? PROTO_TRUE : PROTO_FALSE;
}

const proto::ProtoObject* prim_VSeq_notEmpty(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                             const proto::ProtoObject* const*, int) {
    return seqData(rt, ctx, r)->getSize(ctx) != 0 ? PROTO_TRUE : PROTO_FALSE;
}

// aValueSequence at: i → element i; out of range signals SubscriptOutOfBounds.
const proto::ProtoObject* prim_VSeq_at(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                       const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("at: expects 1 arg (index)");
    const proto::ProtoList* data = seqData(rt, ctx, r);
    const int i = checkedIndex(ctx, a[0], "at:", 1, static_cast<long long>(data->getSize(ctx)));
    return orNil(data->getAt(ctx, i));
}

const proto::ProtoObject* prim_VSeq_first(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                          const proto::ProtoObject* const*, int) {
    const proto::ProtoList* data = seqData(rt, ctx, r);
    if (data->getSize(ctx) == 0)
        throw ClassedErrorSignal("SubscriptOutOfBounds", "ValueSequence>>first: the sequence is empty");
    return orNil(data->getFirst(ctx));
}

const proto::ProtoObject* prim_VSeq_last(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                         const proto::ProtoObject* const*, int) {
    const proto::ProtoList* data = seqData(rt, ctx, r);
    if (data->getSize(ctx) == 0)
        throw ClassedErrorSignal("SubscriptOutOfBounds", "ValueSequence>>last: the sequence is empty");
    return orNil(data->getLast(ctx));
}

// aValueSequence do: aBlock → the block on each element, in order; answers
// the receiver. The list walked is the value's own: no block can change it.
const proto::ProtoObject* prim_VSeq_do(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                       const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("do: expects 1 arg (block)");
    TransientPin pinRecv(ctx, r);
    const proto::ProtoList* data = seqData(rt, ctx, r);
    const proto::proto_ulong n = data->getSize(ctx);
    for (proto::proto_ulong i = 0; i < n; ++i) {
        const proto::ProtoObject* e = orNil(data->getAt(ctx, listIndex(i)));
        invokeBlock(rt, ctx, a[0], &e, 1);
    }
    return r;
}

// aValueSequence copyFrom: i to: j → elements i..j (getSlice). An empty range
// (j = i - 1, or any j < i) answers the empty sequence, as Pharo's does.
const proto::ProtoObject* prim_VSeq_copyFromTo(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                               const proto::ProtoObject* const* a, int argc) {
    if (argc != 2) throw NativeError("copyFrom:to: expects 2 args (start, stop)");
    const proto::ProtoList* data = seqData(rt, ctx, r);
    const long long n = static_cast<long long>(data->getSize(ctx));
    const IndexArg from = indexArg(ctx, a[0], "ValueSequence>>copyFrom:to:");
    const IndexArg to = indexArg(ctx, a[1], "ValueSequence>>copyFrom:to:");
    if (to.value < from.value) return makeValueSequence(rt, ctx, ctx->newList());
    if (from.value < 1 || from.value > n) outOfBounds("copyFrom:to:", from, ctx, 1, n);
    if (to.value > n) outOfBounds("copyFrom:to:", to, ctx, 1, n);
    const proto::ProtoList* slice = data->getSlice(ctx, listIndex(from.value - 1), listIndex(to.value));
    return answer(rt, ctx, r, data, slice);
}

// =====================  Derived results  ===================================
//
// The derived results a ValueSequence would otherwise inherit from
// SequenceableCollection and Collection, which gather into an
// OrderedCollection and answer an Array: here each is a new ValueSequence
// over a new list, and no mutable is made (final review of 0.20.0).
// `reverse` is SequenceableCollection's, `^ self reversed`, and
// `with:collect:` is written in lib/kernel/values.st over withIndexCollect:.

// aValueSequence reversed → the elements in reverse order; a sequence of at
// most one element is its own reverse and answers itself (the identity rule).
const proto::ProtoObject* prim_VSeq_reversed(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                             const proto::ProtoObject* const*, int) {
    const proto::ProtoList* data = seqData(rt, ctx, r);
    const proto::proto_ulong n = data->getSize(ctx);
    if (n <= 1) return r;
    // The elements stay reachable from the receiver's list; no user code runs.
    std::vector<const proto::ProtoObject*> elems;
    elems.reserve(static_cast<size_t>(n));
    for (proto::proto_ulong i = n; i > 0; --i) elems.push_back(orNil(data->getAt(ctx, listIndex(i - 1))));
    return makeValueSequence(rt, ctx, ctx->newList(static_cast<unsigned>(elems.size()), elems.data()));
}

// aValueSequence withIndexCollect: aBlock → `aBlock value: each value: index`
// for each element, in order, as a new ValueSequence.
const proto::ProtoObject* prim_VSeq_withIndexCollect(STRuntime& rt, proto::ProtoContext* ctx,
                                                     const proto::ProtoObject* r,
                                                     const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("withIndexCollect: expects 1 arg (block)");
    TransientPin pinRecv(ctx, r);
    const proto::ProtoList* data = seqData(rt, ctx, r);
    const proto::proto_ulong n = data->getSize(ctx);
    const proto::ProtoList* out = ctx->newList();
    TransientPin pinOut(ctx, asObj(out));
    for (proto::proto_ulong i = 0; i < n; ++i) {
        const proto::ProtoObject* args2[2] = { orNil(data->getAt(ctx, listIndex(i))),
                                               ctx->fromLong(static_cast<long long>(i + 1)) };
        out = out->appendLast(ctx, orNil(invokeBlock(rt, ctx, a[0], args2, 2)));
        pinOut.reset(asObj(out));
    }
    return makeValueSequence(rt, ctx, out);
}

// aValueSequence sorted / sorted: aBlock → the elements sorted stably (by <=,
// or by aBlock as Pharo's sortBlock), as a new ValueSequence.
const proto::ProtoObject* prim_VSeq_sorted(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                           const proto::ProtoObject* const* a, int argc) {
    const proto::ProtoObject* block = (argc >= 1 && a[0] && a[0] != PROTO_NONE) ? a[0] : nullptr;
    TransientPin pinRecv(ctx, r);
    return makeValueSequence(rt, ctx, sortedListOf(rt, ctx, seqData(rt, ctx, r), block));
}

// =====================  Updates (addendum §4.5)  ============================

// with: x / withLast: x → x appended (appendLast).
const proto::ProtoObject* prim_VSeq_withLast(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                             const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("with: expects 1 arg (element)");
    const proto::ProtoList* data = seqData(rt, ctx, r);
    return makeValueSequence(rt, ctx, data->appendLast(ctx, orNil(a[0])));
}

// withFirst: x → x prepended (appendFirst).
const proto::ProtoObject* prim_VSeq_withFirst(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                              const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("withFirst: expects 1 arg (element)");
    const proto::ProtoList* data = seqData(rt, ctx, r);
    return makeValueSequence(rt, ctx, data->appendFirst(ctx, orNil(a[0])));
}

// withAt: i put: x → element i replaced (setAt); the receiver when element i
// is already x.
const proto::ProtoObject* prim_VSeq_withAtPut(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                              const proto::ProtoObject* const* a, int argc) {
    if (argc != 2) throw NativeError("withAt:put: expects 2 args (index, element)");
    const proto::ProtoList* data = seqData(rt, ctx, r);
    const int i = checkedIndex(ctx, a[0], "withAt:put:", 1, static_cast<long long>(data->getSize(ctx)));
    const proto::ProtoObject* x = orNil(a[1]);
    if (orNil(data->getAt(ctx, i)) == x) return r;
    return makeValueSequence(rt, ctx, data->setAt(ctx, i, x));
}

// withAt: i insert: x → x inserted before element i (insertAt); i may be
// size + 1.
const proto::ProtoObject* prim_VSeq_withAtInsert(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                                 const proto::ProtoObject* const* a, int argc) {
    if (argc != 2) throw NativeError("withAt:insert: expects 2 args (index, element)");
    const proto::ProtoList* data = seqData(rt, ctx, r);
    const int i = checkedIndex(ctx, a[0], "withAt:insert:", 1, static_cast<long long>(data->getSize(ctx)) + 1);
    return makeValueSequence(rt, ctx, data->insertAt(ctx, i, orNil(a[1])));
}

// withoutAt: i → element i removed (removeAt).
const proto::ProtoObject* prim_VSeq_withoutAt(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                              const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("withoutAt: expects 1 arg (index)");
    const proto::ProtoList* data = seqData(rt, ctx, r);
    const int i = checkedIndex(ctx, a[0], "withoutAt:", 1, static_cast<long long>(data->getSize(ctx)));
    return makeValueSequence(rt, ctx, data->removeAt(ctx, i));
}

// withoutFirst / withoutLast → the first / last element removed; an empty
// sequence signals SubscriptOutOfBounds (there is no element to remove).
const proto::ProtoObject* prim_VSeq_withoutFirst(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                                 const proto::ProtoObject* const*, int) {
    const proto::ProtoList* data = seqData(rt, ctx, r);
    if (data->getSize(ctx) == 0)
        throw ClassedErrorSignal("SubscriptOutOfBounds", "ValueSequence>>withoutFirst: the sequence is empty");
    return makeValueSequence(rt, ctx, data->removeFirst(ctx));
}

const proto::ProtoObject* prim_VSeq_withoutLast(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                                const proto::ProtoObject* const*, int) {
    const proto::ProtoList* data = seqData(rt, ctx, r);
    if (data->getSize(ctx) == 0)
        throw ClassedErrorSignal("SubscriptOutOfBounds", "ValueSequence>>withoutLast: the sequence is empty");
    return makeValueSequence(rt, ctx, data->removeLast(ctx));
}

// withoutFrom: i to: j → elements i..j removed (removeSlice); an empty range
// (j < i) changes nothing and answers the receiver.
const proto::ProtoObject* prim_VSeq_withoutFromTo(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                                  const proto::ProtoObject* const* a, int argc) {
    if (argc != 2) throw NativeError("withoutFrom:to: expects 2 args (start, stop)");
    const proto::ProtoList* data = seqData(rt, ctx, r);
    const long long n = static_cast<long long>(data->getSize(ctx));
    const IndexArg from = indexArg(ctx, a[0], "ValueSequence>>withoutFrom:to:");
    const IndexArg to = indexArg(ctx, a[1], "ValueSequence>>withoutFrom:to:");
    if (to.value < from.value) return r;
    if (from.value < 1 || from.value > n) outOfBounds("withoutFrom:to:", from, ctx, 1, n);
    if (to.value > n) outOfBounds("withoutFrom:to:", to, ctx, 1, n);
    return answer(rt, ctx, r, data,
                  data->removeSlice(ctx, listIndex(from.value - 1), listIndex(to.value)));
}

// without: x → every element = to x removed (Pharo's copyWithout:), compared
// as the hashed collections compare (identity, then =); the receiver when
// none is.
const proto::ProtoObject* prim_VSeq_without(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                            const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("without: expects 1 arg (element)");
    const proto::ProtoList* data = seqData(rt, ctx, r);
    const proto::ProtoObject* x = orNil(a[0]);
    const proto::KeySemantics& eq = stKeySemantics();
    const proto::proto_ulong n = data->getSize(ctx);
    std::vector<const proto::ProtoObject*> kept;
    kept.reserve(static_cast<size_t>(n));
    for (proto::proto_ulong i = 0; i < n; ++i) {
        const proto::ProtoObject* e = orNil(data->getAt(ctx, listIndex(i)));
        if (!eq.equals(ctx, e, x)) kept.push_back(e);
    }
    if (kept.size() == n) return r;
    return makeValueSequence(rt, ctx, kept.empty() ? ctx->newList()
                                                   : ctx->newList(static_cast<unsigned>(kept.size()), kept.data()));
}

// withAll: aCollection / , aCollection → the receiver with every element of
// aCollection appended (extend); the receiver when aCollection is empty.
const proto::ProtoObject* prim_VSeq_withAll(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                            const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("withAll: expects 1 arg (collection)");
    const proto::ProtoList* data = seqData(rt, ctx, r);
    const proto::ProtoList* more = elementsOf(rt, ctx, a[0], "withAll:");
    if (more->getSize(ctx) == 0) return r;
    TransientPin pinMore(ctx, asObj(more));
    return answer(rt, ctx, r, data, data->extend(ctx, more));
}

// =====================  Conversions (addendum §4.8)  ========================

// aValueSequence asValueSequence → the receiver.
const proto::ProtoObject* prim_VSeq_asValueSequence(STRuntime&, proto::ProtoContext*, const proto::ProtoObject* r,
                                                    const proto::ProtoObject* const*, int) {
    return r;
}

// aValueSequence asArray / asOrderedCollection → a new mutable collection
// sharing the value's list (O(1)); a write into it replaces its own
// `__data__`.
const proto::ProtoObject* prim_VSeq_asArray(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                            const proto::ProtoObject* const*, int) {
    return makeArrayInstance(rt, ctx, seqData(rt, ctx, r));
}

const proto::ProtoObject* prim_VSeq_asOrderedCollection(STRuntime& rt, proto::ProtoContext* ctx,
                                                        const proto::ProtoObject* r,
                                                        const proto::ProtoObject* const*, int) {
    return makeInstanceOfSpecies(rt, ctx, rt.bootstrap().orderedCollectionProto, seqData(rt, ctx, r));
}

// aCollection asValueSequence → its elements in iteration order: an Array,
// OrderedCollection (SortedCollection included) or Bag shares its list (O(1));
// any other collection is read once (O(n)).
const proto::ProtoObject* prim_Collection_asValueSequence(STRuntime& rt, proto::ProtoContext* ctx,
                                                          const proto::ProtoObject* r,
                                                          const proto::ProtoObject* const*, int) {
    if (isValueSequence(rt, ctx, r)) return r;
    const proto::ProtoList* elements = elementsOf(rt, ctx, r, "asValueSequence");
    TransientPin pinElements(ctx, asObj(elements));
    return makeValueSequence(rt, ctx, elements);
}

// =====================  Class side (addendum §4.4)  =========================
//
// ValueSequence cannot be subclassed (VC2), so the receiver of a class-side
// constructor is ValueSequence itself.

// ValueSequence new → the empty sequence. `basicNew` answers the same: a
// ValueSequence is never a mutable object, so there is no uninitialised one.
const proto::ProtoObject* prim_VSeq_classNew(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject*,
                                             const proto::ProtoObject* const*, int) {
    return kernelImmutableEmptyForm(rt, ctx, rt.bootstrap().valueSequenceProto);
}

// ValueSequence new: n → n nil elements; new: n withAll: x → n elements, each
// x. A size no heap could hold is refused as Array new: refuses it.
const proto::ProtoObject* prim_VSeq_classNewSize(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject*,
                                                 const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("new: expects 1 arg (size)");
    const IndexArg n = indexArg(ctx, a[0], "ValueSequence class>>new:");
    return makeValueSequence(rt, ctx, newFilledList(ctx, n.value, PROTO_NONE, "ValueSequence new:"));
}

const proto::ProtoObject* prim_VSeq_classNewWithAll(STRuntime& rt, proto::ProtoContext* ctx,
                                                    const proto::ProtoObject*,
                                                    const proto::ProtoObject* const* a, int argc) {
    if (argc != 2) throw NativeError("new:withAll: expects 2 args (size, element)");
    const IndexArg n = indexArg(ctx, a[0], "ValueSequence class>>new:withAll:");
    return makeValueSequence(rt, ctx, newFilledList(ctx, n.value, orNil(a[1]), "ValueSequence new:withAll:"));
}

// ValueSequence with: a … (one to eight keywords) → those elements.
const proto::ProtoObject* prim_VSeq_classWith(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject*,
                                              const proto::ProtoObject* const* a, int argc) {
    const proto::ProtoObject* elements[8];
    for (int i = 0; i < argc && i < 8; ++i) elements[i] = orNil(a[i]);
    return makeValueSequence(rt, ctx, ctx->newList(static_cast<unsigned>(argc), elements));
}

// ValueSequence withAll: aCollection → its elements in iteration order; a
// list-backed collection shares its list.
const proto::ProtoObject* prim_VSeq_classWithAll(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject*,
                                                 const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("withAll: expects 1 arg (collection)");
    if (isValueSequence(rt, ctx, a[0])) return a[0];
    const proto::ProtoList* elements = elementsOf(rt, ctx, a[0], "withAll:");
    TransientPin pinElements(ctx, asObj(elements));
    return makeValueSequence(rt, ctx, elements);
}

// =====================  ValueMap and ValueSet (addendum §4)  ===============

using Entry = std::pair<const proto::ProtoObject*, const proto::ProtoObject*>;

const proto::KeySemantics& keys() { return stKeySemantics(); }

const proto::ProtoObject* mapObj(const proto::ProtoMap* m) {
    return reinterpret_cast<const proto::ProtoObject*>(m);
}

// The map being built by a multi-entry update, with its entry count. Each new
// version is pinned as soon as it exists: the helper's callbacks (= and hash)
// run user code, which may collect.
struct MapBuilder {
    TransientPin pin;
    const proto::ProtoMap* map;
    long long size;

    MapBuilder(proto::ProtoContext* ctx, const proto::ProtoMap* start, long long n)
        : pin(ctx, mapObj(start)), map(start), size(n) {}

    // key -> value put; a present = key keeps the stored key (the helper's
    // rule, as Dictionary at:put:).
    void put(proto::ProtoContext* ctx, const proto::ProtoObject* key, const proto::ProtoObject* value) {
        const bool fresh = proto::hashedGet(ctx, map, keys(), key) == nullptr;
        const proto::ProtoMap* updated = proto::hashedPut(ctx, map, keys(), key, value);
        if (updated == map) return;
        map = updated;
        pin.reset(mapObj(map));
        if (fresh) ++size;
    }
};

// VC3: an element that is not a key -> value Association, named by its
// printString, as a value class's withAll: names one (V17).
[[noreturn]] void refuseNonAssociation(STRuntime& rt, proto::ProtoContext* ctx, const char* selector,
                                       const proto::ProtoObject* e) {
    bool understood = false;
    const proto::ProtoObject* printed =
        sendDynamic(rt, ctx, e, proto::ProtoString::createSymbol(ctx, "printString"), nullptr, 0, &understood);
    const proto::ProtoString* text = understood && printed && printed != PROTO_NONE ? printed->asString(ctx) : nullptr;
    throw ClassedErrorSignal("InvalidArgument", std::string(selector) + " expects key -> value Associations, not "
                                                    + (text ? text->toStdString(ctx) : formatValue(rt, ctx, e)));
}

// The key -> value pairs of a withAll: / asValueMap argument, read without
// making a mutable: a ValueMap's or a Dictionary's entries from its map
// through the hashed helper (never through `associations`, which makes one
// Association per entry, pre-flight ruling C20); any other collection's
// elements from its snapshot, each of which must be an Association (VC3).
// `pin` keeps what the pairs point into: the map snapshot, or the pairs
// themselves. An element may be a mutable Association (a user subclass,
// D77), and the caller runs user code (= and hash) after this answers; that
// code may empty the Association, after which only the pairs hold its old
// key and value. So the pairs are gathered into one immutable list, pinned,
// before anything else runs.
std::vector<Entry> pairsOf(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* arg,
                           const char* selector, TransientPin& pin) {
    std::vector<Entry> pairs;
    if (!arg) arg = PROTO_NONE;
    if (isValueMap(rt, ctx, arg) || isDictionary(rt, ctx, arg)) {
        pin.reset(hashedCollectionEntries(rt, ctx, arg, pairs));
        return pairs;
    }
    const proto::ProtoList* elements = elementsOf(rt, ctx, arg, selector, /*associations=*/true);
    pin.reset(asObj(elements));
    const proto::proto_ulong n = elements->getSize(ctx);
    pairs.reserve(static_cast<size_t>(n));
    for (proto::proto_ulong i = 0; i < n; ++i) {
        const proto::ProtoObject* e = orNil(elements->getAt(ctx, listIndex(i)));
        if (!proto::ProtoObject::isCellPointer(e) || e->isInteger(ctx) || e->isFloat(ctx)
            || !isAssociation(rt, ctx, e))
            refuseNonAssociation(rt, ctx, selector, e);
        pairs.emplace_back(orNil(associationKey(rt, ctx, e)), orNil(associationValue(rt, ctx, e)));
    }
    // Nothing to keep for no pairs: an empty argument stays a 0-cell update.
    if (!pairs.empty()) pin.reset(asObj(pinnedPairList(ctx, pairs)));
    return pairs;
}

// A ValueMap from the pairs of `arg`, for the class-side withAll: and
// asValueMap: a ValueMap answers itself and a Dictionary shares its map and
// count (O(1)); anything else is built, a later key replacing an earlier one.
const proto::ProtoObject* valueMapFrom(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* arg,
                                       const char* selector) {
    if (isValueMap(rt, ctx, arg)) return arg;
    if (isDictionary(rt, ctx, arg)) return makeValueMap(rt, ctx, hashedMapOf(rt, ctx, arg), hashedSizeOf(rt, ctx, arg));
    TransientPin pinPairs(ctx, nullptr);
    const std::vector<Entry> pairs = pairsOf(rt, ctx, arg, selector, pinPairs);
    MapBuilder out(ctx, ctx->newMap(), 0);
    for (const Entry& e : pairs) out.put(ctx, e.first, e.second);
    return makeValueMap(rt, ctx, out.map, out.size);
}

// A ValueSet of the distinct elements of `arg`: a ValueSet answers itself and
// a Set shares its map and count (O(1)); anything else is read from its
// snapshot (VC6 for a collection without a native store) and deduplicated.
const proto::ProtoObject* valueSetFrom(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* arg,
                                       const char* selector) {
    if (isValueSet(rt, ctx, arg)) return arg;
    if (isSetBacked(rt, ctx, arg)) return makeValueSet(rt, ctx, hashedMapOf(rt, ctx, arg), hashedSizeOf(rt, ctx, arg));
    const proto::ProtoList* elements = elementsOf(rt, ctx, arg, selector);
    TransientPin pinElements(ctx, asObj(elements));
    long long size = 0;
    const proto::ProtoMap* set = dedupIntoMap(ctx, nullptr, elements, size);
    return makeValueSet(rt, ctx, set, size);
}

// The hash of a ValueMap or ValueSet (addendum §4.7): the entry count folded
// with the slot words of the first eight slots of the map, in protoCore's
// ascending slot order, and, for a map, the sum of the hashes of each slot's
// values. A slot word is derived from the key's hash, so = collections have
// the same slots whatever their insertion history; the order of the pairs
// inside a colliding slot can differ, and the sum inside a slot is
// order-free. The fold is `__hashMix:`'s, (h * 1000003 + x) mod 2^61 - 1,
// computed natively; the answer keeps the low 54 bits, a SmallInteger.
// Bounded work: at most eight slots are read.
constexpr std::uint64_t kHashModulus = (std::uint64_t{1} << 61) - 1;

std::uint64_t foldHash(std::uint64_t h, std::uint64_t x) {
#if defined(__SIZEOF_INT128__)
    const unsigned __int128 m = static_cast<unsigned __int128>(h) * 1000003u + (x % kHashModulus);
    return static_cast<std::uint64_t>(m % kHashModulus);
#else
    // No 128-bit type (MSVC): (h * c + x) mod M = ((h mod M) * c mod M + x mod M) mod M,
    // with the product by shift-and-add; every partial sum stays below 2^62, so nothing wraps.
    std::uint64_t a = h % kHashModulus;
    std::uint64_t b = 1000003u;
    std::uint64_t r = 0;
    while (b) {
        if (b & 1) { r += a; if (r >= kHashModulus) r -= kHashModulus; }
        a += a; if (a >= kHashModulus) a -= kHashModulus;
        b >>= 1;
    }
    r += x % kHashModulus;
    if (r >= kHashModulus) r -= kHashModulus;
    return r;
#endif
}

const proto::ProtoObject* hashedValueHash(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                          bool withValues) {
    const proto::ProtoMap* map = hashedMapOf(rt, ctx, r);
    TransientPin pinMap(ctx, mapObj(map));
    struct Slot {
        std::uint64_t word;
        std::vector<const proto::ProtoObject*> values;
    };
    // The walk reads the slots first and runs no user code; the value hashes
    // are computed afterwards (a value's hash may be user code), from values
    // the pinned map keeps alive.
    std::vector<Slot> slots;
    for (const proto::ProtoMapIterator* it = map->getIterator(ctx); it && it->hasNext(ctx) && slots.size() < 8;
         it = it->advance(ctx)) {
        const proto::ProtoObject* key = it->nextKey(ctx);
        const proto::ProtoObject* bucketObj = it->nextValue(ctx);
        Slot slot{key && key->isInteger(ctx) ? static_cast<std::uint64_t>(key->asLong(ctx))
                                             : static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(key)),
                  {}};
        // stKeySemantics never asks for an identity slot, so every slot holds
        // a flat bucket [k0, v0, k1, v1, ...] (protoCore.h, hashedPut).
        if (const proto::ProtoList* bucket = bucketObj ? bucketObj->asList(ctx) : nullptr) {
            const proto::proto_ulong n = bucket->getSize(ctx);
            for (proto::proto_ulong i = 1; i < n; i += 2) slot.values.push_back(orNil(bucket->getAt(ctx, listIndex(i))));
        }
        slots.push_back(std::move(slot));
    }
    std::uint64_t h = static_cast<std::uint64_t>(hashedSizeOf(rt, ctx, r)) % kHashModulus;
    for (const Slot& slot : slots) {
        h = foldHash(h, slot.word);
        if (!withValues) continue;
        std::uint64_t sum = 0;
        for (const proto::ProtoObject* v : slot.values)
            sum = (sum + static_cast<std::uint64_t>(keys().hash(ctx, v)) % kHashModulus) % kHashModulus;
        h = foldHash(h, sum);
    }
    return ctx->fromLong(static_cast<long long>(h & ((std::uint64_t{1} << 54) - 1)));
}

// --- ValueMap reads ----------------------------------------------------------

const proto::ProtoObject* prim_VMap_size(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                         const proto::ProtoObject* const*, int) {
    return ctx->fromLong(hashedSizeOf(rt, ctx, r));
}

const proto::ProtoObject* prim_VMap_isEmpty(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                            const proto::ProtoObject* const*, int) {
    return hashedSizeOf(rt, ctx, r) == 0 ? PROTO_TRUE : PROTO_FALSE;
}

const proto::ProtoObject* prim_VMap_notEmpty(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                             const proto::ProtoObject* const*, int) {
    return hashedSizeOf(rt, ctx, r) != 0 ? PROTO_TRUE : PROTO_FALSE;
}

// aValueMap at: key → the value; an absent key signals KeyNotFound, as
// Dictionary at: does. A key stored with nil is present.
const proto::ProtoObject* prim_VMap_at(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                       const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("at: expects 1 arg (key)");
    const proto::ProtoObject* v = proto::hashedGet(ctx, hashedMapOf(rt, ctx, r), keys(), orNil(a[0]));
    if (!v) throw ClassedErrorSignal("KeyNotFound", "ValueMap>>at: key not found");
    return v;
}

// aValueMap at: key ifAbsent: aBlock → the value, or aBlock value.
const proto::ProtoObject* prim_VMap_atIfAbsent(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                               const proto::ProtoObject* const* a, int argc) {
    if (argc != 2) throw NativeError("at:ifAbsent: expects 2 args (key, block)");
    const proto::ProtoObject* v = proto::hashedGet(ctx, hashedMapOf(rt, ctx, r), keys(), orNil(a[0]));
    if (v) return v;
    return orNil(invokeBlock(rt, ctx, a[1], nullptr, 0));
}

const proto::ProtoObject* prim_VMap_includesKey(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                                const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("includesKey: expects 1 arg (key)");
    return proto::hashedGet(ctx, hashedMapOf(rt, ctx, r), keys(), orNil(a[0])) ? PROTO_TRUE : PROTO_FALSE;
}

// The entries of the receiver, in the map's order, gathered into a
// ValueSequence by `pick`.
template <typename Pick>
const proto::ProtoObject* entriesAsSequence(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                            Pick&& pick) {
    std::vector<Entry> entries;
    TransientPin pinSnapshot(ctx, hashedCollectionEntries(rt, ctx, r, entries));
    const proto::ProtoList* out = ctx->newList();
    TransientPin pinOut(ctx, asObj(out));
    for (const Entry& e : entries) {
        const proto::ProtoObject* x = pick(e);
        TransientPin pinX(ctx, x);
        out = out->appendLast(ctx, x);
        pinOut.reset(asObj(out));
    }
    return makeValueSequence(rt, ctx, out);
}

// aValueMap keys / values → a ValueSequence (order unspecified, LANGUAGE.md
// §9.6); associations → a ValueSequence of Associations.
const proto::ProtoObject* prim_VMap_keys(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                         const proto::ProtoObject* const*, int) {
    return entriesAsSequence(rt, ctx, r, [](const Entry& e) { return e.first; });
}

const proto::ProtoObject* prim_VMap_values(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                           const proto::ProtoObject* const*, int) {
    return entriesAsSequence(rt, ctx, r, [](const Entry& e) { return e.second; });
}

const proto::ProtoObject* prim_VMap_associations(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* r, const proto::ProtoObject* const*,
                                                 int) {
    return entriesAsSequence(rt, ctx, r,
                             [&](const Entry& e) { return makeAssociation(rt, ctx, e.first, e.second); });
}

// The entry walk of the do: family: over the receiver's own map, which no
// block can change.
template <typename Fn>
const proto::ProtoObject* eachEntry(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                    Fn&& fn) {
    TransientPin pinRecv(ctx, r);
    std::vector<Entry> entries;
    TransientPin pinSnapshot(ctx, hashedCollectionEntries(rt, ctx, r, entries));
    for (const Entry& e : entries) fn(e);
    return r;
}

const proto::ProtoObject* prim_VMap_valuesDo(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                             const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("do: expects 1 arg (block)");
    return eachEntry(rt, ctx, r, [&](const Entry& e) { invokeBlock(rt, ctx, a[0], &e.second, 1); });
}

const proto::ProtoObject* prim_VMap_keysDo(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                           const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("keysDo: expects 1 arg (block)");
    return eachEntry(rt, ctx, r, [&](const Entry& e) { invokeBlock(rt, ctx, a[0], &e.first, 1); });
}

const proto::ProtoObject* prim_VMap_keysAndValuesDo(STRuntime& rt, proto::ProtoContext* ctx,
                                                    const proto::ProtoObject* r,
                                                    const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("keysAndValuesDo: expects 1 arg (block)");
    return eachEntry(rt, ctx, r, [&](const Entry& e) {
        const proto::ProtoObject* args[2] = {e.first, e.second};
        invokeBlock(rt, ctx, a[0], args, 2);
    });
}

// associationsDo: makes one Association per entry (an immutable value, no
// mutable, D77); keysAndValuesDo: makes none.
const proto::ProtoObject* prim_VMap_associationsDo(STRuntime& rt, proto::ProtoContext* ctx,
                                                   const proto::ProtoObject* r,
                                                   const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("associationsDo: expects 1 arg (block)");
    return eachEntry(rt, ctx, r, [&](const Entry& e) {
        const proto::ProtoObject* assoc = makeAssociation(rt, ctx, e.first, e.second);
        TransientPin pinAssoc(ctx, assoc);
        invokeBlock(rt, ctx, a[0], &assoc, 1);
    });
}

// --- ValueMap updates (addendum §4.5) -------------------------------------------

// withAt: key put: value → the map with that entry added or replaced (a
// present = key keeps the stored key); the receiver when the value at that
// key is already value.
const proto::ProtoObject* prim_VMap_withAtPut(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                              const proto::ProtoObject* const* a, int argc) {
    if (argc != 2) throw NativeError("withAt:put: expects 2 args (key, value)");
    MapBuilder out(ctx, hashedMapOf(rt, ctx, r), hashedSizeOf(rt, ctx, r));
    const proto::ProtoMap* before = out.map;
    out.put(ctx, orNil(a[0]), orNil(a[1]));
    if (out.map == before) return r;
    return makeValueMap(rt, ctx, out.map, out.size);
}

// withoutKey: key → the map without that key; the receiver when absent.
const proto::ProtoObject* prim_VMap_withoutKey(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                               const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("withoutKey: expects 1 arg (key)");
    const proto::ProtoMap* map = hashedMapOf(rt, ctx, r);
    const long long size = hashedSizeOf(rt, ctx, r);
    const proto::ProtoMap* updated = proto::hashedRemove(ctx, map, keys(), orNil(a[0]));
    if (updated == map) return r;
    return makeValueMap(rt, ctx, updated, size - 1);
}

// withAll: x → the map with every entry of x (a ValueMap, a Dictionary or a
// collection of Associations) put, in order; the receiver when nothing
// changes (an empty x included).
const proto::ProtoObject* prim_VMap_withAll(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                            const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("withAll: expects 1 arg (collection)");
    TransientPin pinPairs(ctx, nullptr);
    const std::vector<Entry> pairs = pairsOf(rt, ctx, a[0], "withAll:", pinPairs);
    MapBuilder out(ctx, hashedMapOf(rt, ctx, r), hashedSizeOf(rt, ctx, r));
    const proto::ProtoMap* before = out.map;
    for (const Entry& e : pairs) out.put(ctx, e.first, e.second);
    if (out.map == before) return r;
    return makeValueMap(rt, ctx, out.map, out.size);
}

// aValueMap = other (addendum §4.7): other is a ValueMap of the same size
// whose value at each key of the receiver is =.
const proto::ProtoObject* prim_VMap_equal(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                          const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("= expects 1 arg");
    const proto::ProtoObject* o = orNil(a[0]);
    if (o == r) return PROTO_TRUE;
    if (!isValueMap(rt, ctx, o) || hashedSizeOf(rt, ctx, o) != hashedSizeOf(rt, ctx, r)) return PROTO_FALSE;
    std::vector<Entry> entries;
    TransientPin pinSnapshot(ctx, hashedCollectionEntries(rt, ctx, r, entries));
    const proto::ProtoMap* other = hashedMapOf(rt, ctx, o);
    TransientPin pinOther(ctx, mapObj(other));
    for (const Entry& e : entries) {
        const proto::ProtoObject* v = proto::hashedGet(ctx, other, keys(), e.first);
        if (!v || !keys().equals(ctx, e.second, v)) return PROTO_FALSE;
    }
    return PROTO_TRUE;
}

const proto::ProtoObject* prim_VMap_hash(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                         const proto::ProtoObject* const*, int) {
    return hashedValueHash(rt, ctx, r, /*withValues=*/true);
}

// aValueMap asValueMap / aValueSet asValueSet → the receiver.
const proto::ProtoObject* prim_Value_self(STRuntime&, proto::ProtoContext*, const proto::ProtoObject* r,
                                          const proto::ProtoObject* const*, int) {
    return r;
}

// aCollection asValueMap → a ValueMap of its Associations (a Dictionary has
// its own sharing conversion, collection_prims.cpp).
const proto::ProtoObject* prim_Collection_asValueMap(STRuntime& rt, proto::ProtoContext* ctx,
                                                     const proto::ProtoObject* r,
                                                     const proto::ProtoObject* const*, int) {
    return valueMapFrom(rt, ctx, r, "asValueMap");
}

// --- ValueMap class side ---------------------------------------------------------

// ValueMap new (and basicNew: a ValueMap has no mutable form) → the empty map.
const proto::ProtoObject* prim_VMap_classNew(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject*,
                                             const proto::ProtoObject* const*, int) {
    return kernelImmutableEmptyForm(rt, ctx, rt.bootstrap().valueMapProto);
}

// ValueMap withAll: x → from a Dictionary (sharing its map), a ValueMap
// (itself) or a collection of Associations.
const proto::ProtoObject* prim_VMap_classWithAll(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject*,
                                                 const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("withAll: expects 1 arg (collection)");
    return valueMapFrom(rt, ctx, a[0], "withAll:");
}

// ValueMap with: anAssociation … (one to eight keywords) → those entries.
const proto::ProtoObject* prim_VMap_classWith(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject*,
                                              const proto::ProtoObject* const* a, int argc) {
    MapBuilder out(ctx, ctx->newMap(), 0);
    for (int i = 0; i < argc; ++i) {
        const proto::ProtoObject* e = orNil(a[i]);
        if (!proto::ProtoObject::isCellPointer(e) || e->isInteger(ctx) || e->isFloat(ctx)
            || !isAssociation(rt, ctx, e))
            refuseNonAssociation(rt, ctx, "with:", e);
        out.put(ctx, orNil(associationKey(rt, ctx, e)), orNil(associationValue(rt, ctx, e)));
    }
    return makeValueMap(rt, ctx, out.map, out.size);
}

// --- ValueSet --------------------------------------------------------------------

const proto::ProtoObject* prim_VSet_includes(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                             const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("includes: expects 1 arg (element)");
    return proto::hashedGet(ctx, hashedMapOf(rt, ctx, r), keys(), orNil(a[0])) ? PROTO_TRUE : PROTO_FALSE;
}

const proto::ProtoObject* prim_VSet_do(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                       const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("do: expects 1 arg (block)");
    return eachEntry(rt, ctx, r, [&](const Entry& e) { invokeBlock(rt, ctx, a[0], &e.first, 1); });
}

// The receiver with every element added (dedupIntoMap); the receiver itself,
// allocating nothing, when each was already present (the identity rule).
// `Elements` is a ProtoList (pinned by the helper) or a pointer and a count
// (kept alive by the caller).
template <typename... Elements>
const proto::ProtoObject* withElements(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                       Elements... elements) {
    const proto::ProtoMap* map = hashedMapOf(rt, ctx, r);
    long long size = hashedSizeOf(rt, ctx, r);
    const proto::ProtoMap* updated = dedupIntoMap(ctx, map, elements..., size);
    if (updated == map) return r;
    return makeValueSet(rt, ctx, updated, size);
}

// with: x → the set including x; the receiver when an = element is present.
const proto::ProtoObject* prim_VSet_with(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                         const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("with: expects 1 arg (element)");
    // The argument is kept alive by the caller's frame: no list is built.
    return withElements(rt, ctx, r, a, std::size_t{1});
}

// without: x → the set without x; the receiver when absent.
const proto::ProtoObject* prim_VSet_without(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                            const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("without: expects 1 arg (element)");
    const proto::ProtoMap* map = hashedMapOf(rt, ctx, r);
    const long long size = hashedSizeOf(rt, ctx, r);
    const proto::ProtoMap* updated = proto::hashedRemove(ctx, map, keys(), orNil(a[0]));
    if (updated == map) return r;
    return makeValueSet(rt, ctx, updated, size - 1);
}

// withAll: aCollection (and union:) → the set including every element; the
// receiver when every element is already present.
// The selector names the message the program sent, in its refusals.
const proto::ProtoObject* vsetWithAll(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                      const proto::ProtoObject* const* a, int argc, const char* selector) {
    if (argc != 1) throw NativeError(std::string(selector) + " expects 1 arg (collection)");
    const proto::ProtoList* elements = elementsOf(rt, ctx, a[0], selector);
    TransientPin pinElements(ctx, asObj(elements));
    return withElements(rt, ctx, r, elements);
}

const proto::ProtoObject* prim_VSet_withAll(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                            const proto::ProtoObject* const* a, int argc) {
    return vsetWithAll(rt, ctx, r, a, argc, "withAll:");
}

const proto::ProtoObject* prim_VSet_union(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                          const proto::ProtoObject* const* a, int argc) {
    return vsetWithAll(rt, ctx, r, a, argc, "union:");
}

// aValueSet = other (addendum §4.7): other is a ValueSet of the same size
// that includes every element of the receiver.
const proto::ProtoObject* prim_VSet_equal(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                          const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("= expects 1 arg");
    const proto::ProtoObject* o = orNil(a[0]);
    if (o == r) return PROTO_TRUE;
    if (!isValueSet(rt, ctx, o) || hashedSizeOf(rt, ctx, o) != hashedSizeOf(rt, ctx, r)) return PROTO_FALSE;
    std::vector<Entry> entries;
    TransientPin pinSnapshot(ctx, hashedCollectionEntries(rt, ctx, r, entries));
    const proto::ProtoMap* other = hashedMapOf(rt, ctx, o);
    TransientPin pinOther(ctx, mapObj(other));
    for (const Entry& e : entries)
        if (!proto::hashedGet(ctx, other, keys(), e.first)) return PROTO_FALSE;
    return PROTO_TRUE;
}

const proto::ProtoObject* prim_VSet_hash(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                         const proto::ProtoObject* const*, int) {
    return hashedValueHash(rt, ctx, r, /*withValues=*/false);
}

// aCollection asValueSet → its distinct elements (a Set has its own sharing
// conversion, collection_prims.cpp).
const proto::ProtoObject* prim_Collection_asValueSet(STRuntime& rt, proto::ProtoContext* ctx,
                                                     const proto::ProtoObject* r,
                                                     const proto::ProtoObject* const*, int) {
    return valueSetFrom(rt, ctx, r, "asValueSet");
}

const proto::ProtoObject* prim_VSet_classNew(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject*,
                                             const proto::ProtoObject* const*, int) {
    return kernelImmutableEmptyForm(rt, ctx, rt.bootstrap().valueSetProto);
}

const proto::ProtoObject* prim_VSet_classWithAll(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject*,
                                                 const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("withAll: expects 1 arg (collection)");
    return valueSetFrom(rt, ctx, a[0], "withAll:");
}

// ValueSet with: a … (one to eight keywords) → the distinct elements.
const proto::ProtoObject* prim_VSet_classWith(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject*,
                                              const proto::ProtoObject* const* a, int argc) {
    // The arguments are kept alive by the caller's frame: no list is built.
    long long size = 0;
    const proto::ProtoMap* set =
        dedupIntoMap(ctx, nullptr, a, static_cast<std::size_t>(argc > 0 ? argc : 0), size);
    return makeValueSet(rt, ctx, set, size);
}

} // namespace

void installValueCollectionPrimitives(STRuntime& rt) {
    const Bootstrap& b = rt.bootstrap();
    const proto::ProtoObject* vs = b.valueSequenceProto;

    bindPrimitive(rt, vs, "size", primitiveMethod<prim_VSeq_size>);
    bindPrimitive(rt, vs, "isEmpty", primitiveMethod<prim_VSeq_isEmpty>);
    bindPrimitive(rt, vs, "notEmpty", primitiveMethod<prim_VSeq_notEmpty>);
    bindPrimitive(rt, vs, "at:", primitiveMethod<prim_VSeq_at>);
    bindPrimitive(rt, vs, "first", primitiveMethod<prim_VSeq_first>);
    bindPrimitive(rt, vs, "last", primitiveMethod<prim_VSeq_last>);
    bindPrimitive(rt, vs, "do:", primitiveMethod<prim_VSeq_do>);
    bindPrimitive(rt, vs, "copyFrom:to:", primitiveMethod<prim_VSeq_copyFromTo>);
    bindPrimitive(rt, vs, "reversed", primitiveMethod<prim_VSeq_reversed>);
    bindPrimitive(rt, vs, "withIndexCollect:", primitiveMethod<prim_VSeq_withIndexCollect>);
    bindPrimitive(rt, vs, "sorted", primitiveMethod<prim_VSeq_sorted>);
    bindPrimitive(rt, vs, "sorted:", primitiveMethod<prim_VSeq_sorted>);

    bindPrimitive(rt, vs, "with:", primitiveMethod<prim_VSeq_withLast>);
    bindPrimitive(rt, vs, "withLast:", primitiveMethod<prim_VSeq_withLast>);
    bindPrimitive(rt, vs, "withFirst:", primitiveMethod<prim_VSeq_withFirst>);
    bindPrimitive(rt, vs, "withAt:put:", primitiveMethod<prim_VSeq_withAtPut>);
    bindPrimitive(rt, vs, "withAt:insert:", primitiveMethod<prim_VSeq_withAtInsert>);
    bindPrimitive(rt, vs, "withoutAt:", primitiveMethod<prim_VSeq_withoutAt>);
    bindPrimitive(rt, vs, "withoutFirst", primitiveMethod<prim_VSeq_withoutFirst>);
    bindPrimitive(rt, vs, "withoutLast", primitiveMethod<prim_VSeq_withoutLast>);
    bindPrimitive(rt, vs, "withoutFrom:to:", primitiveMethod<prim_VSeq_withoutFromTo>);
    bindPrimitive(rt, vs, "without:", primitiveMethod<prim_VSeq_without>);
    bindPrimitive(rt, vs, "withAll:", primitiveMethod<prim_VSeq_withAll>);
    bindPrimitive(rt, vs, ",", primitiveMethod<prim_VSeq_withAll>);

    bindPrimitive(rt, vs, "asValueSequence", primitiveMethod<prim_VSeq_asValueSequence>);
    bindPrimitive(rt, vs, "asArray", primitiveMethod<prim_VSeq_asArray>);
    bindPrimitive(rt, vs, "asOrderedCollection", primitiveMethod<prim_VSeq_asOrderedCollection>);
    bindPrimitive(rt, b.collectionProto, "asValueSequence", primitiveMethod<prim_Collection_asValueSequence>);
    // A String is not a Collection (STATUS D39), so it gets its own binding.
    bindPrimitive(rt, b.stringProto, "asValueSequence", primitiveMethod<prim_Collection_asValueSequence>);

    bindClassPrimitive(rt, vs, "new", primitiveMethod<prim_VSeq_classNew>);
    bindClassPrimitive(rt, vs, "basicNew", primitiveMethod<prim_VSeq_classNew>);
    bindClassPrimitive(rt, vs, "new:", primitiveMethod<prim_VSeq_classNewSize>);
    bindClassPrimitive(rt, vs, "new:withAll:", primitiveMethod<prim_VSeq_classNewWithAll>);
    bindClassPrimitive(rt, vs, "withAll:", primitiveMethod<prim_VSeq_classWithAll>);
    {
        const proto::ProtoMethod classWith = primitiveMethod<prim_VSeq_classWith>;
        std::string selector;
        for (int i = 1; i <= 8; ++i) {
            selector += "with:";
            bindClassPrimitive(rt, vs, selector.c_str(), classWith);
        }
    }

    // --- ValueMap ---------------------------------------------------------
    const proto::ProtoObject* vm = b.valueMapProto;
    bindPrimitive(rt, vm, "size", primitiveMethod<prim_VMap_size>);
    bindPrimitive(rt, vm, "isEmpty", primitiveMethod<prim_VMap_isEmpty>);
    bindPrimitive(rt, vm, "notEmpty", primitiveMethod<prim_VMap_notEmpty>);
    bindPrimitive(rt, vm, "at:", primitiveMethod<prim_VMap_at>);
    bindPrimitive(rt, vm, "at:ifAbsent:", primitiveMethod<prim_VMap_atIfAbsent>);
    bindPrimitive(rt, vm, "includesKey:", primitiveMethod<prim_VMap_includesKey>);
    bindPrimitive(rt, vm, "keys", primitiveMethod<prim_VMap_keys>);
    bindPrimitive(rt, vm, "values", primitiveMethod<prim_VMap_values>);
    bindPrimitive(rt, vm, "associations", primitiveMethod<prim_VMap_associations>);
    bindPrimitive(rt, vm, "do:", primitiveMethod<prim_VMap_valuesDo>);
    bindPrimitive(rt, vm, "valuesDo:", primitiveMethod<prim_VMap_valuesDo>);
    bindPrimitive(rt, vm, "keysDo:", primitiveMethod<prim_VMap_keysDo>);
    bindPrimitive(rt, vm, "keysAndValuesDo:", primitiveMethod<prim_VMap_keysAndValuesDo>);
    bindPrimitive(rt, vm, "associationsDo:", primitiveMethod<prim_VMap_associationsDo>);
    bindPrimitive(rt, vm, "withAt:put:", primitiveMethod<prim_VMap_withAtPut>);
    bindPrimitive(rt, vm, "withoutKey:", primitiveMethod<prim_VMap_withoutKey>);
    bindPrimitive(rt, vm, "withAll:", primitiveMethod<prim_VMap_withAll>);
    bindPrimitive(rt, vm, "=", primitiveMethod<prim_VMap_equal>);
    bindPrimitive(rt, vm, "hash", primitiveMethod<prim_VMap_hash>);
    bindPrimitive(rt, vm, "asValueMap", primitiveMethod<prim_Value_self>);
    bindPrimitive(rt, b.collectionProto, "asValueMap", primitiveMethod<prim_Collection_asValueMap>);
    bindClassPrimitive(rt, vm, "new", primitiveMethod<prim_VMap_classNew>);
    bindClassPrimitive(rt, vm, "basicNew", primitiveMethod<prim_VMap_classNew>);
    bindClassPrimitive(rt, vm, "withAll:", primitiveMethod<prim_VMap_classWithAll>);

    // --- ValueSet ---------------------------------------------------------
    const proto::ProtoObject* vt = b.valueSetProto;
    bindPrimitive(rt, vt, "size", primitiveMethod<prim_VMap_size>);
    bindPrimitive(rt, vt, "isEmpty", primitiveMethod<prim_VMap_isEmpty>);
    bindPrimitive(rt, vt, "notEmpty", primitiveMethod<prim_VMap_notEmpty>);
    bindPrimitive(rt, vt, "includes:", primitiveMethod<prim_VSet_includes>);
    bindPrimitive(rt, vt, "do:", primitiveMethod<prim_VSet_do>);
    bindPrimitive(rt, vt, "with:", primitiveMethod<prim_VSet_with>);
    bindPrimitive(rt, vt, "without:", primitiveMethod<prim_VSet_without>);
    bindPrimitive(rt, vt, "withAll:", primitiveMethod<prim_VSet_withAll>);
    bindPrimitive(rt, vt, "union:", primitiveMethod<prim_VSet_union>);
    bindPrimitive(rt, vt, "=", primitiveMethod<prim_VSet_equal>);
    bindPrimitive(rt, vt, "hash", primitiveMethod<prim_VSet_hash>);
    bindPrimitive(rt, vt, "asValueSet", primitiveMethod<prim_Value_self>);
    bindPrimitive(rt, b.collectionProto, "asValueSet", primitiveMethod<prim_Collection_asValueSet>);
    // A String is not a Collection (STATUS D39).
    bindPrimitive(rt, b.stringProto, "asValueSet", primitiveMethod<prim_Collection_asValueSet>);
    bindClassPrimitive(rt, vt, "new", primitiveMethod<prim_VSet_classNew>);
    bindClassPrimitive(rt, vt, "basicNew", primitiveMethod<prim_VSet_classNew>);
    bindClassPrimitive(rt, vt, "withAll:", primitiveMethod<prim_VSet_classWithAll>);
    {
        std::string selector;
        for (int i = 1; i <= 8; ++i) {
            selector += "with:";
            bindClassPrimitive(rt, vm, selector.c_str(), primitiveMethod<prim_VMap_classWith>);
            bindClassPrimitive(rt, vt, selector.c_str(), primitiveMethod<prim_VSet_classWith>);
        }
    }
}

} // namespace protoST
