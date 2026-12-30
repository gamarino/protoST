// The value collections (explicit state II, addendum §4): white-box checks of
// what a black-box test cannot see.
//
// ValueMap and ValueSet keep a protoCore ProtoMap reached only through the
// hashed helper, as Dictionary and Set do. Two things depend on the slot
// structure and are invisible to the language:
// - the hash of addendum §4.7 folds the slot words of the map, and sums the
//   value hashes inside a slot, so it must not depend on the order in which
//   colliding keys entered their slot;
// - `__size__` carries the entry count, because ProtoMap::getSize counts
//   slots (collection_prims.cpp), so it must equal a recount of the entries
//   when keys collide.
// Both are tested with keys whose hash is forced equal, as
// test_hashed_collections.cpp forces collisions.

#include "ValuesTestSupport.h"

#include <climits>
#include <sstream>

using namespace protoSTTest;

namespace {

// Keys of class K are equal by their n, and all hash to 7: every K key lands
// in one slot of the map.
const char* kCollidingKeys =
    "Object subclass: #K instanceVariableNames: 'n'.\n"
    "K >> n  ^ n.\n"
    "K >> setN: x  n := x.\n"
    "K >> = other  ^ (other isKindOf: K) and: [n = other n].\n"
    "K >> hash  ^ 7.\n";

void countEntry(proto::ProtoContext*, void* self, const proto::ProtoObject*, const proto::ProtoObject*) {
    ++*static_cast<long long*>(self);
}

// The entries of a hashed value collection, counted through protoCore's
// helper, and the count it stores.
void storedAndCounted(Host& h, const proto::ProtoObject* coll, long long& stored, long long& counted) {
    proto::ProtoContext* ctx = h.ctx();
    const proto::ProtoObject* data = coll->getAttribute(ctx, h.sym("__data__"));
    REQUIRE(data != nullptr);
    const proto::ProtoMap* map = data->asMap(ctx);
    REQUIRE(map != nullptr);
    const proto::ProtoObject* size = coll->getAttribute(ctx, h.sym("__size__"));
    REQUIRE(size != nullptr);
    stored = size->asLong(ctx);
    counted = 0;
    proto::hashedForEach(ctx, map, &counted, countEntry);
}

} // namespace

TEST_CASE("ValueCollections: hashed hash agrees with = across insertion orders and forced collisions",
          "[value_collections]") {
    Host h;
    h.run(kCollidingKeys);
    h.run("| a b s t |\n"
          "a := ValueMap new.\n"
          "1 to: 10 do: [:i | a := a withAt: (K new setN: i) put: i * i].\n"
          "a := (a withAt: 1 put: #one) withAt: 2.5 put: #half.\n"
          "b := ValueMap new withAt: 2.5 put: #half.\n"
          "10 to: 1 by: -1 do: [:i | b := b withAt: (K new setN: i) put: i * i].\n"
          "b := b withAt: 1 put: #one.\n"
          "s := ValueSet new.\n"
          "1 to: 10 do: [:i | s := s with: (K new setN: i)].\n"
          "t := ValueSet new.\n"
          "10 to: 1 by: -1 do: [:i | t := t with: (K new setN: i)].\n"
          "Smalltalk at: #MapA put: a; at: #MapB put: b; at: #SetS put: s; at: #SetT put: t.\n"
          "Smalltalk at: #MapC put: (a withoutKey: (K new setN: 4)).\n"
          "Smalltalk at: #SetU put: (s without: (K new setN: 4)).\n"
          "Smalltalk at: #Checks put: {\n"
          "  a = b. a hash = b hash. s = t. s hash = t hash.\n"
          "  (a at: (K new setN: 3)) = 9. s includes: (K new setN: 10).\n"
          "  a = (b withAt: (K new setN: 3) put: 0). s = (t without: (K new setN: 1)) }.\n");
    const proto::ProtoObject* checks = h.global("Checks");
    const proto::ProtoList* list = checks->getAttribute(h.ctx(), h.sym("__data__"))->asList(h.ctx());
    REQUIRE(list != nullptr);
    REQUIRE(list->getSize(h.ctx()) == 8);
    const char* names[8] = {"maps =", "maps hash =", "sets =", "sets hash =", "colliding at:",
                            "colliding includes:", "a different value is not =", "a missing element is not ="};
    const bool expected[8] = {true, true, true, true, true, true, false, false};
    for (int i = 0; i < 8; ++i) {
        INFO(names[i]);
        CHECK((list->getAt(h.ctx(), i) == PROTO_TRUE) == expected[i]);
    }
    struct Case { const char* global; long long size; };
    const Case cases[] = {{"MapA", 12}, {"MapB", 12}, {"MapC", 11}, {"SetS", 10}, {"SetT", 10}, {"SetU", 9}};
    for (const Case& c : cases) {
        INFO(c.global);
        long long stored = -1, counted = -1;
        storedAndCounted(h, h.global(c.global), stored, counted);
        CHECK(stored == c.size);
        CHECK(counted == stored);
    }
}

