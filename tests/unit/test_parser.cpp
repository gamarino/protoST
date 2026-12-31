#include <catch2/catch_all.hpp>
#include <fstream>
#include <sstream>
#include "frontend/Parser.h"

using protoST::Parser;
using protoST::ast::NodeKind;

static std::string readFile(const std::string& path) {
    std::ifstream f(path);
    std::stringstream ss; ss << f.rdbuf();
    return ss.str();
}

TEST_CASE("Parser scaffold builds empty module from empty source", "[parser]") {
    Parser P("");
    auto mod = P.parseModule();
    REQUIRE(mod != nullptr);
    REQUIRE(mod->kind == NodeKind::Module);
    REQUIRE(mod->children.empty());
    REQUIRE(P.errors().empty());
}

TEST_CASE("Parser reports unexpected token", "[parser]") {
    Parser P("@@@");          // '@' is binop but not legal at top level
    auto mod = P.parseModule();
    REQUIRE(!P.errors().empty());
}

TEST_CASE("Parser: literal integers", "[parser]") {
    Parser P("42.");
    auto mod = P.parseModule();
    REQUIRE(P.errors().empty());
    REQUIRE(mod->children.size() == 1);
    auto& expr = mod->children[0];
    REQUIRE(expr->kind == NodeKind::IntegerLit);
    REQUIRE(expr->intValue == 42);
}

TEST_CASE("Parser: identifiers and self/super/nil/true/false", "[parser]") {
    auto parseOne = [](const char* src) {
        Parser P(src);
        auto m = P.parseModule();
        REQUIRE(P.errors().empty());
        REQUIRE(m->children.size() == 1);
        return std::move(m->children[0]);
    };
    REQUIRE(parseOne("foo.")->kind == NodeKind::Identifier);
    REQUIRE(parseOne("self.")->kind == NodeKind::Self);
    REQUIRE(parseOne("super.")->kind == NodeKind::Super);
    REQUIRE(parseOne("nil.")->kind == NodeKind::NilLit);
    REQUIRE(parseOne("true.")->kind == NodeKind::TrueLit);
    REQUIRE(parseOne("false.")->kind == NodeKind::FalseLit);
}

TEST_CASE("Parser: parenthesised expression preserves inner kind", "[parser]") {
    Parser P("(42).");
    auto m = P.parseModule();
    REQUIRE(P.errors().empty());
    REQUIRE(m->children[0]->kind == NodeKind::IntegerLit);
}

TEST_CASE("Parser: unary chain", "[parser]") {
    Parser P("foo printNl size.");
    auto m = P.parseModule(); REQUIRE(P.errors().empty());
    auto& outer = m->children[0];                 // UnarySend size
    REQUIRE(outer->kind == NodeKind::UnarySend);
    REQUIRE(outer->text == "size");
    auto& inner = outer->children[0];             // UnarySend printNl
    REQUIRE(inner->kind == NodeKind::UnarySend);
    REQUIRE(inner->text == "printNl");
    REQUIRE(inner->children[0]->kind == NodeKind::Identifier);
    REQUIRE(inner->children[0]->text == "foo");
}

TEST_CASE("Parser: binary message left-assoc", "[parser]") {
    Parser P("1 + 2 + 3.");
    auto m = P.parseModule(); REQUIRE(P.errors().empty());
    auto& top = m->children[0];                   // (1+2)+3
    REQUIRE(top->kind == NodeKind::BinarySend);
    REQUIRE(top->text == "+");
    REQUIRE(top->children[1]->kind == NodeKind::IntegerLit);
    REQUIRE(top->children[1]->intValue == 3);
    auto& left = top->children[0];
    REQUIRE(left->kind == NodeKind::BinarySend);
    REQUIRE(left->children[0]->intValue == 1);
    REQUIRE(left->children[1]->intValue == 2);
}

TEST_CASE("Parser: keyword send aggregates parts", "[parser]") {
    Parser P("dict at: 1 put: 'one'.");
    auto m = P.parseModule(); REQUIRE(P.errors().empty());
    auto& kw = m->children[0];
    REQUIRE(kw->kind == NodeKind::KeywordSend);
    REQUIRE(kw->text == "at:put:");
    REQUIRE(kw->children.size() == 3);            // receiver + 2 args
    REQUIRE(kw->children[0]->kind == NodeKind::Identifier);
    REQUIRE(kw->children[1]->intValue == 1);
    REQUIRE(kw->children[2]->kind == NodeKind::StringLit);
}

