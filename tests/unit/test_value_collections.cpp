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
