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

// Explicit-state spec §5.3, addendum A3: a value is born from the generated
// constructor as one immutable object, so 10 000 births make no mutable. The
// values are held in a ValueSequence, which is a value too.
TEST_CASE("Values: value-class births add no mutable-table entry", "[values][handles]") {
    const char* setup = "Object valueSubclass: #Pt instanceVariableNames: 'x y'.";
    const char* body =
        "| acc | acc := ValueSequence new. 1 to: 10000 do: [:i | acc := acc with: (Pt x: i y: i)]. acc.";
    Host births;
    const long long born = birthDelta(births, setup, body);
    Host handles;
    const long long entries = handleDelta(handles, setup, body);
    WARN("value births: births " << born << ", table entries " << entries);
    CHECK(born <= kHandleSlack);
    CHECK(entries <= kHandleSlack);
}

// Explicit-state spec §5.3, addendum A6, §6.2: a birth through a validating,
// normalising initialize (inlined conditionals only, no capturing block) runs
// the pre-birth initializer in a frame of its own and makes no mutable: the
// fields are frame temporaries and RETURN_FIELDS answers an immutable list.
TEST_CASE("Values: births through initialize add no mutable-table entry", "[values][handles]") {
    const char* setup =
        "Object valueSubclass: #Span instanceVariableNames: 'low high'.\n"
        "Span >> initialize\n"
        "  (low isNumber and: [high isNumber]) ifFalse: [\n"
        "    ^ InvalidArgument signal: 'Span: low and high are numbers'].\n"
        "  low > high ifTrue: [ | t | t := low. low := high. high := t ].\n"
        "\n";
    const char* body =
        "| acc | acc := ValueSequence new.\n"
        "1 to: 10000 do: [:i | acc := acc with: (Span low: i + 1 high: i)].\n"
        "((acc at: 7) low = 7 and: [(acc at: 7) high = 8]) ifFalse: [Error signal: 'not normalised'].\n"
        "acc.";
    Host births;
    const long long born = birthDelta(births, setup, body);
    Host handles;
    const long long entries = handleDelta(handles, setup, body);
    WARN("births through initialize: births " << born << ", table entries " << entries);
    CHECK(born <= kHandleSlack);
    CHECK(entries <= kHandleSlack);
}

// Explicit-state spec §5.4, addendum A5, pre-flight ruling C20: an update is
// one birth through the construction path, so 10 000 chained withX: make no
// mutable, and neither do 1 000 withAll: whose Dictionary argument (one
// mutable, built once outside the loop) is read through its entries, never
// through `associations`. Each withAll: births: withY: 0 first moves y away
// from the 5 that withAll: then writes back. Every 100th value is kept in one pre-sized Array.
TEST_CASE("Values: withX: and withAll: add no mutable-table entry", "[values][handles]") {
    const char* setup = "Object valueSubclass: #Pt instanceVariableNames: 'x y'.";
    const char* body =
        "| p kept d q |\n"
        "kept := Array new: 100.\n"
        "p := Pt x: 0 y: 0.\n"
        "1 to: 10000 do: [:i | p := p withX: i. i \\\\ 100 = 0 ifTrue: [kept at: i // 100 put: p]].\n"
        "(p x = 10000 and: [(kept at: 7) x = 700]) ifFalse: [Error signal: 'withX: answered the wrong value'].\n"
        "d := Dictionary new. d at: #y put: 5.\n"
        "q := p.\n"
        "1 to: 1000 do: [:i | q := (q withY: 0) withAll: d.\n"
        "  q y = 5 ifFalse: [Error signal: 'withAll: answered the wrong value']].\n"
        "(q x = 10000 and: [q y = 5]) ifFalse: [Error signal: 'withAll: answered the wrong value'].\n"
        "{ p. q. kept }.";
    Host births;
    const long long born = birthDelta(births, setup, body);
    Host handles;
    const long long entries = handleDelta(handles, setup, body);
    WARN("withX: and withAll:: births " << born << ", table entries " << entries);
    CHECK(born <= kHandleSlack);
    CHECK(entries <= kHandleSlack);
}

