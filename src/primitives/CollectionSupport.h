#pragma once
// The few things a primitive file outside collection_prims.cpp needs to build
// and read protoST collections from C++ (msgpack_prims.cpp and
// value_collection_prims.cpp are the users). The
// representation (a mutable child of the class prototype holding `__data__`)
// stays private to collection_prims.cpp; everything goes through here, so there
// is one place that knows it.

#include "protoST/STRuntime.h"
#include "runtime/ListIndex.h"   // listIndex: every index handed to a ProtoList
#include "protoCore.h"

#include <cstddef>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace protoST {

// True when `obj` is a class object (it owns `__class_name__`), which is not
// an instance of any collection.
bool isClassObject(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* obj);

// True when `obj` has `target` in its prototype chain (the walk stops at the
// protoST Object root, as the collection primitives do).
bool inheritsFromProto(proto::ProtoContext* ctx, const proto::ProtoObject* obj,
                       const proto::ProtoObject* target, const proto::ProtoObject* objectProto);

// A new Array holding `data`.
const proto::ProtoObject* makeArrayInstance(STRuntime& rt, proto::ProtoContext* ctx,
                                            const proto::ProtoList* data);
// A new read-only Array holding `data` (a literal array, addendum §5.3): the
// immutable object makeArrayInstance clones, never a mutable. Its writers are
// refused by the write sites below.
const proto::ProtoObject* makeImmutableArrayInstance(STRuntime& rt, proto::ProtoContext* ctx,
                                                     const proto::ProtoList* data);
// `r __copyWithInstVarValues: anArray` on the kernel's immutable
// NumericInterval `r` (S59): another one built as from:to:by: builds it
// (__immutableIntervalFrom:to:by:), from `r`'s start, stop and step, each
// replaced by the value given under its `_iv_` key in `keys` (interned
// symbols, parallel to `values`). A zero step is refused, as from:to:by:
// refuses it. The values are held by the caller.
const proto::ProtoObject* copyNumericIntervalWithFields(STRuntime& rt, proto::ProtoContext* ctx,
                                                        const proto::ProtoObject* r,
                                                        const std::vector<const proto::ProtoString*>& keys,
                                                        const std::vector<const proto::ProtoObject*>& values);

// The immutable empty form of `cls` when it is one of the kernel classes
// whose own instances are born immutable (S61), compared by identity:
// `nil -> nil` for Association, an Interval and a NumericInterval without
// bounds, and the empty ValueSequence, ValueMap and ValueSet; and '' for
// String, Symbol and a program's subclass of either (S60, a chain read).
// The one source of these forms: each class's own basicNew (and new, where
// it answers the same) answers it, and so does newInstance
// (InstanceTemplate.h) when the class has no instance template, which these
// classes never hold. nullptr for every other receiver, a program's
// subclass of Association, Interval or NumericInterval included.
const proto::ProtoObject* kernelImmutableEmptyForm(STRuntime& rt, proto::ProtoContext* ctx,
                                                   const proto::ProtoObject* cls);

// Signals ModificationForbidden for a write of `selector` that `receiver`
// refused (protoCore answered another object than the receiver): VC4 for an
// Array, the generic VC1 for a value collection, VC5 for an Association
// (addendum §7). Never returns.
[[noreturn]] void refuseImmutableCollectionWrite(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* receiver, const char* selector);

// A new, empty Dictionary; dictionaryPut adds (or replaces) an entry.
const proto::ProtoObject* makeEmptyDictionary(STRuntime& rt, proto::ProtoContext* ctx);
void dictionaryPut(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* dict,
                   const proto::ProtoObject* key, const proto::ProtoObject* value);

// True for an instance of Array or OrderedCollection (or a subclass of either),
// not for a class object.
bool isArrayOrOrdered(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* o);
// The elements of such an instance (or of a ValueSequence, which holds its
// elements the same way), as the immutable list it holds.
const proto::ProtoList* arrayOrOrderedElements(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* o);
// A list (or map snapshot) as a value the collector can be told to keep: the
// same pointer protoCore uses for it, typed as an object.
const proto::ProtoObject* asRootable(const proto::ProtoList* list);

