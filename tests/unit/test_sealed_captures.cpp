// Sealed closure environments (explicit state II, addendum §5.2, C1).
//
// A scope whose captured names are never assigned once a closure that reads
// them exists keeps them in frame locals and builds one IMMUTABLE environment
// per activation (SEAL_CAPTURED) instead of today's mutable one
// (MAKE_CAPTURED + DEFINE_CAPTURED). Any assignment a closure could observe
// keeps the mutable environment. The structural cases read the method's own
// code; the semantic ones run it; the [handles] case counts mutable births.

#include "ValuesTestSupport.h"

#include "runtime/Bootstrap.h"
#include "runtime/Disassembler.h"
#include "runtime/Opcodes.h"

using namespace protoSTTest;
using protoST::BytecodeModule;
using protoST::Op;

namespace {

// The opcodes of one module's own code (its nested blocks excluded),
// decoding EXTEND prefixes.
std::vector<Op> opcodesOf(const BytecodeModule& m) {
    std::vector<Op> ops;
    const auto& b = m.bytes();
    for (std::size_t i = 0; i + 1 < b.size(); i += protoST::kInstrSize) {
        const auto op = static_cast<Op>(b[i]);
        if (op != Op::EXTEND) ops.push_back(op);
    }
    return ops;
}

int countOp(const BytecodeModule& m, Op op) {
    int n = 0;
    for (Op o : opcodesOf(m)) n += o == op ? 1 : 0;
    return n;
}

// Whether `op` appears in `m` or in any module nested in it.
bool usesOpDeep(const BytecodeModule& m, Op op) {
    if (countOp(m, op) > 0) return true;
    for (std::size_t i = 0; i < m.numBlocks(); ++i)
        if (usesOpDeep(m.block(i), op)) return true;
    return false;
}

struct Compiled {
    std::unique_ptr<BytecodeModule> top;
    const BytecodeModule& method(const std::string& debugName) const {
        for (std::size_t i = 0; i < top->numBlocks(); ++i)
            if (top->block(i).debugName() == debugName) return top->block(i);
        FAIL("no method module " << debugName);
        return *top;
    }
};

Compiled compileClean(const std::string& src) {
    protoST::Parser P(src.c_str());
    auto mod = P.parseModule();
    REQUIRE(P.errors().empty());
    protoST::Compiler C;
    Compiled c{C.compileModule(*mod)};
    if (C.hasErrors()) FAIL(C.errors().front());
    return c;
}

const char* kClass = "Object subclass: #C.\n";

// The printString of the value of the last statement of `src`.
std::string printed(Host& h, const std::string& src) {
    const proto::ProtoObject* r = h.run(src);
    REQUIRE(r != nullptr);
    REQUIRE(r->isString(h.ctx()));
    return r->asString(h.ctx())->toStdString(h.ctx());
}

} // namespace

TEST_CASE("Sealed captures: a captured argument seals the method's environment",
          "[closures][sealed]") {
    auto c = compileClean(std::string(kClass) +
                          "C >> m: x  ^ #(1 2) detect: [:e | e = x] ifNone: [nil]\n");
    const BytecodeModule& m = c.method("C>>m:");
    CAPTURE(protoST::disassemble(m));
    CHECK(countOp(m, Op::SEAL_CAPTURED) == 1);
    CHECK(countOp(m, Op::MAKE_CAPTURED) == 0);
    CHECK(countOp(m, Op::DEFINE_CAPTURED) == 0);
    // The block still reads x through its environment.
    REQUIRE(m.numBlocks() >= 1);
    CHECK(countOp(m.block(0), Op::PUSH_CAPTURED) == 1);
}

TEST_CASE("Sealed captures: an assignment inside the capturing block keeps the mutable environment",
          "[closures][sealed]") {
    auto c = compileClean(std::string(kClass) +
                          "C >> s: c  | t | t := 0. c do: [:e | t := t + e]. ^ t\n");
    const BytecodeModule& m = c.method("C>>s:");
    CAPTURE(protoST::disassemble(m));
    CHECK(countOp(m, Op::MAKE_CAPTURED) == 1);
    CHECK_FALSE(usesOpDeep(m, Op::SEAL_CAPTURED));
}

TEST_CASE("Sealed captures: an assignment after the capturing block keeps the mutable environment",
          "[closures][sealed]") {
    const std::string src = std::string(kClass) +
                            "C >> after  | t b | t := 1. b := [t]. t := 2. ^ b value\n";
    auto c = compileClean(src);
    const BytecodeModule& m = c.method("C>>after");
    CAPTURE(protoST::disassemble(m));
    CHECK(countOp(m, Op::MAKE_CAPTURED) == 1);
    CHECK_FALSE(usesOpDeep(m, Op::SEAL_CAPTURED));
    Host h;
    CHECK(printed(h, src + "C new after printString.") == "2");
}

