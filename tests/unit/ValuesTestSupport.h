// Shared by the "explicit state II" unit files (protoST 0.20.0): a runtime
// that runs source text, and the two instruments that show whether a piece of
// code made a mutable object.
//
//   birthDelta  - mutable births (protoST::mutableBirthCount): every mutable
//                 made, written or not.
//   handleDelta - entries in protoCore's global mutable table
//                 (protoST::mutableHandleCount): written live mutables. It
//                 throws on a truncated scan, so a case that uses it cannot
//                 pass on an incomplete count.
//
// A "makes no mutable" case checks both deltas against kHandleSlack; its
// control checks that the same instrument does see the mutables.
#pragma once

#include <catch2/catch_all.hpp>

#include <memory>
#include <string>
#include <vector>

#include "protoST/STRuntime.h"
#include "frontend/Parser.h"
#include "frontend/Compiler.h"
#include "primitives/state_prims.h"
#include "runtime/BytecodeModule.h"
#include "runtime/NativeError.h"
#include "runtime/TransientPin.h"
#include "protoCore.h"

namespace protoSTTest {

// The mutables a measurement may see that the measured code did not ask for
// (plan decision D-i).
constexpr long long kHandleSlack = 16;

struct Host {
    std::vector<std::unique_ptr<protoST::BytecodeModule>> kept;
    protoST::STRuntime rt;

    const proto::ProtoObject* run(const std::string& src) {
        protoST::Parser P(src.c_str());
        auto ast = P.parseModule();
        REQUIRE(P.errors().empty());
        protoST::Compiler C;
        auto bc = C.compileModule(*ast);
        if (C.hasErrors()) FAIL(C.errors().front());
        const proto::ProtoObject* r = nullptr;
        std::string error;
        try {
            r = rt.runTopLevel(*bc);
        } catch (const std::exception& e) {
            error = protoST::nativeErrorText(e);
        }
        if (!error.empty()) FAIL("runTopLevel failed: " << error);
        kept.push_back(std::move(bc));
        return r;
    }
    proto::ProtoContext* ctx() { return rt.rootCtx(); }
};

// Runs `setup` (may be empty), reads `count`, runs `body`, reads `count`
// again and answers after - before. The value `body` answers stays pinned
// during the second reading, so everything reachable from it is still alive
// when it is counted: return what the case builds.
template <typename Count>
long long countDelta(Host& h, const char* setup, const char* body, Count count) {
    if (setup && *setup) h.run(setup);
    const unsigned long long before = count(h.ctx());
    const proto::ProtoObject* result = h.run(body);
    protoST::TransientPin keep(h.ctx(), result);
    const unsigned long long after = count(h.ctx());
    return static_cast<long long>(after) - static_cast<long long>(before);
}

inline long long birthDelta(Host& h, const char* setup, const char* body) {
    return countDelta(h, setup, body, [](proto::ProtoContext* c) {
        return protoST::mutableBirthCount(c);
    });
}

inline long long handleDelta(Host& h, const char* setup, const char* body) {
    return countDelta(h, setup, body, [](proto::ProtoContext* c) {
        return protoST::mutableHandleCount(c);
    });
}

} // namespace protoSTTest
