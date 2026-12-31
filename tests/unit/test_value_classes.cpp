// Value classes (explicit-state spec §5.1, addendum A1, A2, A7): the
// valueSubclass: and derivedNames: clauses of a class declaration, the
// records the compiler keeps for a value class, and the naming helpers of
// src/runtime/ValueClass.h.

#include <catch2/catch_all.hpp>

#include <string>
#include <vector>

#include "ValuesTestSupport.h"
#include "frontend/Compiler.h"
#include "frontend/Parser.h"
#include "runtime/Disassembler.h"
#include "runtime/InstanceTemplate.h"
#include "runtime/ValueClass.h"
#include "runtime/Bootstrap.h"
#include "runtime/ClassedErrorSignal.h"

using protoST::ast::NodeKind;

namespace {

const protoST::ast::Node& onlyClassDecl(const protoST::ast::Node& mod) {
    REQUIRE(mod.children.size() == 1);
    REQUIRE(mod.children[0]->kind == NodeKind::ClassDecl);
    return *mod.children[0];
}

std::vector<std::string> fieldsOf(const protoST::ast::Node& cd) {
    return {cd.stringList.begin() + 1, cd.stringList.begin() + 1 + cd.intValue};
}

} // namespace

TEST_CASE("ValueClasses: valueSubclass: and derivedNames: are parsed in layout order",
          "[value_classes]") {
    const std::vector<std::string> fields{"width", "height"};
    const std::vector<std::string> derived{"area"};
    for (const char* src : {
             "Object valueSubclass: #Rect instanceVariableNames: 'width height' derivedNames: 'area'.",
             "Object valueSubclass: #Rect derivedNames: 'area' instanceVariableNames: 'width height'.",
             "Object valueSubclass: #Rect derivedNames: 'area' classVariableNames: 'Count' "
             "instanceVariableNames: 'width height'."}) {
        CAPTURE(src);
        protoST::Parser P(src);
        auto mod = P.parseModule();
        REQUIRE(P.errors().empty());
        const auto& cd = onlyClassDecl(*mod);
        CHECK(cd.isValueDecl);
        CHECK(cd.text == "Rect");
        CHECK(cd.stringList.front() == "Object");
        CHECK(fieldsOf(cd) == fields);
        CHECK(cd.derivedNames == derived);
    }
    // A plain declaration is not a value declaration.
    protoST::Parser P("Object subclass: #Account instanceVariableNames: 'a'.");
    auto mod = P.parseModule();
    REQUIRE(P.errors().empty());
    CHECK_FALSE(onlyClassDecl(*mod).isValueDecl);
}

TEST_CASE("ValueClasses: the registry keeps value-ness across REPL inputs", "[value_classes]") {
    protoST::Parser P1("Object valueSubclass: #VcRegP instanceVariableNames: 'x y' derivedNames: 'd'.");
    auto mod1 = P1.parseModule();
    REQUIRE(P1.errors().empty());
    protoST::Compiler first;
    first.compileModule(*mod1);
    REQUIRE_FALSE(first.hasErrors());

    protoST::Parser P2("VcRegP >> sum  ^ x + y");
    auto mod2 = P2.parseModule();
    REQUIRE(P2.errors().empty());
    protoST::Compiler second;
    second.setKnownClasses(first.classes());
    second.compileModule(*mod2);
    REQUIRE_FALSE(second.hasErrors());
    const auto& info = second.classes().at("VcRegP");
    CHECK(info.isValue);
    CHECK(info.valueFields == std::vector<std::string>{"x", "y"});
    CHECK(info.valueDerived == std::vector<std::string>{"d"});
    // Every field is an instance variable of the class, in layout order.
    CHECK(info.instVarNames == std::vector<std::string>{"x", "y", "d"});
}

