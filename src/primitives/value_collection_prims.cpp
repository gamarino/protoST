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
// The mutators a value refuses (VC1), `species`, the copies and the derived
// protocol written in Smalltalk live in lib/kernel/values.st; the iteration
// core (forEachCollectionElement, makeInstanceOfSpecies, speciesProtoOf) is
// collection_prims.cpp's, exported through CollectionSupport.h.

#include "protoST/STRuntime.h"
#include "protoST/primitives.h"
#include "primitives/CollectionSupport.h"
#include "primitives/IndexArg.h"
#include "runtime/Bootstrap.h"
#include "runtime/ClassedErrorSignal.h"
#include "runtime/NativeError.h"
#include "runtime/TransientPin.h"
#include "runtime/ValueFormat.h"
#include "protoCore.h"

#include <cstring>
#include <string>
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
// - a Set, Dictionary or native Interval, its elements read from its
//   snapshot (collectionElementsWithoutMutable);
// - a String or Symbol, its characters (immediates), through ProtoString;
// - an Interval without a native store (the kernel's NumericInterval:
//   Float or Fraction bounds, an empty interval), its computed elements
//   through its own `size` and `at:`, which store nothing.
// Any other collection has no native store and could only be walked through
// its do:, which gathers into a mutable, so it is refused (VC6), naming
// asArray as the way out, as a value class's withAll: refuses it (V17); an
// argument that is no collection is refused too. `selector` names the
// message the program sent.
const proto::ProtoList* elementsOf(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* coll,
                                   const char* selector) {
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
    if (const proto::ProtoString* str = coll->asString(ctx)) {
        // Each character is an immediate value: nothing to pin.
        const proto::proto_ulong n = str->getSize(ctx);
        elements.reserve(static_cast<size_t>(n));
        for (proto::proto_ulong i = 0; i < n; ++i) elements.push_back(orNil(str->getAt(ctx, listIndex(i))));
        if (elements.empty()) return ctx->newList();
        return ctx->newList(static_cast<unsigned>(elements.size()), elements.data());
    }
    const bool cell = proto::ProtoObject::isCellPointer(coll) && !coll->isInteger(ctx) && !coll->isFloat(ctx);
    if (cell && inheritsFromProto(ctx, coll, b.intervalProto, b.objectProto)) {
        // The elements are kept in an immutable list as they are computed.
        const proto::ProtoString* sizeSel = proto::ProtoString::createSymbol(ctx, "size");
        const proto::ProtoString* atSel = proto::ProtoString::createSymbol(ctx, "at:");
        bool understood = false;
        const proto::ProtoObject* sizeObj = sendDynamic(rt, ctx, coll, sizeSel, nullptr, 0, &understood);
        if (!understood || !sizeObj || !sizeObj->isInteger(ctx))
            throw NativeError("an Interval answered no Integer size");
        const long long n = sizeObj->asLong(ctx);
        const proto::ProtoList* out = ctx->newList();
        TransientPin pinOut(ctx, asObj(out));
        for (long long i = 1; i <= n; ++i) {
            const proto::ProtoObject* index = ctx->fromLong(i);
            const proto::ProtoObject* e = sendDynamic(rt, ctx, coll, atSel, &index, 1, &understood);
            out = out->appendLast(ctx, orNil(e));
            pinOut.reset(asObj(out));
        }
        return out;
    }
    if (cell && inheritsFromProto(ctx, coll, b.collectionProto, b.objectProto)) {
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
                             std::string(selector) + " expects a collection, not " + formatValue(rt, ctx, coll));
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
    return makeValueSequence(rt, ctx, elementsOf(rt, ctx, r, "asValueSequence"));
}

// =====================  Class side (addendum §4.4)  =========================
//
// ValueSequence cannot be subclassed (VC2), so the receiver of a class-side
// constructor is ValueSequence itself.

// ValueSequence new → the empty sequence. `basicNew` answers the same: a
// ValueSequence is never a mutable object, so there is no uninitialised one.
const proto::ProtoObject* prim_VSeq_classNew(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject*,
                                             const proto::ProtoObject* const*, int) {
    return makeValueSequence(rt, ctx, ctx->newList());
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
    return makeValueSequence(rt, ctx, elementsOf(rt, ctx, a[0], "withAll:"));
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
}

} // namespace protoST