// Explicit-state spec §5.8: copy and shallowCopy answer the receiver, and
// deepCopy, =, and hash read the fields and birth through the constructor:
// none of them makes a mutable.
TEST_CASE("Values: copies, = and hash of values add no mutable-table entry", "[values][handles]") {
    const char* setup = "Object valueSubclass: #Pt instanceVariableNames: 'x y'.";
    const char* body =
        "| p d n |\n"
        "p := Pt x: 1 y: 2. n := 0.\n"
        "1 to: 10000 do: [:i |\n"
        "  (p copy == p and: [p shallowCopy == p]) ifFalse: [Error signal: 'a copy is not the receiver'].\n"
        "  d := p deepCopy.\n"
        "  (d = p and: [d hash = p hash]) ifTrue: [n := n + 1]].\n"
        "n = 10000 ifFalse: [Error signal: 'deepCopy is not equal'].\n"
        "d.";
    Host births;
    const long long born = birthDelta(births, setup, body);
    Host handles;
    const long long entries = handleDelta(handles, setup, body);
    WARN("copies, = and hash: births " << born << ", table entries " << entries);
    CHECK(born <= kHandleSlack);
    CHECK(entries <= kHandleSlack);
}

// Fix round 1 ruling on withAll:: a Set argument (one mutable, built once
// outside the loop) is read from its immutable snapshot, never converted
// with asArray, so 1 000 updates, each a birth, make no mutable.
TEST_CASE("Values: withAll: with a Set argument adds no mutable", "[values][handles]") {
    const char* setup = "Object valueSubclass: #Pt instanceVariableNames: 'x y'.";
    const char* body =
        "| s q |\n"
        "s := Set new. s add: #y -> 5.\n"
        "q := Pt x: 1 y: 2.\n"
        "1 to: 1000 do: [:i | q := (q withY: 0) withAll: s.\n"
        "  q y = 5 ifFalse: [Error signal: 'withAll: answered the wrong value']].\n"
        "q.";
    Host births;
    const long long born = birthDelta(births, setup, body);
    Host handles;
    const long long entries = handleDelta(handles, setup, body);
    WARN("withAll: with a Set: births " << born << ", table entries " << entries);
    CHECK(born <= kHandleSlack);
    CHECK(entries <= kHandleSlack);
}

// Addendum §4.5, §6.2: every update of a ValueSequence births one immutable
// object over the new ProtoList, and asValueSequence of an Array shares its
// snapshot in one immutable object, so none of these phases makes a mutable.
// Each phase keeps its final value (the conversions are kept in a
// ValueSequence), so what it built is alive when it is counted.
TEST_CASE("Values: ValueSequence updates add no mutable-table entry", "[values][handles]") {
    struct Phase { const char* name; const char* setup; const char* body; };
    const Phase phases[] = {
        {"with:", "",
         "| s | s := ValueSequence new.\n"
         "1 to: 10000 do: [:i | s := s with: i].\n"
         "(s size = 10000 and: [(s at: 777) = 777]) ifFalse: [Error signal: 'with: answered the wrong value'].\n"
         "s."},
        {"withAt:put:", "Smalltalk at: #Seq put: ((1 to: 10000) asValueSequence).",
         "| s | s := Seq.\n"
         "1 to: 10000 do: [:i | s := s withAt: i put: 0].\n"
         "(s allSatisfy: [:e | e = 0]) ifFalse: [Error signal: 'withAt:put: answered the wrong value'].\n"
         "s."},
        {"withoutAt:", "Smalltalk at: #Seq put: ((1 to: 10000) asValueSequence).",
         "| s | s := Seq.\n"
         "1 to: 5000 do: [:i | s := s withoutAt: 1].\n"
         "(s size = 5000 and: [s first = 5001]) ifFalse: [Error signal: 'withoutAt: answered the wrong value'].\n"
         "s."},
        {"asValueSequence", "Smalltalk at: #Arr put: (Array with: 1 with: 2 with: 3).",
         "| kept | kept := ValueSequence new.\n"
         "1 to: 10000 do: [:i | kept := kept with: Arr asValueSequence].\n"
         "((kept at: 500) asArray = #(1 2 3)) ifFalse: [Error signal: 'asValueSequence answered the wrong value'].\n"
         "kept."},
        {"String asValueSequence", "Smalltalk at: #Str put: 'a string of some length'.",
         "| kept | kept := ValueSequence new.\n"
         "1 to: 10000 do: [:i | kept := kept with: Str asValueSequence].\n"
         "(((kept at: 500) at: 3) = $s and: [(kept at: 500) size = 23]) ifFalse: [Error signal: 'String asValueSequence answered the wrong value'].\n"
         "kept."},
    };
    for (const Phase& p : phases) {
        Host births;
        const long long born = birthDelta(births, p.setup, p.body);
        Host handles;
        const long long entries = handleDelta(handles, p.setup, p.body);
        WARN("ValueSequence " << p.name << ": births " << born << ", table entries " << entries);
        CHECK(born <= kHandleSlack);
        CHECK(entries <= kHandleSlack);
    }
}