TEST_CASE("ValueClasses: the message form with a literal name is a value declaration",
          "[value_classes]") {
    protoST::Parser P("(Smalltalk at: #Object) valueSubclass: #VcMsgP instanceVariableNames: 'a b' "
                      "derivedNames: 'c'.");
    auto mod = P.parseModule();
    REQUIRE(P.errors().empty());
    protoST::Compiler C;
    C.compileModule(*mod);
    REQUIRE_FALSE(C.hasErrors());
    const auto& info = C.classes().at("VcMsgP");
    CHECK(info.isValue);
    CHECK(info.valueFields == std::vector<std::string>{"a", "b"});
    CHECK(info.valueDerived == std::vector<std::string>{"c"});
}

TEST_CASE("ValueClasses: declaration clauses a value class refuses are compile errors",
          "[value_classes]") {
    struct Case { const char* src; const char* text; };
    for (const Case& c : {
             Case{"Object valueSubclass: #P instanceVariableNames: 'x' atomicNames: 'y'.",
                  "the value class P cannot declare atomicNames:: every field of a value is fixed at "
                  "birth (line 1)"},
             Case{"Object valueSubclass: #P constantNames: 'y'.",
                  "the value class P cannot declare constantNames:: every field of a value is fixed "
                  "at birth (line 1)"},
             Case{"Object subclass: #Account instanceVariableNames: 'a' derivedNames: 'b'.",
                  "derivedNames: is a clause of valueSubclass: only; Account is declared with "
                  "subclass: (line 1)"}}) {
        CAPTURE(c.src);
        protoST::Parser P(c.src);
        auto mod = P.parseModule();
        REQUIRE(P.errors().empty());
        protoST::Compiler C;
        C.compileModule(*mod);
        REQUIRE(C.hasErrors());
        CHECK(C.errors().front() == c.text);
    }
}

TEST_CASE("ValueClasses: generated selector names", "[value_classes]") {
    CHECK(protoST::valueConstructorSelector({"x", "y"}) == "x:y:");
    CHECK(protoST::valueConstructorSelector({"origin"}) == "origin:");
    CHECK(protoST::valueConstructorSelector({}) == "new");
    CHECK(protoST::withSelectorFor("x") == "withX:");
    CHECK(protoST::withSelectorFor("lowBound") == "withLowBound:");
    CHECK(protoST::withSelectorFor("_oid") == "with_oid:");
}

TEST_CASE("ValueClasses: the records give the layout and the constructor, root first",
          "[value_classes]") {
    protoSTTest::Host h;
    h.run("Object valueSubclass: #Pt instanceVariableNames: 'x y' derivedNames: 'r'.\n"
          "Pt valueSubclass: #Pt3 instanceVariableNames: 'z' derivedNames: 'q'.\n"
          "Object valueSubclass: #Unit.\n"
          "Object subclass: #Plain instanceVariableNames: 'a'.\n");
    auto* ctx = h.ctx();
    const proto::ProtoObject* pt3 = h.global("Pt3");
    CHECK(protoST::isValueClass(h.rt, ctx, pt3));
    CHECK_FALSE(protoST::isValueClass(h.rt, ctx, h.global("Plain")));
    CHECK(protoST::valueFieldsOf(h.rt, ctx, pt3) == std::vector<std::string>{"x", "y", "z"});
    CHECK(protoST::valueLayoutOf(h.rt, ctx, pt3) == std::vector<std::string>{"x", "y", "r", "z", "q"});
    auto constructorOf = [&](const char* cls) {
        const proto::ProtoObject* v = h.global(cls)->getOwnAttributeDirect(ctx, h.sym("__value_constructor__"));
        REQUIRE(v);
        REQUIRE(v->asString(ctx));
        return v->asString(ctx)->toStdString(ctx);
    };
    CHECK(constructorOf("Pt") == "x:y:");
    CHECK(constructorOf("Pt3") == "x:y:z:");
    CHECK(constructorOf("Unit") == "new");
    // __instvar_names__ holds every own field, non-derived first.
    const proto::ProtoObject* names = pt3->getOwnAttributeDirect(ctx, h.sym("__instvar_names__"));
    REQUIRE(names);
    CHECK(names->asString(ctx)->toStdString(ctx) == "z q");
}