TEST_CASE("Parser: precedence unary > binary > keyword", "[parser]") {
    Parser P("x at: y size + 1 put: z.");
    auto m = P.parseModule(); REQUIRE(P.errors().empty());
    auto& kw = m->children[0];
    REQUIRE(kw->kind == NodeKind::KeywordSend);
    REQUIRE(kw->text == "at:put:");
    auto& arg1 = kw->children[1];                 // y size + 1
    REQUIRE(arg1->kind == NodeKind::BinarySend);
    REQUIRE(arg1->text == "+");
    REQUIRE(arg1->children[0]->kind == NodeKind::UnarySend); // y size
}

TEST_CASE("Parser: cascade collects messages on same receiver", "[parser]") {
    Parser P("Transcript show: 'a'; show: 'b'; cr.");
    auto m = P.parseModule(); REQUIRE(P.errors().empty());
    auto& casc = m->children[0];
    REQUIRE(casc->kind == NodeKind::Cascade);
    REQUIRE(casc->children.size() == 4); // receiver + 3 partial sends
    REQUIRE(casc->children[0]->kind == NodeKind::Identifier);
    REQUIRE(casc->children[1]->kind == NodeKind::KeywordSend);
    REQUIRE(casc->children[2]->kind == NodeKind::KeywordSend);
    REQUIRE(casc->children[3]->kind == NodeKind::UnarySend);
    // partial sends have NO receiver in children[0]
    REQUIRE(casc->children[1]->children.size() == 1); // one keyword arg, no receiver
    REQUIRE(casc->children[3]->children.empty());
}

TEST_CASE("Parser: block with arguments and locals", "[parser]") {
    Parser P("[ :a :b | | x | a + b ].");
    auto m = P.parseModule(); REQUIRE(P.errors().empty());
    auto& blk = m->children[0];
    REQUIRE(blk->kind == NodeKind::Block);
    REQUIRE(blk->intValue == 2);                 // arg count
    REQUIRE(blk->stringList == std::vector<std::string>{"a","b","x"});
    REQUIRE(blk->children.size() == 1);
    REQUIRE(blk->children[0]->kind == NodeKind::BinarySend);
}

TEST_CASE("Parser: empty block", "[parser]") {
    Parser P("[].");
    auto m = P.parseModule(); REQUIRE(P.errors().empty());
    auto& blk = m->children[0];
    REQUIRE(blk->kind == NodeKind::Block);
    REQUIRE(blk->intValue == 0);
    REQUIRE(blk->children.empty());
}

TEST_CASE("Parser: assignment", "[parser]") {
    Parser P("x := 1 + 2.");
    auto m = P.parseModule(); REQUIRE(P.errors().empty());
    auto& a = m->children[0];
    REQUIRE(a->kind == NodeKind::Assignment);
    REQUIRE(a->text == "x");
    REQUIRE(a->children[0]->kind == NodeKind::BinarySend);
}

TEST_CASE("Parser: dynamic array literal { a. b. c }", "[parser]") {
    Parser P("{ 1. 2. 3 }.");
    auto m = P.parseModule(); REQUIRE(P.errors().empty());
    auto& arr = m->children[0];
    REQUIRE(arr->kind == NodeKind::DynArrayLit);
    REQUIRE(arr->children.size() == 3);
}

TEST_CASE("Parser: frozen array literal #(1 2 'a')", "[parser]") {
    Parser P("#(1 2 'a').");
    auto m = P.parseModule(); REQUIRE(P.errors().empty());
    auto& arr = m->children[0];
    REQUIRE(arr->kind == NodeKind::ArrayLit);
    REQUIRE(arr->children.size() == 3);
    REQUIRE(arr->children[0]->kind == NodeKind::IntegerLit);
    REQUIRE(arr->children[2]->kind == NodeKind::StringLit);
}

// Explicit state II (addendum §5.6, D78): `#{ e1. e2 }` is parsed as a brace
// whose node is a ValueSeqLit; it nests and holds any expression.
TEST_CASE("parser reads #{ a. b } as a ValueSeqLit with two children", "[parser]") {
    Parser P("#{ a. b }.");
    auto m = P.parseModule(); REQUIRE(P.errors().empty());
    auto& v = m->children[0];
    REQUIRE(v->kind == NodeKind::ValueSeqLit);
    REQUIRE(v->children.size() == 2);
    REQUIRE(v->children[0]->kind == NodeKind::Identifier);
    REQUIRE(v->children[1]->kind == NodeKind::Identifier);
}

