#include <catch2/catch_all.hpp>
#include "protoST/STRuntime.h"
#include "runtime/Bootstrap.h"
#include "debugger/DebuggerRuntime.h"
#include "frontend/Parser.h"
#include "frontend/Compiler.h"
#include "protoCore.h"

#include <sstream>

TEST_CASE("Debugger: halt on Object is a no-op when detached", "[debugger]") {
    protoST::Parser P("nil halt.");
    protoST::Compiler C; auto bc = C.compileModule(*P.parseModule());
    REQUIRE(!C.hasErrors());

    protoST::STRuntime rt;
    REQUIRE(!rt.debugger().attached());
    auto* r = rt.runTopLevel(*bc);
    REQUIRE(r == PROTO_NONE);
}

TEST_CASE("Debugger: halt when attached enters the session (stub) and returns nil", "[debugger]") {
    protoST::Parser P("nil halt.");
    protoST::Compiler C; auto bc = C.compileModule(*P.parseModule());
    protoST::STRuntime rt;
    rt.debugger().attach();
    // The session reads its own stream (S18): with std::cin it waited for a
    // terminal whenever ctest ran without stdin redirected.
    std::istringstream in("cont\n");
    std::ostringstream out;
    rt.debugger().setInputStream(&in);
    rt.debugger().setOutputStream(&out);
    auto* r = rt.runTopLevel(*bc);
    REQUIRE(r == PROTO_NONE);
}

#include <sstream>

TEST_CASE("Debugger: session reads a 'cont' command and resumes", "[debugger][session]") {
    protoST::Parser P("nil halt.");
    protoST::Compiler C; auto bc = C.compileModule(*P.parseModule());
    protoST::STRuntime rt;
    rt.debugger().attach();
    std::istringstream in("cont\n");
    std::ostringstream out;
    rt.debugger().setInputStream(&in);
    rt.debugger().setOutputStream(&out);

    auto* r = rt.runTopLevel(*bc);
    REQUIRE(r == PROTO_NONE);
    REQUIRE(out.str().find("halted") != std::string::npos);
}

TEST_CASE("Debugger: where shows pc and instructions; print evaluates", "[debugger][cmds]") {
    protoST::Parser P("nil halt.");
    protoST::Compiler C; auto bc = C.compileModule(*P.parseModule());
    protoST::STRuntime rt;
    rt.debugger().attach();
    std::istringstream in("where\nprint 1 + 2\ncont\n");
    std::ostringstream out;
    rt.debugger().setInputStream(&in);
    rt.debugger().setOutputStream(&out);

    rt.runTopLevel(*bc);
    auto text = out.str();
    REQUIRE(text.find("pc:") != std::string::npos);
    REQUIRE(text.find("  3")  != std::string::npos);   // result of 1+2
}

TEST_CASE("Debugger: single-step halts every instruction until cont", "[debugger][step]") {
    protoST::Parser P("nil halt. 1 + 2.");
    protoST::Compiler C; auto bc = C.compileModule(*P.parseModule());
    protoST::STRuntime rt;
    rt.debugger().attach();
    // Step a couple of times then continue
    std::istringstream in("step\nstep\nstep\ncont\n");
    std::ostringstream out;
    rt.debugger().setInputStream(&in);
    rt.debugger().setOutputStream(&out);

    auto* r = rt.runTopLevel(*bc);
    REQUIRE(r->asLong(rt.rootCtx()) == 3);
    // Should have entered the session at least 3 times (the initial halt + 2 steps)
    size_t count = 0; size_t pos = 0;
    while ((pos = out.str().find("(stdbg)", pos)) != std::string::npos) { ++count; ++pos; }
    REQUIRE(count >= 3);
}

TEST_CASE("Debugger: location breakpoint halts at given pc", "[debugger][bp]") {
    protoST::Parser P("1 + 2.");          // PUSH_CONST 0; PUSH_CONST 1; SEND_BINARY 2; RETURN_TOP
    protoST::Compiler C; auto bc = C.compileModule(*P.parseModule());
    protoST::STRuntime rt;
    rt.debugger().attach();
    rt.debugger().breakpoints().add(bc.get(), 4);  // before SEND_BINARY

    std::istringstream in("where\ncont\n");
    std::ostringstream out;
    rt.debugger().setInputStream(&in);
    rt.debugger().setOutputStream(&out);

    auto* r = rt.runTopLevel(*bc);
    REQUIRE(r->asLong(rt.rootCtx()) == 3);
    REQUIRE(out.str().find("breakpoint") != std::string::npos);
    REQUIRE(out.str().find("pc: 4")     != std::string::npos);
}

TEST_CASE("Debugger: single-step through inlined and:/or:, both guard paths", "[debugger][step]") {
    // `true and: [...]` takes the Boolean path of JUMP_IF_NOT_BOOL; `3 or:
    // [...]` its out-of-line doesNotUnderstand:, resumed with 10, which is
    // the value of the expression (the block does not run).
    protoST::Parser P("nil halt. (true and: [ 1 + 2 ]) + "
                      "([ 3 or: [ 100 ] ] on: MessageNotUnderstood do: [ :e | e resume: 10 ]).");
    protoST::Compiler C; auto bc = C.compileModule(*P.parseModule());
    REQUIRE(!C.hasErrors());
    protoST::STRuntime rt;
    rt.debugger().attach();
    std::string cmds;
    for (int i = 0; i < 60; ++i) cmds += "step\n";
    cmds += "cont\n";
    std::istringstream in(cmds);
    std::ostringstream out;
    rt.debugger().setInputStream(&in);
    rt.debugger().setOutputStream(&out);

    auto* r = rt.runTopLevel(*bc);
    REQUIRE(r->asLong(rt.rootCtx()) == 13);
    size_t count = 0; size_t pos = 0;
    while ((pos = out.str().find("(stdbg)", pos)) != std::string::npos) { ++count; ++pos; }
    REQUIRE(count >= 10);
}

