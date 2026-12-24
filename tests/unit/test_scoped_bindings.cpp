// ScopedValue's binding stack (runtime/ScopedBindings.h, LANGUAGE.md §8.8):
// nesting, the hidden ranges of handler blocks (which may overlap, as they do
// under outer and pass), the barrier floor, and their interplay. The stack
// keys on pointer identity only, so plain addresses stand for the variables
// and values.

#include <catch2/catch_all.hpp>

#include "runtime/ScopedBindings.h"

namespace {
const proto::ProtoObject* obj(const char* p) { return reinterpret_cast<const proto::ProtoObject*>(p); }
const char kVarA = 'a', kVarB = 'b', kOne = '1', kTwo = '2', kThree = '3';
const proto::ProtoObject* A() { return obj(&kVarA); }
const proto::ProtoObject* B() { return obj(&kVarB); }
const proto::ProtoObject* V1() { return obj(&kOne); }
const proto::ProtoObject* V2() { return obj(&kTwo); }
const proto::ProtoObject* V3() { return obj(&kThree); }
} // namespace

using protoST::ScopedBinding;
using protoST::ScopedBindingsHidden;
using protoST::scopedBindingDepth;
using protoST::scopedBindingLookup;

TEST_CASE("ScopedBindings: the innermost binding wins and every binding ends with its scope",
          "[scoped]") {
    REQUIRE(scopedBindingDepth() == 0);
    REQUIRE(scopedBindingLookup(A()) == nullptr);
    {
        ScopedBinding a1(A(), V1());
        REQUIRE(scopedBindingLookup(A()) == V1());
        REQUIRE(scopedBindingLookup(B()) == nullptr);
        {
            ScopedBinding b2(B(), V2());
            ScopedBinding a3(A(), V3());
            REQUIRE(scopedBindingLookup(A()) == V3());
            REQUIRE(scopedBindingLookup(B()) == V2());
        }
        REQUIRE(scopedBindingLookup(A()) == V1());
        REQUIRE(scopedBindingLookup(B()) == nullptr);
    }
    REQUIRE(scopedBindingDepth() == 0);
}

TEST_CASE("ScopedBindings: a binding ends when an exception leaves its scope", "[scoped]") {
    try {
        ScopedBinding a1(A(), V1());
        throw 1;
    } catch (int) {
    }
    REQUIRE(scopedBindingDepth() == 0);
    REQUIRE(scopedBindingLookup(A()) == nullptr);
}

TEST_CASE("ScopedBindings: hidden ranges nest and overlap, as outer and pass make them",
          "[scoped]") {
    ScopedBinding a1(A(), V1());               // the outer on:do: is established here (depth 1)
    const std::size_t outerDepth = scopedBindingDepth();
    ScopedBinding a2(A(), V2());               // the inner on:do: is established here (depth 2)
    const std::size_t innerDepth = scopedBindingDepth();
    ScopedBinding a3(A(), V3());               // bound inside the protected block, then a signal
    {
        ScopedBindingsHidden inner(innerDepth);   // the inner handler runs
        REQUIRE(scopedBindingLookup(A()) == V2());
        {
            ScopedBinding b1(B(), V1());           // bound by the inner handler block itself
            REQUIRE(scopedBindingLookup(B()) == V1());
            ScopedBindingsHidden outer(outerDepth);  // its outer runs the outer handler
            REQUIRE(scopedBindingLookup(A()) == V1());
            REQUIRE(scopedBindingLookup(B()) == nullptr);
        }
        REQUIRE(scopedBindingLookup(A()) == V2());  // back in the inner handler
    }
    REQUIRE(scopedBindingLookup(A()) == V3());      // resumed: the protected block again
}

TEST_CASE("ScopedBindings: a barrier hides everything below it, and nests", "[scoped]") {
    ScopedBinding a1(A(), V1());
    const std::size_t outerFloor = protoST::scopedBindingsRaiseFloor();
    REQUIRE(scopedBindingLookup(A()) == nullptr);
    {
        ScopedBinding a2(A(), V2());
        REQUIRE(scopedBindingLookup(A()) == V2());
        const std::size_t innerFloor = protoST::scopedBindingsRaiseFloor();
        REQUIRE(scopedBindingLookup(A()) == nullptr);
        {
            ScopedBinding b3(B(), V3());
            ScopedBindingsHidden handler(scopedBindingDepth() - 1);  // a handler above the barrier
            REQUIRE(scopedBindingLookup(B()) == nullptr);
            REQUIRE(scopedBindingLookup(A()) == nullptr);
        }
        protoST::scopedBindingsRestoreFloor(innerFloor);
        REQUIRE(scopedBindingLookup(A()) == V2());
    }
    protoST::scopedBindingsRestoreFloor(outerFloor);
    REQUIRE(scopedBindingLookup(A()) == V1());
}