namespace protoST {
// Defined in object_prims.cpp: run a method by name, as a send does.
const proto::ProtoObject* sendDynamic(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* recv,
                                      const proto::ProtoString* selector, const proto::ProtoObject* const* args,
                                      int argc, bool* understood);
} // namespace protoST

// Addendum §4.5 and §4.10: an update that changes nothing answers the
// receiver and allocates nothing. Each update is sent once to warm the
// method lookup, then measured with ProtoContext::allocatedCellsCount, the
// public counter of cells this context allocated. The control (an update that
// does change the value) shows that the counter sees an update's cells.
TEST_CASE("ValueCollections: an update that changes nothing allocates no cell", "[value_collections][cells]") {
    Host h;
    h.run("Smalltalk at: #S put: (ValueSet withAll: #(1 2)); at: #M put: (ValueMap new withAt: 1 put: 10).\n"
          "Smalltalk at: #Empty put: #().");
    proto::ProtoContext* ctx = h.ctx();
    const proto::ProtoObject* set = h.global("S");
    const proto::ProtoObject* map = h.global("M");
    const proto::ProtoObject* empty = h.global("Empty");
    const proto::ProtoObject* one = ctx->fromLong(1);
    const proto::ProtoObject* three = ctx->fromLong(3);
    const proto::ProtoObject* ten = ctx->fromLong(10);
    const proto::ProtoObject* ninetyNine = ctx->fromLong(99);
    struct Case {
        const char* name;
        const proto::ProtoObject* receiver;
        const char* selector;
        std::vector<const proto::ProtoObject*> args;
        bool changes;
    };
    const Case cases[] = {
        {"ValueSet with: present", set, "with:", {one}, false},
        {"ValueSet without: absent", set, "without:", {ninetyNine}, false},
        {"ValueSet withAll: empty", set, "withAll:", {empty}, false},
        {"ValueMap withAt:put: same value", map, "withAt:put:", {one, ten}, false},
        {"ValueMap withoutKey: absent", map, "withoutKey:", {ninetyNine}, false},
        {"ValueMap withAll: empty", map, "withAll:", {empty}, false},
        {"ValueSet with: absent (control)", set, "with:", {three}, true},
    };
    for (const Case& c : cases) {
        INFO(c.name);
        const proto::ProtoString* selector = h.sym(c.selector);
        const int argc = static_cast<int>(c.args.size());
        bool understood = false;
        protoST::sendDynamic(h.rt, ctx, c.receiver, selector, c.args.data(), argc, &understood);   // warm
        REQUIRE(understood);
        const proto::proto_ulong before = ctx->allocatedCellsCount;
        const proto::ProtoObject* answer =
            protoST::sendDynamic(h.rt, ctx, c.receiver, selector, c.args.data(), argc, &understood);
        const proto::proto_ulong after = ctx->allocatedCellsCount;
        const long long cells = static_cast<long long>(after - before);
        WARN(c.name << ": cells " << cells);
        if (c.changes) {
            CHECK(answer != c.receiver);
            CHECK(cells > 0);
        } else {
            CHECK(answer == c.receiver);
            CHECK(cells == 0);
        }
    }
}