TEST_CASE("Debugger: an inlined block's temporary is shown by its name inside the block",
          "[debugger][vars]") {
    // `[ | t | ... ]` of an inlined ifTrue: lives in a hidden slot of the
    // enclosing frame (0.10.0); the variables view names it `t` over the
    // block's code only.
    protoST::Parser P("| n | n := 0. true ifTrue: [ | t | t := 5. n := t ]. n.");
    protoST::Compiler C; auto bc = C.compileModule(*P.parseModule());
    REQUIRE(!C.hasErrors());
    protoST::STRuntime rt;
    const protoST::BytecodeModule::ScopedLocal* t = nullptr;
    for (const auto& sl : bc->scopedLocals())
        if (sl.name == "t") t = &sl;
    REQUIRE(t != nullptr);
    protoST::DebugFrame f;
    f.module = bc.get();
    f.locals.assign(bc->localNames().size(), PROTO_NONE);
    REQUIRE(t->slot < f.locals.size());
    f.locals[t->slot] = proto::makeSmallInt(5);
    auto valueOf = [&](size_t pc, const std::string& name) -> const proto::ProtoObject* {
        f.pc = pc;
        for (const auto& v : protoST::DebuggerRuntime::frameVariables(rt, rt.rootCtx(), f))
            if (v.name == name) return v.value;
        return nullptr;
    };
    REQUIRE(valueOf(t->fromPc, "t") == proto::makeSmallInt(5));
    REQUIRE(valueOf(t->toPc, "t") == nullptr);
}

TEST_CASE("Debugger: a nil temporary does not show a captured variable of the same name",
          "[debugger][vars]") {
    // `t` of the method is captured by a block, so it lives in the captured
    // dict; the inlined arm declares its own `t`, a hidden slot. At a halt
    // inside the arm, before its first assignment, the arm's `t` is nil and
    // must be shown as nil, not as the method's `t` (it showed 1).
    protoST::Parser P("| t b | t := 1. b := [ t ]. true ifTrue: [ | t | t := 2 ]. b value.");
    protoST::Compiler C; auto bc = C.compileModule(*P.parseModule());
    REQUIRE(!C.hasErrors());
    protoST::STRuntime rt;
    proto::ProtoContext* ctx = rt.rootCtx();
    const protoST::BytecodeModule::ScopedLocal* inner = nullptr;
    for (const auto& sl : bc->scopedLocals())
        if (sl.name == "t") inner = &sl;
    REQUIRE(inner != nullptr);
    auto* dict = const_cast<proto::ProtoObject*>(rt.bootstrap().objectProto->newChild(ctx, true));
    dict->setAttribute(ctx, proto::ProtoString::createSymbol(ctx, "t"), proto::makeSmallInt(1));
    protoST::DebugFrame f;
    f.module = bc.get();
    f.captured = dict;
    f.locals.assign(bc->localNames().size(), PROTO_NONE);
    auto valueOf = [&](size_t pc) -> const proto::ProtoObject* {
        f.pc = pc;
        for (const auto& v : protoST::DebuggerRuntime::frameVariables(rt, ctx, f))
            if (v.name == "t") return v.value;
        return nullptr;
    };
    // Inside the arm: the arm's own, still nil.
    REQUIRE(valueOf(inner->fromPc) == PROTO_NONE);
    // Outside it: the method's, from the captured dict.
    REQUIRE(valueOf(inner->toPc) == proto::makeSmallInt(1));
}

namespace {
// The module of a method or block whose debug name contains `part`, searched
// depth-first through `m`'s blocks; nullptr when there is none.
const protoST::BytecodeModule* findModuleNamed(const protoST::BytecodeModule& m, const std::string& part) {
    if (m.debugName().find(part) != std::string::npos) return &m;
    for (size_t i = 0; i < m.numBlocks(); ++i)
        if (const protoST::BytecodeModule* found = findModuleNamed(m.block(i), part)) return found;
    return nullptr;
}

// Whether a breakpoint at the first instruction of `Kind>>initialize` (an
// empty `^ self` override) is hit by `Kind new` with a debugger attached.
bool emptyInitializeBreakpointHit(const char* declaration) {
    const std::string source = std::string(declaration) + "\nKind >> initialize  ^ self\nKind new.\n";
    protoST::Parser P(source);
    protoST::Compiler C; auto bc = C.compileModule(*P.parseModule());
    REQUIRE(!C.hasErrors());
    const protoST::BytecodeModule* init = findModuleNamed(*bc, "Kind>>initialize");
    REQUIRE(init != nullptr);
    protoST::STRuntime rt;
    rt.debugger().attach();
    rt.debugger().breakpoints().add(init, 0);
    std::istringstream in("cont\n");
    std::ostringstream out;
    rt.debugger().setInputStream(&in);
    rt.debugger().setOutputStream(&out);
    rt.runTopLevel(*bc);
    return out.str().find("breakpoint") != std::string::npos;
}
} // namespace

// The frame-free new skips an initialize whose body is `^ self`, but not with
// a debugger attached, so a breakpoint in it is hit. The Association class
// new primitive makes the same exception (final review of 0.20.0, A M5).
TEST_CASE("Debugger: a breakpoint in an empty initialize is hit by new", "[debugger][bp]") {
    CHECK(emptyInitializeBreakpointHit("Object subclass: #Kind."));
    CHECK(emptyInitializeBreakpointHit("Association subclass: #Kind."));
}