namespace {
// The cells one construction through constructValue allocates, once the
// class's caches and template are built.
long long birthCells(protoSTTest::Host& h, const proto::ProtoObject* cls, int argc) {
    proto::ProtoContext* c = h.ctx();
    std::vector<const proto::ProtoObject*> args;
    for (int i = 0; i < argc; ++i) args.push_back(c->fromLong(i + 1));
    REQUIRE(protoST::constructValue(h.rt, c, cls, args.data(), argc) != nullptr);   // warm
    const proto::proto_ulong before = c->allocatedCellsCount;
    const proto::ProtoObject* v = protoST::constructValue(h.rt, c, cls, args.data(), argc);
    const proto::proto_ulong after = c->allocatedCellsCount;
    REQUIRE(v != nullptr);
    return static_cast<long long>(after - before);
}
} // namespace

TEST_CASE("ValueClasses: a value is an immutable object sharing the template shape",
          "[value_classes][cells]") {
    protoSTTest::Host h;
    h.run("Object valueSubclass: #Pt instanceVariableNames: 'x y'.\n"
          "Object valueSubclass: #P6 instanceVariableNames: 'a b c d e f'.");
    proto::ProtoContext* ctx = h.ctx();
    const proto::ProtoObject* pt = h.global("Pt");
    const proto::ProtoObject* v1 = h.run("Pt x: 1 y: 2");
    protoST::TransientPin pin1(ctx, v1);
    const proto::ProtoObject* v2 = h.run("Pt x: 3 y: 4");
    protoST::TransientPin pin2(ctx, v2);
    REQUIRE(v1 != v2);
    // Immutable: a write answers another object and leaves the value as it was.
    const proto::ProtoString* xKey = h.sym("_iv_x");
    const proto::ProtoObject* written = v1->setAttribute(ctx, xKey, ctx->fromLong(9));
    protoST::TransientPin pinW(ctx, written);
    CHECK(written != v1);
    CHECK(v1->getOwnAttributeDirect(ctx, xKey) == ctx->fromLong(1));
    // Both are born from the class's template: they share its parent, the
    // class. (A birth that shares the template's shape costs one or two cells,
    // shown below; one that extended a shape would cost more.)
    CHECK(v1->getFirstParent(ctx) == pt);
    CHECK(v2->getFirstParent(ctx) == pt);
    CHECK(protoST::valueTemplate(h.rt, ctx, pt)->getFirstParent(ctx) == pt);
    CHECK(v2->getOwnAttributeDirect(ctx, h.sym("_iv_y")) == ctx->fromLong(4));
    WARN("cells per birth: 2 fields " << birthCells(h, pt, 2) << ", 6 fields "
                                      << birthCells(h, h.global("P6"), 6));
}

namespace {
// The method module `debugName` of the module compiled from `src`, among the
// sub-modules of its top level.
const protoST::BytecodeModule& methodModule(const protoST::BytecodeModule& top,
                                            const std::string& debugName) {
    for (std::size_t i = 0; i < top.numBlocks(); ++i)
        if (top.block(i).debugName() == debugName) return top.block(i);
    FAIL("no method module " << debugName);
    return top;
}

std::unique_ptr<protoST::BytecodeModule> compileClean(const char* src) {
    protoST::Parser P(src);
    auto mod = P.parseModule();
    REQUIRE(P.errors().empty());
    protoST::Compiler C;
    auto bc = C.compileModule(*mod);
    if (C.hasErrors()) FAIL(C.errors().front());
    return bc;
}

// The code lines of one module's listing (the lines after "  code:" up to
// the first blank line).
std::vector<std::string> codeLines(const std::string& listing) {
    std::vector<std::string> out;
    std::size_t at = listing.find("  code:\n");
    REQUIRE(at != std::string::npos);
    at += 8;
    while (at < listing.size()) {
        const std::size_t end = listing.find('\n', at);
        const std::string line = listing.substr(at, end == std::string::npos ? std::string::npos : end - at);
        if (line.empty()) break;
        out.push_back(line);
        if (end == std::string::npos) break;
        at = end + 1;
    }
    return out;
}

bool hasOp(const std::vector<std::string>& lines, const std::string& op) {
    for (const std::string& l : lines)
        if (l.find(" " + op + " ") != std::string::npos
            || (l.size() >= op.size() && l.compare(l.size() - op.size(), op.size(), op) == 0))
            return true;
    return false;
}
} // namespace