// Final review of 0.20.0 (A I2): the derived results a ValueSequence would
// otherwise inherit from SequenceableCollection and Collection (reversed,
// reverse, with:collect:, withIndexCollect:, sorted, sorted:) are
// ValueSequences built over a new list, with no intermediate
// OrderedCollection or Array, so none of these phases makes a mutable.
TEST_CASE("Values: ValueSequence derived results add no mutable-table entry", "[values][handles]") {
    struct Phase { const char* name; const char* body; };
    const char* setup = "Smalltalk at: #Seq put: #{3. 1. 2}.";
    const Phase phases[] = {
        {"reversed",
         "| kept | kept := ValueSequence new.\n"
         "1 to: 10000 do: [:i | kept := kept with: Seq reversed].\n"
         "(((kept at: 500) class == ValueSequence) and: [(kept at: 500) = #{2. 1. 3}])\n"
         "  ifFalse: [Error signal: 'reversed answered the wrong value'].\n"
         "kept."},
        {"reverse",
         "| kept | kept := ValueSequence new.\n"
         "1 to: 10000 do: [:i | kept := kept with: Seq reverse].\n"
         "(((kept at: 500) class == ValueSequence) and: [(kept at: 500) = #{2. 1. 3}])\n"
         "  ifFalse: [Error signal: 'reverse answered the wrong value'].\n"
         "kept."},
        {"with:collect:",
         "| kept | kept := ValueSequence new.\n"
         "1 to: 10000 do: [:i | kept := kept with: (Seq with: Seq collect: [:a :b | a + b])].\n"
         "(((kept at: 500) class == ValueSequence) and: [(kept at: 500) = #{6. 2. 4}])\n"
         "  ifFalse: [Error signal: 'with:collect: answered the wrong value'].\n"
         "kept."},
        {"withIndexCollect:",
         "| kept | kept := ValueSequence new.\n"
         "1 to: 10000 do: [:i | kept := kept with: (Seq withIndexCollect: [:e :k | e * k])].\n"
         "(((kept at: 500) class == ValueSequence) and: [(kept at: 500) = #{3. 2. 6}])\n"
         "  ifFalse: [Error signal: 'withIndexCollect: answered the wrong value'].\n"
         "kept."},
        {"sorted",
         "| kept | kept := ValueSequence new.\n"
         "1 to: 10000 do: [:i | kept := kept with: Seq sorted].\n"
         "(((kept at: 500) class == ValueSequence) and: [(kept at: 500) = #{1. 2. 3}])\n"
         "  ifFalse: [Error signal: 'sorted answered the wrong value'].\n"
         "kept."},
        {"sorted:",
         "| kept | kept := ValueSequence new.\n"
         "1 to: 10000 do: [:i | kept := kept with: (Seq sorted: [:a :b | a >= b])].\n"
         "(((kept at: 500) class == ValueSequence) and: [(kept at: 500) = #{3. 2. 1}])\n"
         "  ifFalse: [Error signal: 'sorted: answered the wrong value'].\n"
         "kept."},
    };
    for (const Phase& p : phases) {
        Host births;
        const long long born = birthDelta(births, setup, p.body);
        Host handles;
        const long long entries = handleDelta(handles, setup, p.body);
        WARN("ValueSequence " << p.name << ": births " << born << ", table entries " << entries);
        CHECK(born <= kHandleSlack);
        CHECK(entries <= kHandleSlack);
    }
}