TEST_CASE("Sealed captures: an assignment in an inlined loop that also makes the block keeps the mutable environment",
          "[closures][sealed]") {
    const std::string src = std::string(kClass) +
        "C >> loop  | t bs | bs := OrderedCollection new.\n"
        "  1 to: 3 do: [:i | t := i. bs add: [t]].\n"
        "  ^ (bs collect: [:b | b value]) asArray\n";
    auto c = compileClean(src);
    const BytecodeModule& m = c.method("C>>loop");
    CAPTURE(protoST::disassemble(m));
    CHECK(countOp(m, Op::MAKE_CAPTURED) == 1);
    CHECK(countOp(m, Op::SEAL_CAPTURED) == 0);
    Host h;
    CHECK(printed(h, src + "C new loop printString.") == "#(3 3 3)");
}

TEST_CASE("Sealed captures: a name assigned after the first capturing block keeps the whole scope mutable",
          "[closures][sealed]") {
    const std::string src = std::string(kClass) +
                            "C >> shared  | a b x | a := 1. x := [a]. b := 2. ^ [b] value\n";
    auto c = compileClean(src);
    const BytecodeModule& m = c.method("C>>shared");
    CAPTURE(protoST::disassemble(m));
    CHECK(countOp(m, Op::MAKE_CAPTURED) == 1);
    CHECK_FALSE(usesOpDeep(m, Op::SEAL_CAPTURED));
    Host h;
    CHECK(printed(h, src + "C new shared printString.") == "2");
}

// Addendum §5.2 rule 2: temporaries assigned before the first capturing block
// seal too, and every closure of the activation sees their final values.
TEST_CASE("Sealed captures: temporaries assigned before the first capturing block seal",
          "[closures][sealed]") {
    const std::string src = std::string(kClass) +
        "C >> temps  | s blocks | s := 10.\n"
        "  blocks := (1 to: 3) collect: [:i | [s + i]].\n"
        "  ^ (blocks collect: [:b | b value]) asArray\n";
    auto c = compileClean(src);
    const BytecodeModule& m = c.method("C>>temps");
    CAPTURE(protoST::disassemble(m));
    CHECK(countOp(m, Op::SEAL_CAPTURED) == 1);
    CHECK(countOp(m, Op::MAKE_CAPTURED) == 0);
    // The outer block declares i, which the inner block captures: it seals
    // too, with the method's environment as its parent.
    REQUIRE(m.numBlocks() >= 1);
    CHECK(countOp(m.block(0), Op::SEAL_CAPTURED) == 1);
    CHECK(countOp(m.block(0), Op::MAKE_CAPTURED) == 0);
    Host h;
    CHECK(printed(h, src + "C new temps printString.") == "#(11 12 13)");
}

// Pre-flight ruling C10: a conditional whose receiver is not a Boolean sends
// the message for real, with de-optimised copies of its inlined blocks. The
// copies reach the sealed names as frame locals (through their box), and a
// block made inside a copy reads them through the box as well.
TEST_CASE("Sealed captures: a de-optimised conditional reads the sealed names",
          "[closures][sealed]") {
    const std::string src = std::string(kClass) +
        "Object subclass: #Yes.\n"
        "Yes >> ifTrue: a ifFalse: b  ^ a value\n"
        "C >> d: x with: flag  | t | t := x * 2.\n"
        "  ^ flag ifTrue: [#(1 2) collect: [:e | e + x + t]] ifFalse: [#(0)]\n";
    auto c = compileClean(src);
    const BytecodeModule& m = c.method("C>>d:with:");
    CAPTURE(protoST::disassemble(m));
    CHECK(countOp(m, Op::SEAL_CAPTURED) == 1);
    CHECK(countOp(m, Op::MAKE_CAPTURED) == 0);
    Host h;
    CHECK(printed(h, src + "{ C new d: 10 with: true. C new d: 10 with: Yes new } printString.")
          == "#(#(31 32) #(31 32))");
}

// Pre-flight ruling C10: a name assigned inside an inlined block that may be
// de-optimised is not sealable (the rule only ever errs towards today).
TEST_CASE("Sealed captures: an assignment in a de-optimisable inlined block keeps the mutable environment",
          "[closures][sealed]") {
    const std::string src = std::string(kClass) +
        "Object subclass: #Yes.\n"
        "Yes >> ifTrue: a ifFalse: b  ^ a value\n"
        "C >> pick: flag  | t | flag ifTrue: [t := 1] ifFalse: [t := 2]. ^ [t] value\n";
    auto c = compileClean(src);
    const BytecodeModule& m = c.method("C>>pick:");
    CAPTURE(protoST::disassemble(m));
    CHECK(countOp(m, Op::MAKE_CAPTURED) == 1);
    CHECK_FALSE(usesOpDeep(m, Op::SEAL_CAPTURED));
    Host h;
    CHECK(printed(h, src + "{ C new pick: true. C new pick: false. C new pick: Yes new } printString.")
          == "#(1 2 1)");
}