// Explicit-state spec §5.3, addendum A6, plan decision D-b: the initialize of
// a value class is compiled before birth. Its fields are temporaries (the
// arguments after self, in layout order), so reads and assignments are
// PUSH_LOCAL / STORE_LOCAL; nothing reads self, and the one epilogue answers
// the fields with RETURN_FIELDS.
TEST_CASE("ValueClasses: pre-birth initialize compiles fields as temporaries and ends with RETURN_FIELDS",
          "[value_classes]") {
    auto bc = compileClean("Object valueSubclass: #Rect instanceVariableNames: 'width height' "
                           "derivedNames: 'area'.\n"
                           "Rect >> initialize\n"
                           "  area := width * height\n");
    const protoST::BytecodeModule& init = methodModule(*bc, "Rect>>initialize");
    CHECK(init.isPrebirth());
    CHECK(init.argCount() == 4);   // self, width, height, area
    const std::string listing = protoST::disassemble(init);
    CAPTURE(listing);
    const std::vector<std::string> code = codeLines(listing);
    REQUIRE_FALSE(code.empty());
    CHECK(hasOp(code, "PUSH_LOCAL"));
    CHECK(hasOp(code, "STORE_LOCAL"));
    for (const char* op : {"PUSH_INSTVAR", "STORE_INSTVAR", "PUSH_OWN_INSTVAR", "PUSH_SELF",
                           "MAKE_ARRAY", "RETURN", "RETURN_TOP"})
        CHECK_FALSE(hasOp(code, op));
    // Each of the three fields is read from its slot by the epilogue, in
    // layout order, then answered.
    REQUIRE(code.size() >= 4);
    const std::size_t n = code.size();
    CHECK(code[n - 4].find("PUSH_LOCAL         1") != std::string::npos);
    CHECK(code[n - 3].find("PUSH_LOCAL         2") != std::string::npos);
    CHECK(code[n - 2].find("PUSH_LOCAL         3") != std::string::npos);
    CHECK(code[n - 1].find("RETURN_FIELDS      3") != std::string::npos);
    // The epilogue's pc is the first of those reads (the listing numbers
    // words).
    CHECK(init.prebirthEpilogue() == std::stoul(code[n - 4]) * protoST::kInstrSize);
}

// Pre-flight ruling C6: a field that a real block captures lives in the
// captured dictionary, and the epilogue reads it there (PUSH_CAPTURED), never
// from its stale argument slot; a field no block captures is read from its
// slot.
TEST_CASE("ValueClasses: the pre-birth epilogue reads a captured field through its binding",
          "[value_classes]") {
    auto bc = compileClean("Object valueSubclass: #Span instanceVariableNames: 'low high'.\n"
                           "Span >> initialize\n"
                           "  #(1 2) do: [:e | low := e]\n");
    const protoST::BytecodeModule& init = methodModule(*bc, "Span>>initialize");
    CHECK(init.isPrebirth());
    const std::string listing = protoST::disassemble(init);
    CAPTURE(listing);
    const std::vector<std::string> code = codeLines(listing);
    REQUIRE(code.size() >= 3);
    const std::size_t n = code.size();
    CHECK(code[n - 3].find("PUSH_CAPTURED") != std::string::npos);
    CHECK(code[n - 3].find("; low") != std::string::npos);
    CHECK(code[n - 2].find("PUSH_LOCAL         2") != std::string::npos);
    CHECK(code[n - 1].find("RETURN_FIELDS      2") != std::string::npos);
}

