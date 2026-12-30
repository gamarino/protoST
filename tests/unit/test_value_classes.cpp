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
#include "runtime/InstanceTemplate.h"
#include "runtime/ValueClass.h"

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
    CHECK(protoST::instanceTemplate(h.rt, ctx, pt)->getFirstParent(ctx) == pt);
    CHECK(v2->getOwnAttributeDirect(ctx, h.sym("_iv_y")) == ctx->fromLong(4));
    WARN("cells per birth: 2 fields " << birthCells(h, pt, 2) << ", 6 fields "
                                      << birthCells(h, h.global("P6"), 6));
}
