// The instruments of the explicit-state II acceptance: what counts as a
// mutable. These cases are the controls of every later "makes no mutable"
// case: they show that the birth counter and the handle counter do see
// mutables, and how much a program that makes none moves them.
//
// Each measurement uses a runtime of its own, so that one reading cannot
// include what an earlier measurement left behind.
//
// Not covered: the -1 that `Smalltalk __mutableHandleCount` answers on a
// truncated scan has no test, because Smalltalk code cannot set the cell
// budget. Only the C++ function's throw is tested.

#include "ValuesTestSupport.h"

using namespace protoSTTest;

namespace {

// What each control requires of its counter. The programs below make twice as
// many mutables: the margin absorbs dead entries of earlier work that a
// collection may release between the two readings.
constexpr long long kRequired = 10000;

// 20000 mutable objects that are never written.
const char* kUnwritten =
    "| acc | acc := Array new: 20000. 1 to: 20000 do: [:i | acc at: i put: Object new]. acc.";

const char* kPointDefs =
    "Object subclass: #MPt instanceVariableNames: 'x y'.\n"
    "MPt >> setX: ax y: ay  x := ax. y := ay.\n";

// 20000 mutable objects, each written.
const char* kWritten =
    "| acc | acc := Array new: 20000. 1 to: 20000 do: [:i | acc at: i put: (MPt new setX: i y: i)]. acc.";

const char* kNoMutable = "| s | s := 0. 1 to: 100000 do: [:i | s := s + i]. s.";

} // namespace

TEST_CASE("Values: the birth counter counts mutable births, written or not",
          "[values][handles]") {
    Host births;
    const long long born = birthDelta(births, "", kUnwritten);
    Host handles;
    // Unwritten mutables have no table entry (addendum §1.1).
    const long long entries = handleDelta(handles, "", kUnwritten);
    WARN("unwritten: births " << born << ", table entries " << entries);
    REQUIRE(born >= kRequired);
}

TEST_CASE("Values: the handle counter sees live written mutables", "[values][handles]") {
    Host handles;
    const long long entries = handleDelta(handles, kPointDefs, kWritten);
    Host births;
    const long long born = birthDelta(births, kPointDefs, kWritten);
    WARN("written: births " << born << ", table entries " << entries);
    REQUIRE(entries >= kRequired);
    REQUIRE(born >= kRequired);
}

TEST_CASE("Values: a program that makes no mutable raises neither count",
          "[values][handles]") {
    Host births;
    const long long born = birthDelta(births, "", kNoMutable);
    Host handles;
    const long long entries = handleDelta(handles, "", kNoMutable);
    WARN("no mutable: births " << born << ", table entries " << entries);
    CHECK(born <= kHandleSlack);
    CHECK(entries <= kHandleSlack);
}

TEST_CASE("Values: a truncated scan is an error, never a smaller count",
          "[values][handles]") {
    Host h;
    h.run("Smalltalk at: #Kept put: (Array new: 100).");
    CHECK_NOTHROW(protoST::mutableHandleCount(h.ctx()));
    // A budget of one cell cannot cover the table.
    CHECK_THROWS_AS(protoST::mutableHandleCount(h.ctx(), 1), protoST::NativeError);
}