// Addendum §4.5, §6.2: every update of a ValueMap or a ValueSet births one
// immutable object over the new ProtoMap (through protoCore's hashed helper),
// and asValueMap of a Dictionary shares its map and count in one immutable
// object, so none of these phases makes a mutable. Each phase keeps its final
// value, and checks what it computed.
TEST_CASE("Values: ValueMap and ValueSet updates add no mutable-table entry", "[values][handles]") {
    struct Phase { const char* name; const char* setup; const char* body; };
    const Phase phases[] = {
        {"ValueMap withAt:put:", "",
         "| m | m := ValueMap new.\n"
         "1 to: 10000 do: [:i | m := m withAt: i put: i].\n"
         "(m size = 10000 and: [(m at: 777) = 777]) ifFalse: [Error signal: 'withAt:put: answered the wrong value'].\n"
         "m."},
        {"ValueMap withoutKey:",
         "| m | m := ValueMap new. 1 to: 10000 do: [:i | m := m withAt: i put: i]. Smalltalk at: #Map put: m.",
         "| m | m := Map.\n"
         "1 to: 5000 do: [:i | m := m withoutKey: i].\n"
         "(m size = 5000 and: [(m includesKey: 5000) not and: [(m at: 5001) = 5001]])\n"
         "  ifFalse: [Error signal: 'withoutKey: answered the wrong value'].\n"
         "m."},
        {"ValueSet with:", "",
         "| s | s := ValueSet new.\n"
         "1 to: 10000 do: [:i | s := s with: i].\n"
         "(s size = 10000 and: [(s includes: 777) and: [(s includes: 10001) not]])\n"
         "  ifFalse: [Error signal: 'with: answered the wrong value'].\n"
         "s."},
        {"ValueSet without:",
         "| s | s := ValueSet new. 1 to: 10000 do: [:i | s := s with: i]. Smalltalk at: #VSet put: s.",
         "| s | s := VSet.\n"
         "1 to: 5000 do: [:i | s := s without: i].\n"
         "(s size = 5000 and: [(s includes: 5000) not and: [s includes: 5001]])\n"
         "  ifFalse: [Error signal: 'without: answered the wrong value'].\n"
         "s."},
        {"Dictionary asValueMap",
         "Smalltalk at: #Dict put: (Dictionary new at: #a put: 1; at: #b put: 2; yourself).",
         "| kept | kept := ValueSequence new.\n"
         "1 to: 10000 do: [:i | kept := kept with: Dict asValueMap].\n"
         "(((kept at: 500) at: #b) = 2 and: [(kept at: 500) size = 2])\n"
         "  ifFalse: [Error signal: 'asValueMap answered the wrong value'].\n"
         "kept."},
    };
    for (const Phase& p : phases) {
        Host births;
        const long long born = birthDelta(births, p.setup, p.body);
        Host handles;
        const long long entries = handleDelta(handles, p.setup, p.body);
        WARN(p.name << ": births " << born << ", table entries " << entries);
        CHECK(born <= kHandleSlack);
        CHECK(entries <= kHandleSlack);
    }
}