namespace {

// The cells one send allocates, measured with ProtoContext::allocatedCellsCount
// after a warming send. protoST runs every method of a thread in that thread's
// one context, so the counter sees every cell the send makes, except when
// protoCore zeroes it: ProtoContext::safepoint() hands the young chain to the
// collector and sets the counter to 0 once it exceeds
// ProtoSpace::maxAllocatedCellsPerContext, and protoST calls safepoint() at
// engine entry, call entry and back-edges, so a reset can land inside a
// measured send that runs bytecode. A reading taken across a reset is a
// fragment, below the true figure and possibly below a bound, so it must never
// be measured: the case runs only in its own ctest registration, with
// PROTOCORE_GC_CONTEXT_THRESHOLD at its maximum (tests/CMakeLists.txt), and
// REQUIREs that threshold before it measures. As a second guard, each send is
// read three times and the three readings must be non-negative and equal (the
// code is deterministic), and an operation that changes the value must read at
// least one cell (a control on the instrument, not a bound).
long long cellsOf(Host& h, const proto::ProtoObject* receiver, const char* selector,
                  const std::vector<const proto::ProtoObject*>& args, bool changes) {
    proto::ProtoContext* ctx = h.ctx();
    const proto::ProtoString* sel = h.sym(selector);
    const int argc = static_cast<int>(args.size());
    bool understood = false;
    protoST::sendDynamic(h.rt, ctx, receiver, sel, args.data(), argc, &understood);   // warm
    REQUIRE(understood);
    long long readings[3];
    for (long long& cells : readings) {
        const proto::proto_ulong before = ctx->allocatedCellsCount;
        protoST::sendDynamic(h.rt, ctx, receiver, sel, args.data(), argc, &understood);
        const proto::proto_ulong after = ctx->allocatedCellsCount;
        cells = static_cast<long long>(after) - static_cast<long long>(before);
    }
    INFO(selector << ": readings " << readings[0] << ", " << readings[1] << ", " << readings[2]);
    REQUIRE(readings[0] >= 0);
    REQUIRE(readings[1] == readings[0]);
    REQUIRE(readings[2] == readings[0]);
    if (changes) REQUIRE(readings[0] >= 1);
    return readings[0];
}

} // namespace

// Addendum §4.10: the cost of a value collection in cells per operation,
// measured, not assumed. Every figure is reported (WARN) as one table; only
// three are bounds: an update that changes nothing allocates no cell, a
// conversion that shares the snapshot allocates at most 4, and withAt:put: on
// 10 000 elements stays logarithmic (at most 64).
// Hidden from test discovery ([.]): it runs only as the ctest
// "ValueCollections: cells per operation" registered in tests/CMakeLists.txt
// with the context handover disabled, and fails anywhere else.
TEST_CASE("ValueCollections: cells per operation", "[.][value_collections][cells]") {
    Host h;
    // No handover may reset the counter during the case (see cellsOf).
    REQUIRE(h.ctx()->space->maxAllocatedCellsPerContext == UINT_MAX);
    h.run("Object valueSubclass: #V2 instanceVariableNames: 'a b'.\n"
          "Object valueSubclass: #V6 instanceVariableNames: 'a b c d e f'.\n"
          "Smalltalk at: #P2 put: (V2 a: 1 b: 2).\n"
          "#(2 5 100 10000) do: [:n | | arr m |\n"
          "  arr := (1 to: n) asArray.\n"
          "  m := ValueMap new.\n"
          "  1 to: n do: [:i | m := m withAt: i put: i].\n"
          "  Smalltalk at: ('Arr', n printString) asSymbol put: arr.\n"
          "  Smalltalk at: ('Seq', n printString) asSymbol put: arr asValueSequence.\n"
          "  Smalltalk at: ('Map', n printString) asSymbol put: m].\n");
    proto::ProtoContext* ctx = h.ctx();
    auto num = [ctx](long long v) { return ctx->fromLong(v); };
    std::ostringstream table;
    table << "cells per operation (addendum 4.10)\n";
    auto row = [&table](const std::string& name, long long cells) {
        table << "  " << name << ": " << cells << "\n";
    };

    const long long wEmpty = cellsOf(h, h.global("ValueSequence"), "new", {}, true);
    const long long wTwo = cellsOf(h, h.global("ValueSequence"), "with:with:", {num(1), num(2)}, true);
    row("W: ValueSequence new", wEmpty);
    row("W + list: ValueSequence with:with:", wTwo);
    row("value class birth, 2 fields", cellsOf(h, h.global("V2"), "a:b:", {num(1), num(2)}, true));
    row("value class birth, 6 fields",
        cellsOf(h, h.global("V6"), "a:b:c:d:e:f:", {num(1), num(2), num(3), num(4), num(5), num(6)}, true));
    row("value class withA:", cellsOf(h, h.global("P2"), "withA:", {num(9)}, true));

    for (long long n : {2LL, 5LL, 100LL, 10000LL}) {
        const std::string suffix = std::to_string(n);
        const proto::ProtoObject* seq = h.global(("Seq" + suffix).c_str());
        const proto::ProtoObject* map = h.global(("Map" + suffix).c_str());
        const proto::ProtoObject* arr = h.global(("Arr" + suffix).c_str());
        const long long middle = n / 2;
        const long long atPut = cellsOf(h, seq, "withAt:put:", {num(middle), num(0)}, true);
        const long long identity = cellsOf(h, seq, "withAt:put:", {num(middle), num(middle)}, false);
        const long long sharing = cellsOf(h, arr, "asValueSequence", {}, true);
        row("n=" + suffix + " ValueSequence withAt:put:", atPut);
        row("n=" + suffix + " ValueSequence with:", cellsOf(h, seq, "with:", {num(0)}, true));
        row("n=" + suffix + " ValueSequence withoutAt:", cellsOf(h, seq, "withoutAt:", {num(middle)}, true));
        row("n=" + suffix + " ValueMap withAt:put: (new key)", cellsOf(h, map, "withAt:put:", {num(n + 1), num(0)}, true));
        row("n=" + suffix + " identity-rule withAt:put:", identity);
        row("n=" + suffix + " Array asValueSequence (sharing)", sharing);
        INFO("n = " << n);
        CHECK(identity == 0);
        CHECK(sharing <= 4);
        if (n == 10000) CHECK(atPut <= 64);
    }
    WARN(table.str());
}