// Addendum §6.2 criterion 5: 10 000 calls of a method whose block captures
// its argument make no mutable once the environment is sealed. The
// collection is built once, before the measurement, and held in a variable,
// so no literal is born per call. The control's block assigns the captured
// temporary, so each call makes one mutable environment.
TEST_CASE("Sealed captures: the sealed environment is immutable and makes no mutable",
          "[closures][sealed][handles]") {
    const char* setup =
        "Object subclass: #C.\n"
        "C >> m: x in: coll  ^ coll detect: [:e | e = x] ifNone: [nil]\n"
        "C >> s: c  | t | t := 0. c do: [:e | t := t + e]. ^ t\n"
        "Smalltalk at: #Coll put: (OrderedCollection new add: 1; add: 2; yourself).\n"
        "Smalltalk at: #Obj put: C new.\n";
    const char* sealed =
        "| o c r | o := Obj. c := Coll. 1 to: 10000 do: [:i | r := o m: (i \\\\ 3) in: c]. r.";
    const char* control =
        "| o c r | o := Obj. c := Coll. 1 to: 10000 do: [:i | r := o s: c]. r.";
    Host births;
    const long long born = birthDelta(births, setup, sealed);
    Host handles;
    const long long entries = handleDelta(handles, setup, sealed);
    Host controlBirths;
    const long long controlBorn = birthDelta(controlBirths, setup, control);
    // The control writes its environments (DEFINE_CAPTURED, STORE_CAPTURED).
    Host controlHandles;
    const long long controlEntries = handleDelta(controlHandles, setup, control);
    WARN("sealed: births " << born << ", table entries " << entries
                           << "; control births " << controlBorn
                           << ", table entries " << controlEntries);
    CHECK(born <= kHandleSlack);
    CHECK(entries <= kHandleSlack);
    CHECK(controlBorn >= 10000);
    CHECK(controlEntries >= 10000);
}

// The sealed environment of a method is an immutable child of Object holding
// the captured names, and the block reads it through its __captured__.
TEST_CASE("Sealed captures: a block made by a sealed scope holds an immutable environment",
          "[closures][sealed]") {
    Host h;
    h.run("Object subclass: #C.\n"
          "C >> k: x  | y | y := x + 1. ^ [x + y]\n"
          "Smalltalk at: #Blk put: (C new k: 4).\n");
    const proto::ProtoObject* blk = h.global("Blk");
    const proto::ProtoObject* env = blk->getOwnAttributeDirect(h.ctx(), h.sym("__captured__"));
    REQUIRE(env != nullptr);
    REQUIRE(env != PROTO_NONE);
    CHECK(env->getOwnAttributeDirect(h.ctx(), h.sym("x")) == h.ctx()->fromLong(4));
    CHECK(env->getOwnAttributeDirect(h.ctx(), h.sym("y")) == h.ctx()->fromLong(5));
    CHECK(env->getFirstParent(h.ctx()) == h.rt.bootstrap().objectProto);
    CHECK(printed(h, "(Blk value) printString.") == "9");
    // An immutable object answers a new version from a write and stays as it
    // was; a mutable one answers itself.
    CHECK(env->setAttribute(h.ctx(), h.sym("x"), h.ctx()->fromLong(0)) != env);
    CHECK(printed(h, "(Blk value) printString.") == "9");
}

// Review fix (Task 12, round 1): the sealed environment's hidden local is a
// slot of the compiler's own, outside the name table, so a program temporary
// spelled `__sealed__` is a different variable: the seal still happens and the
// environment never leaks into the program's variable.
TEST_CASE("Sealed captures: a program temporary named __sealed__ is its own variable",
          "[closures][sealed]") {
    const std::string src = std::string(kClass) +
        "C >> m  | __sealed__ x | __sealed__ := 3. x := 1. ^ { [x] value. __sealed__ }\n"
        "C >> n: a  | __sealed__ | ^ { [a] value. __sealed__ }\n"
        "C >> b  ^ [:a | | __sealed__ | __sealed__ := 4. { [a] value. __sealed__ }] value: 9\n";
    auto c = compileClean(src);
    CHECK(countOp(c.method("C>>m"), Op::SEAL_CAPTURED) == 1);
    Host h;
    CHECK(printed(h, src + "{ C new m. C new n: 7. C new b } printString.")
          == "#(#(1 3) #(7 nil) #(9 4))");
}