// The elements of a kernel collection read from its immutable snapshot,
// creating no mutable object: an Array, OrderedCollection or Bag (its list),
// a Set or ValueSet (its elements), a Dictionary or ValueMap (its values) or
// an Interval (computed: a native one from its bounds, the kernel's
// NumericInterval through its own `size` and `at:`, kept in a list answered
// as `snapshot`).
// `snapshot` receives the store the elements point into (nullptr when there
// is none); the caller keeps it pinned while it uses `out`. Answers false,
// leaving `out` empty, for any other object, including the class object
// Interval, an Interval whose `size` is not an Integer, and a user Collection
// subclass without a native store, which can only be walked through its
// do: (which gathers into a mutable collection).
bool collectionElementsWithoutMutable(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* coll,
                                      std::vector<const proto::ProtoObject*>& out,
                                      const proto::ProtoObject*& snapshot);

// True for a Dictionary (or subclass) instance; its entries in protoCore's
// order, which is unspecified.
bool isDictionary(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* o);
// Answers the snapshot map the entries point into: the caller keeps it
// reachable (pinned or rooted) for as long as it uses `out`.
const proto::ProtoObject* dictionaryEntries(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* dict,
                       std::vector<std::pair<const proto::ProtoObject*, const proto::ProtoObject*>>& out);

// Associations.
const proto::ProtoObject* makeAssociationValue(STRuntime& rt, proto::ProtoContext* ctx,
                                               const proto::ProtoObject* key,
                                               const proto::ProtoObject* value);
bool isAssociation(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* o);
const proto::ProtoObject* associationKey(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* assoc);
const proto::ProtoObject* associationValue(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* assoc);

// --- The value collections (explicit state II, addendum §4) -----------------

// A new ValueSequence over `data` (nullptr: empty): one immutable object born
// from Bootstrap::valueSequenceTemplate, never a mutable.
const proto::ProtoObject* makeValueSequence(STRuntime& rt, proto::ProtoContext* ctx,
                                            const proto::ProtoList* data);
// True for a ValueSequence instance (not the class).
bool isValueSequence(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* o);

// A new ValueMap / ValueSet over `data` (nullptr: empty) holding `size`
// entries: one immutable object born from Bootstrap::valueMapTemplate /
// valueSetTemplate with `__data__` and `__size__` set in one setAttributes,
// never a mutable. `data` is a ProtoMap used only through protoCore's hashed
// helper with stKeySemantics() (a ValueSet stores each element under itself,
// as a Set does), and `size` its entry count (ProtoMap::getSize counts slots).
const proto::ProtoObject* makeValueMap(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoMap* data,
                                       long long size);
const proto::ProtoObject* makeValueSet(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoMap* data,
                                       long long size);
// True for a ValueMap / ValueSet instance (not the class).
bool isValueMap(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* o);
bool isValueSet(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* o);
// The map and the entry count of a hashed collection (Set, Dictionary,
// ValueSet, ValueMap): an absent store reads as the empty map and 0.
const proto::ProtoMap* hashedMapOf(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* coll);
long long hashedSizeOf(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* coll);
// Adds each of the `n` elements to `start` (nullptr: an empty map) under
// itself, skipping one already present by `=`, and adds the number added to
// `size`: the one set-building loop (Set and ValueSet species, ValueSet
// constructors and updates). The caller keeps the elements alive. Answers
// `start`, allocating nothing, when nothing was added; the answer is
// unpinned, so the caller stores or pins it before allocating.
const proto::ProtoMap* dedupIntoMap(proto::ProtoContext* ctx, const proto::ProtoMap* start,
                                    const proto::ProtoObject* const* elements, std::size_t n, long long& size);