// Every other method of a value class, and the initialize of a mutable class,
// compiles as before.
TEST_CASE("ValueClasses: only the instance-side initialize of a value class is pre-birth",
          "[value_classes]") {
    auto bc = compileClean("Object valueSubclass: #Pt instanceVariableNames: 'x y'.\n"
                           "Object subclass: #Acc instanceVariableNames: 'n'.\n"
                           "Pt >> sum\n  ^ x + y\n\n"
                           "Pt class >> initialize\n  ^ 1\n\n"
                           "Acc >> initialize\n  n := 0\n");
    CHECK_FALSE(methodModule(*bc, "Pt>>sum").isPrebirth());
    CHECK_FALSE(methodModule(*bc, "Pt>>initialize").isPrebirth());   // the class-side one
    CHECK_FALSE(methodModule(*bc, "Acc>>initialize").isPrebirth());
}

// Explicit-state II, Task 5 (review fix 1): an initialize installed before
// its class was redeclared with other fields (a later REPL input or module)
// was compiled for the old fields. The construction refuses to run it, with
// the pinned text, instead of running it on the wrong fields.
TEST_CASE("ValueClasses: an initialize compiled for the old fields is refused at construction",
          "[value_classes]") {
    protoSTTest::Host h;
    h.run("Object valueSubclass: #VcStalePt instanceVariableNames: 'x y'.\n"
          "VcStalePt >> initialize\n  x := x + 1\n");
    const proto::ProtoObject* before = h.run("(VcStalePt x: 1 y: 2) x");
    CHECK(before == h.ctx()->fromLong(2));
    h.run("Object valueSubclass: #VcStalePt instanceVariableNames: 'x y z'.");
    const proto::ProtoObject* text =
        h.run("[VcStalePt x: 1 y: 2 z: 3] on: Error do: [:e | e messageText]");
    REQUIRE(text != nullptr);
    REQUIRE(text->asString(h.ctx()) != nullptr);
    CHECK(text->asString(h.ctx())->toStdString(h.ctx())
          == "the initialize of the value class VcStalePt was compiled for other fields than it "
             "has now; define it again");
    // Defining it again for the new fields makes the class constructible.
    h.run("VcStalePt >> initialize\n  z := x + y\n");
    CHECK(h.run("(VcStalePt x: 1 y: 2 z: 0) z") == h.ctx()->fromLong(3));
}

TEST_CASE("ValueClasses: the value-class mark key is the runtime's bootstrap symbol",
          "[value_classes]") {
    // The basicNew / newChild refusal and every value birth read the mark
    // through Bootstrap::sym.valueClass (Task 18: interning the name on each
    // call cost about 480 cycles per basicNew). The symbol is per ProtoSpace,
    // so two runtimes in one process each use their own, and the refusal and
    // the plain allocator behave the same in both.
    for (int round = 0; round < 2; ++round) {
        CAPTURE(round);
        protoSTTest::Host h;
        auto* ctx = h.ctx();
        CHECK(h.rt.bootstrap().sym.valueClass == h.sym("__value_class__"));
        h.run("Object valueSubclass: #Pt instanceVariableNames: 'x y'.\n"
              "Object subclass: #Plain instanceVariableNames: 'a'.\n");
        CHECK(protoST::isValueClass(h.rt, ctx, h.global("Pt")));
        CHECK_FALSE(protoST::isValueClass(h.rt, ctx, h.global("Plain")));
        CHECK(h.run("[Pt basicNew. false] on: Error do: [:e | e messageText = "
                    "'Pt is a value class: make one with x:y:']") == PROTO_TRUE);
        CHECK(h.run("[Pt newChild. false] on: Error do: [:e | true]") == PROTO_TRUE);
        CHECK(h.run("Plain basicNew class == Plain") == PROTO_TRUE);
        CHECK(h.run("(Pt x: 1 y: 2) y = 2") == PROTO_TRUE);
    }
}