// replaceFrom:to:with: and copyReplaceFrom:to:with: on a 10 000-element Array
// are built from protoCore list slices: O(log n) cells, no mutable for the
// receiver's new store or for reading the replacement. A per-element copy
// would need thousands of cells. Hidden from discovery ([.]) for the reason
// cellsOf gives: it runs only as its own ctest (tests/CMakeLists.txt).
TEST_CASE("Collections: replaceFrom:to:with: cells and mutables", "[.][collections][cells]") {
    Host h;
    REQUIRE(h.ctx()->space->maxAllocatedCellsPerContext == UINT_MAX);
    h.run("Smalltalk at: #A put: (1 to: 10000) asArray.\n"
          "Smalltalk at: #Small put: #(7 8 9).\n"
          "Smalltalk at: #Big put: (1 to: 5000) asArray.\n"
          "Smalltalk at: #Seq put: A asValueSequence.\n");
    proto::ProtoContext* ctx = h.ctx();
    auto num = [ctx](long long v) { return ctx->fromLong(v); };
    const proto::ProtoObject* a = h.global("A");
    const proto::ProtoObject* small = h.global("Small");
    const proto::ProtoObject* big = h.global("Big");

    const long long births = static_cast<long long>(protoST::mutableBirthCount(ctx));
    const long long inPlace = cellsOf(h, a, "replaceFrom:to:with:", {num(5000), num(5002), small}, true);
    const long long wide = cellsOf(h, a, "replaceFrom:to:with:", {num(2001), num(7000), big}, true);
    const long long from = cellsOf(h, a, "replaceFrom:to:with:startingAt:",
                                   {num(10), num(1009), big, num(100)}, true);
    CHECK(static_cast<long long>(protoST::mutableBirthCount(ctx)) - births == 0);
    const long long copied = cellsOf(h, a, "copyReplaceFrom:to:with:", {num(5000), num(4999), small}, true);
    const long long arrayBirths = static_cast<long long>(protoST::mutableBirthCount(ctx));
    const long long valueCopy =
        cellsOf(h, h.global("Seq"), "copyReplaceFrom:to:with:", {num(5000), num(5002), small}, true);
    // A ValueSequence copy is a value: no mutable (an Array copy is one).
    CHECK(static_cast<long long>(protoST::mutableBirthCount(ctx)) - arrayBirths == 0);
    CHECK(valueCopy <= 256);
    WARN("cells: replaceFrom: 3 elements " << inPlace << ", 5000 elements " << wide
         << ", startingAt: 1000 elements " << from << ", copyReplaceFrom: insert " << copied);
    CHECK(inPlace <= 256);
    CHECK(wide <= 256);
    CHECK(from <= 256);
    CHECK(copied <= 256);
}