TEST_CASE("parser reads nested and mixed #{ ... } literals", "[parser]") {
    Parser P("#{ #{ 1 }. #(1 2). { 3 }. 'k' -> 4. #{ } }.");
    auto m = P.parseModule(); REQUIRE(P.errors().empty());
    auto& v = m->children[0];
    REQUIRE(v->kind == NodeKind::ValueSeqLit);
    REQUIRE(v->children.size() == 5);
    REQUIRE(v->children[0]->kind == NodeKind::ValueSeqLit);
    REQUIRE(v->children[0]->children.size() == 1);
    REQUIRE(v->children[1]->kind == NodeKind::ArrayLit);
    REQUIRE(v->children[2]->kind == NodeKind::DynArrayLit);
    REQUIRE(v->children[3]->kind == NodeKind::BinarySend);
    REQUIRE(v->children[4]->kind == NodeKind::ValueSeqLit);
    REQUIRE(v->children[4]->children.empty());
}

TEST_CASE("parser refuses #{ inside a literal array and an unclosed #{", "[parser]") {
    Parser P1("#(1 #{ 2 }).");
    P1.parseModule();
    REQUIRE(!P1.errors().empty());
    Parser P2("#{ 1. 2");
    P2.parseModule();
    REQUIRE(!P2.errors().empty());
    REQUIRE(P2.errors()[0].message == "expected '}' to close value-sequence literal");
    REQUIRE(P2.errors()[0].line == 1);
    REQUIRE(P2.errors()[0].column == 8);   // the end of the source
}

TEST_CASE("Parser: unary method", "[parser]") {
    Parser P("Counter >> increment value := value + 1.");
    auto m = P.parseModule(); REQUIRE(P.errors().empty());
    REQUIRE(m->children.size() == 1);
    auto& md = m->children[0];
    REQUIRE(md->kind == NodeKind::MethodDecl);
    REQUIRE(md->text == "Counter");
    REQUIRE(md->boolFlag == false);
    REQUIRE(md->stringList[0] == "increment");
    REQUIRE(md->intValue == 0);
    REQUIRE(md->children.size() == 1);          // one statement
    REQUIRE(md->children[0]->kind == NodeKind::Assignment);
}

TEST_CASE("Parser: keyword method on class side", "[parser]") {
    Parser P("Counter class >> startingAt: n | c | c := self new. c setValue: n. ^ c.");
    auto m = P.parseModule(); REQUIRE(P.errors().empty());
    auto& md = m->children[0];
    REQUIRE(md->kind == NodeKind::MethodDecl);
    REQUIRE(md->text == "Counter");
    REQUIRE(md->boolFlag == true);              // class side
    REQUIRE(md->stringList[0] == "startingAt:");
    REQUIRE(md->stringList.at(1) == "n");       // arg
    REQUIRE(md->stringList.at(2) == "c");       // local
    REQUIRE(md->intValue == 1);                 // 1 argument
    REQUIRE(md->children.size() == 3);
    REQUIRE(md->children[2]->kind == NodeKind::Return);
}

TEST_CASE("Parser: binary method", "[parser]") {
    Parser P("Number >> + other ^ self primAdd: other.");
    auto m = P.parseModule(); REQUIRE(P.errors().empty());
    auto& md = m->children[0];
    REQUIRE(md->kind == NodeKind::MethodDecl);
    REQUIRE(md->stringList[0] == "+");
    REQUIRE(md->stringList.at(1) == "other");
    REQUIRE(md->intValue == 1);
}

TEST_CASE("Parser: class declaration minimal", "[parser]") {
    Parser P("Object subclass: #Counter.");
    auto m = P.parseModule(); REQUIRE(P.errors().empty());
    auto& cd = m->children[0];
    REQUIRE(cd->kind == NodeKind::ClassDecl);
    REQUIRE(cd->text == "Counter");
    REQUIRE(cd->stringList[0] == "Object");
    // no instance vars by default
}

TEST_CASE("Parser: class declaration with inst vars", "[parser]") {
    Parser P("Object subclass: #Counter instanceVariableNames: 'value step'.");
    auto m = P.parseModule(); REQUIRE(P.errors().empty());
    auto& cd = m->children[0];
    REQUIRE(cd->stringList.size() == 3);
    REQUIRE(cd->stringList[0] == "Object");
    REQUIRE(cd->stringList[1] == "value");
    REQUIRE(cd->stringList[2] == "step");
}

TEST_CASE("Parser: call-form send (positional only)", "[parser][call-form]") {
    Parser P("obj foo(1, 2).");
    auto m = P.parseModule();
    REQUIRE(P.errors().empty());
    auto& n = m->children[0];
    REQUIRE(n->kind == NodeKind::CallSend);
    REQUIRE(n->text == "foo");
    REQUIRE(n->intValue  == 2);   // nPos
    REQUIRE(n->intValue2 == 0);   // nNamed
    REQUIRE(n->boolFlag  == false);  // explicit receiver
    REQUIRE(n->children.size() == 3);  // receiver + 2 args
    REQUIRE(n->children[0]->kind == NodeKind::Identifier);
    REQUIRE(n->children[0]->text == "obj");
}