TEST_CASE("ValueClasses: a value class never holds the template basicNew clones",
          "[value_classes]") {
    // 0.20.1, maintainer decision 1b: the generic basicNew runs no
    // value-class test. newInstance clones the class's cached instance
    // template; a value class never gets one, so every allocation of it takes
    // the cold path, which refuses it. Its births use a template cached
    // apart (valueTemplate).
    protoSTTest::Host h;
    auto* ctx = h.ctx();
    h.run("Object subclass: #Base.\n"
          "Base class >> make\n  ^ super basicNew\n"
          "Base valueSubclass: #Pt instanceVariableNames: 'x y'.\n"
          "Object subclass: #Plain instanceVariableNames: 'a'.\n");
    const auto& sym = h.rt.bootstrap().sym;
    const proto::ProtoObject* pt = h.global("Pt");
    const proto::ProtoObject* plain = h.global("Plain");
    auto owns = [&](const proto::ProtoObject* o, const proto::ProtoString* k) {
        const proto::ProtoObject* v = o->getOwnAttributeDirect(ctx, k);
        return v && v != PROTO_NONE;
    };
    for (int round = 0; round < 3; ++round) {
        CAPTURE(round);
        CHECK(h.run("(Pt x: 1 y: 2) y = 2") == PROTO_TRUE);
        CHECK(h.run("[Pt make. false] on: Error do: [:e | e messageText = "
                    "'Pt is a value class: make one with x:y:']") == PROTO_TRUE);
        CHECK(h.run("Plain basicNew class == Plain") == PROTO_TRUE);
        CHECK_FALSE(owns(pt, sym.instanceTemplate));
        CHECK(owns(pt, sym.valueTemplate));
        CHECK(owns(plain, sym.instanceTemplate));
        CHECK_FALSE(owns(plain, sym.valueTemplate));
    }
    // The template accessor itself refuses the value class.
    bool refused = false;
    try {
        protoST::instanceTemplate(h.rt, ctx, pt);
    } catch (const protoST::ClassedErrorSignal&) {
        refused = true;
    }
    CHECK(refused);
}

// Final review of 0.20.0 (ledger 60): a pre-birth initialize is compiled for
// one value class's fields; installed as the initialize of another value
// class, even one with the same fields, it is refused, as it is on a class
// that is not a value class.
TEST_CASE("ValueClasses: a pre-birth initialize is refused on another value class with the same fields",
          "[values]") {
    protoSTTest::Host h;
    h.run("Object valueSubclass: #VA instanceVariableNames: 'x'.\n"
          "Object valueSubclass: #VB instanceVariableNames: 'x'.\n"
          "VA >> initialize  x := x + 1\n"
          "nil.");
    const proto::ProtoObject* a = h.global("VA");
    const proto::ProtoObject* b = h.global("VB");
    const proto::ProtoObject* init = a->getOwnAttributeDirect(h.ctx(), h.sym("__prebirth_initializer__"));
    REQUIRE(init != nullptr);
    REQUIRE(init != PROTO_NONE);
    CHECK(protoST::isPrebirthInitializerInstall(h.rt, h.ctx(), a, "initialize", init));
    CHECK_THROWS_WITH(protoST::isPrebirthInitializerInstall(h.rt, h.ctx(), b, "initialize", init),
                      Catch::Matchers::ContainsSubstring(
                          "the pre-birth initialize compiled for VA cannot be installed as VB>>initialize"));
}