// The same over the elements of `data` (nullptr: none), which it pins before
// allocating anything.
const proto::ProtoMap* dedupIntoMap(proto::ProtoContext* ctx, const proto::ProtoMap* start,
                                    const proto::ProtoList* data, long long& size);
// The entries of a hashed collection in protoCore's ascending slot order
// (unspecified to the language); a Set or ValueSet entry is (element,
// element). Answers the snapshot map the entries point into: the caller keeps
// it pinned for as long as it uses `out`.
const proto::ProtoObject* hashedCollectionEntries(
    STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* coll,
    std::vector<std::pair<const proto::ProtoObject*, const proto::ProtoObject*>>& out);
// The elements of `data` sorted stably by `block` (nil: by <=), as a new
// list; `data` is unchanged. Runs user code; the answer is not pinned.
const proto::ProtoList* sortedListOf(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoList* data,
                                     const proto::ProtoObject* block);

// The pairs as one immutable list [k0, v0, k1, v1, ...], for the caller to
// pin before it runs user code: a pair read from a mutable Association (a
// user subclass, D77) is then alive even after that code empties it. The
// caller keeps the pairs' source reachable until the list exists.
const proto::ProtoList* pinnedPairList(
    proto::ProtoContext* ctx,
    const std::vector<std::pair<const proto::ProtoObject*, const proto::ProtoObject*>>& pairs);

// --- The collection core, shared with value_collection_prims.cpp -------------
// (pre-flight ruling C4: exported from collection_prims.cpp, never
// reimplemented.)

// True for an object whose `__data__` is a ProtoList (Array,
// OrderedCollection, Bag, ValueSequence), or a storeless instance of one of
// the three mutable list-backed classes.
bool isListBacked(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* obj);
// True for a Set / Dictionary instance (or a subclass instance).
bool isSetBacked(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* obj);
bool isDictBacked(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* obj);
// Iterates a collection's elements in order, as the derived protocol does;
// `fn` answers false to stop. Answers true when it ran to completion.
bool forEachCollectionElement(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* collection,
                              const std::function<bool(const proto::ProtoObject*)>& fn);
// The class prototype derived results of `r` are built from (`species`).
const proto::ProtoObject* speciesProtoOf(STRuntime& rt, proto::ProtoContext* ctx,
                                         const proto::ProtoObject* r);
// An instance of `classProto` (a species) holding the accumulated `data`.
const proto::ProtoObject* makeInstanceOfSpecies(STRuntime& rt, proto::ProtoContext* ctx,
                                                const proto::ProtoObject* classProto,
                                                const proto::ProtoList* data);
// `n` elements, each `element` (nil for a class-side `new: n`), refused (an
// Error naming `who`, such as "Array new:") when no heap could hold them.
const proto::ProtoList* newFilledList(proto::ProtoContext* ctx, long long n, const proto::ProtoObject* element,
                                      const char* who);
// The write points of a mutable list-backed / hashed collection. An
// immutable receiver refuses the write: `selector` names the message that
// wrote, for refuseImmutableCollectionWrite's text.
void setData(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* coll,
             const proto::ProtoList* updated, const char* selector);
void setHashedData(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* coll,
                   const proto::ProtoMap* updated, long long size, const char* selector);
// The key semantics of every hashed collection: identity, then `=`, with a
// numeric-aware hash (LANGUAGE.md §9.6).
const proto::KeySemantics& stKeySemantics();
// A new Association `key -> value`.
const proto::ProtoObject* makeAssociation(STRuntime& rt, proto::ProtoContext* ctx,
                                          const proto::ProtoObject* key,
                                          const proto::ProtoObject* value);
// A kernel class-side constructor's result re-made as an instance of the
// receiving user subclass `cls` (no-op when `cls` is `base`).
const proto::ProtoObject* instantiateAs(STRuntime& rt, proto::ProtoContext* ctx,
                                        const proto::ProtoObject* cls,
                                        const proto::ProtoObject* base,
                                        const proto::ProtoObject* inst,
                                        const std::string& selector);

} // namespace protoST