TEST_CASE("Parser: call-form send (positional + named, sorted)",
          "[parser][call-form]") {
    // Named keys are stored alphabetically regardless of source order.
    Parser P("obj foo(1, beta = 2, alpha = 3).");
    auto m = P.parseModule();
    REQUIRE(P.errors().empty());
    auto& n = m->children[0];
    REQUIRE(n->kind == NodeKind::CallSend);
    REQUIRE(n->intValue  == 1);   // nPos
    REQUIRE(n->intValue2 == 2);   // nNamed
    REQUIRE(n->stringList.size() == 2);
    REQUIRE(n->stringList[0] == "alpha");
    REQUIRE(n->stringList[1] == "beta");
    // children[0]=recv, [1]=pos, [2]=alpha value (3), [3]=beta value (2).
    REQUIRE(n->children.size() == 4);
    REQUIRE(n->children[2]->intValue == 3);
    REQUIRE(n->children[3]->intValue == 2);
}

TEST_CASE("Parser: bare call-form is implicit-self send",
          "[parser][call-form]") {
    // At primary position, `foo(1)` desugars to a CallSend on `self`.
    // We exercise it inside a method body where `self` resolves cleanly.
    Parser P("C >> bar  foo(1).");
    auto m = P.parseModule();
    REQUIRE(P.errors().empty());
    auto& md = m->children[0];
    REQUIRE(md->kind == NodeKind::MethodDecl);
    REQUIRE(md->children.size() == 1);
    auto& body = md->children[0];
    REQUIRE(body->kind == NodeKind::CallSend);
    REQUIRE(body->text == "foo");
    REQUIRE(body->boolFlag == true);   // implicit receiver
    REQUIRE(body->children[0]->kind == NodeKind::Self);
}

TEST_CASE("Parser: call-form method declaration", "[parser][call-form]") {
    Parser P("Counter >> incr(by, factor = 1, label = 'x')  ^ self.");
    auto m = P.parseModule();
    REQUIRE(P.errors().empty());
    auto& md = m->children[0];
    REQUIRE(md->kind == NodeKind::CallMethodDecl);
    REQUIRE(md->text == "Counter");
    REQUIRE(md->intValue  == 1);   // nPos
    REQUIRE(md->intValue2 == 2);   // nNamed
    REQUIRE(md->stringList.size() == 4);
    REQUIRE(md->stringList[0] == "incr");
    REQUIRE(md->stringList[1] == "by");
    REQUIRE(md->stringList[2] == "factor");   // sorted: factor < label
    REQUIRE(md->stringList[3] == "label");
    // children[0..1] = defaults (sorted: factor=1, label='x'), then body.
    REQUIRE(md->children.size() >= 3);
    REQUIRE(md->children[0]->kind == NodeKind::IntegerLit);   // factor=1
    REQUIRE(md->children[0]->intValue == 1);
    REQUIRE(md->children[1]->kind == NodeKind::StringLit);    // label='x'
}

TEST_CASE("Parser: call-form rejects positional after named",
          "[parser][call-form]") {
    Parser P("obj foo(a = 1, 2).");
    P.parseModule();
    REQUIRE(!P.errors().empty());
}

TEST_CASE("Parser: call-form rejects duplicate named key",
          "[parser][call-form]") {
    Parser P("obj foo(a = 1, a = 2).");
    P.parseModule();
    REQUIRE(!P.errors().empty());
}

TEST_CASE("Parser: counter.st fixture parses cleanly", "[parser][fixture]") {
    auto src = readFile(std::string(PROTOST_FIXTURES_DIR) + "/counter.st");
    REQUIRE(!src.empty());
    Parser P(std::move(src));
    auto m = P.parseModule();
    REQUIRE(P.errors().empty());
    REQUIRE(m->children.size() == 7);            // class decl + 5 methods + 1 top-level
    REQUIRE(m->children[0]->kind == NodeKind::ClassDecl);
    REQUIRE(m->children[1]->kind == NodeKind::MethodDecl);
    REQUIRE(m->children[5]->kind == NodeKind::MethodDecl);
    REQUIRE(m->children[5]->boolFlag == true);   // class side (Counter class >> startingAt:)
    REQUIRE(m->children[6]->kind == NodeKind::UnarySend); // (... increment)
}
