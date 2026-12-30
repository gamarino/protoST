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
