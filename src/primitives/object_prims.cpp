#include "runtime/ClassedErrorSignal.h"
#include "runtime/NativeError.h"
#include "runtime/NativeExceptionBridge.h"
#include "runtime/ListIndex.h"
#include "protoST/STRuntime.h"
#include "protoST/primitives.h"
#include "primitives/ArgSupport.h"
#include "primitives/CollectionSupport.h"
#include "primitives/FractionSupport.h"
#include "primitives/StringSupport.h"
#include "primitives/state_prims.h"
#include "runtime/BlockCode.h"
#include "runtime/Bootstrap.h"
#include "runtime/BytecodeModule.h"
#include "runtime/ConstantConstructor.h"
#include "runtime/InstanceTemplate.h"
#include "runtime/IvarModifiers.h"
#include "runtime/TransientPin.h"
#include "runtime/ValueClass.h"
#include "runtime/ValueFormat.h"
#include "runtime/ExecutionEngine.h"
#include "protoCore.h"

#include <atomic>
#include <cctype>
#include <chrono>
#include <stdexcept>
#include <cstdio>
#include <string>
#include <vector>
#include <functional>
#include <cstdint>
#include <cmath>
#include <algorithm>
#include <ctime>
#include <random>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace protoST {

// invokeBlock and blockArgCount are defined in block_prims.cpp; the forward
// declarations let the nil-test primitives evaluate their argument blocks and
// dispatch on block arity through the single shared `__bc_ptr__` code path.
const proto::ProtoObject* invokeBlock(STRuntime& rt, proto::ProtoContext* ctx,
                                       const proto::ProtoObject* block,
                                       const proto::ProtoObject* const* args, int argc);
int blockArgCount(proto::ProtoContext* ctx, const proto::ProtoObject* block);

namespace {

// D9: evaluate `block`, passing the receiver `r` to it when it is a one-arg
// block and nothing when it is a zero-arg block. `ifNotNil:` / `ifNil:ifNotNil:`
// thus accept either arity (modern `[:x| …]` or classic `[…]`).
const proto::ProtoObject* invokeNilTestBlock(STRuntime& rt, proto::ProtoContext* ctx,
                                              const proto::ProtoObject* block,
                                              const proto::ProtoObject* r) {
    if (blockArgCount(ctx, block) >= 1) {
        const proto::ProtoObject* args[1] = { r };
        return invokeBlock(rt, ctx, block, args, 1);
    }
    return invokeBlock(rt, ctx, block, nullptr, 0);
}

// VC2 (addendum §7): the text of subclassing a kernel value collection.
std::string valueCollectionSubclassRefusalText(const std::string& className) {
    return className + " cannot be subclassed; hold one in a field of a value class instead";
}

// VC2 (addendum §4.9) on newChild: a kernel value collection class (or
// anything that inherits from one) is never the parent of a new object. A mutable child
// would be a kind of ValueSequence (or ValueMap, ValueSet) with no value in
// it, which no constructor made (final review of 0.20.0, A M1).
void refuseValueCollectionChild(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r) {
    if (!r || r == PROTO_NONE || !proto::ProtoObject::isCellPointer(r) || r->isInteger(ctx) || r->isFloat(ctx))
        return;
    const Bootstrap& b = rt.bootstrap();
    const std::pair<const proto::ProtoObject*, const char*> kinds[] = {
        {b.valueSequenceProto, "ValueSequence"}, {b.valueMapProto, "ValueMap"}, {b.valueSetProto, "ValueSet"}};
    for (const auto& [proto, name] : kinds)
        if (proto && inheritsFromProto(ctx, r, proto, b.objectProto))
            throw ClassedErrorSignal("Error", valueCollectionSubclassRefusalText(name));
}

// Object>>newChild
//
// Returns a fresh, *mutable* child of the receiver. Used by ClassDecl
// compilation (F4-U2) to allocate a new class prototype whose parent is the
// receiver — i.e. `Object subclass: #Foo` desugars to `Object newChild`.
// A value class is made only by its generated constructor (V5), and a value
// collection is never a parent (VC2). A send to a value class finds the
// refusal bound on its metaclass first; this primitive refuses one itself
// for a class-side super send that starts its lookup above that metaclass.
// It is the one allocator that keeps a per-call test: it makes a plain child,
// with no per-class cache whose cold path could hold the refusal, as the
// instance template holds basicNew's (InstanceTemplate.h). The test is the
// cheapest one, the mark read alone: the primitive is bound on Behavior, so
// its receiver is a class or a metaclass, an object, as basicNew's is when
// newInstance reads its template without a check.
const proto::ProtoObject* prim_Object_newChild(STRuntime& rt,
                                                proto::ProtoContext* ctx,
                                                const proto::ProtoObject* r,
                                                const proto::ProtoObject* const*,
                                                int) {
    if (r && r != PROTO_NONE && ownsValueOrPendingMark(rt, ctx, r))
        refuseValueInstantiation(rt, ctx, r);
    refuseValueCollectionChild(rt, ctx, r);
    return r->newChild(ctx, /*isMutable=*/true);
}

// aClass basicNew (and the primitive `new` of a class that does not reach
// Object class >> new)
//
// A fresh mutable instance of the receiver, cloned from the class's instance
// template so that every instance of the class shares one parent link and
// one attribute shape (InstanceTemplate.h). `newChild` keeps making a plain
// child: it is also how a prototype is derived from any object.
const proto::ProtoObject* prim_Behavior_basicNew(STRuntime& rt,
                                                 proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* r,
                                                 const proto::ProtoObject* const*,
                                                 int) {
    // A value class is made only by its generated constructor (V5). A send
    // to one finds the refusal bound on its metaclass; a class-side super
    // send that starts its lookup above that metaclass reaches this primitive
    // and is refused by newInstance, on the cold path of the instance
    // template, which a value class always takes (InstanceTemplate.h). The
    // warm path of an ordinary class runs no value-class test (0.20.1,
    // maintainer decision 1b).
    return newInstance(rt, ctx, r);
}

// recv asActor → new Actor wrapping recv
//
// F6-A2: Wraps any object as an Actor by creating a mutable child of
// actorProto with three attributes:
//   __wrapped__ : the original receiver
//   __mailbox__ : a protoCore ProtoMPSCQueue — the lock-free, GC-traced
//                 multi-producer / single-consumer mailbox
//   __pending__ : the tail of a batch a turn took out of the queue but has not
//                 processed yet (absent or nil while there is none)
//   __state__   : SmallInteger(0) — 0 = idle, non-zero values reserved for
//                 scheduler use (running / waiting) in later F6 tasks.
const proto::ProtoObject* prim_Object_asActor(STRuntime& rt, proto::ProtoContext* ctx,
                                               const proto::ProtoObject* r,
                                               const proto::ProtoObject* const*, int) {
    auto& b = rt.bootstrap();
    // Before the proxy exists: from now on every send probes for actors.
    STRuntime::noteActorCreated();
    // Create a new mutable child of actorProto.
    auto* actor = b.actorProto->newChild(ctx, /*isMutable=*/true);
    // F6 v3 E5: `actor` is a fresh mutable object held in a C++ local across
    // every line of this primitive — three setAttribute calls on a mutable
    // object (each allocates a sparse-list node), ctx->newList, ctx->fromLong
    // and ProtoString::createSymbol. Until it is returned (and the caller
    // pushes it onto a GC-traced operand slot) it is reachable from no traced
    // root. Pin it for the primitive's lifetime.
    TransientPin pinActor(ctx, actor);

    // __wrapped__ = recv. The three keys below come from the Bootstrap symbol
    // cache rather than a fresh createSymbol: interning is a SymbolTable
    // hash + shard lock, and these are on the actor-creation path.
    actor->setAttribute(ctx, b.sym.wrapped, r);

    // __mailbox__ = a fresh ProtoMPSCQueue. Unlike the immutable ProtoList it
    // replaces, the queue object's identity never changes: a send pushes into
    // it in O(1) with no compare-and-swap retry on the attribute, and the
    // garbage collector traces the queued messages.
    const proto::ProtoMPSCQueue* queue = ctx->newMPSCQueue();
    // `queue` is held across asObject + setAttribute — pin it.
    TransientPin pinQueue(
        ctx, reinterpret_cast<const proto::ProtoObject*>(queue));
    actor->setAttribute(ctx, b.sym.mailbox, queue->asObject(ctx));

    // __state__ = 0 (idle)
    actor->setAttribute(ctx, b.sym.state, ctx->fromLong(0));

    // __sched__ = 0 — the lock-free scheduler's per-actor 3-state turn-
    // ownership flag (0 idle / 1 active / 2 active+wakeup-pending). It MUST
    // exist as SmallInteger 0 from birth so STRuntime::casSchedState's
    // 0->1 compare-and-swap has a concrete value to match against.
    actor->setAttribute(ctx, rt.bootstrap().sym.sched, ctx->fromLong(0));

    // No per-actor mutex and no scheduler mutex. A send is a ProtoMPSCQueue
    // push (lock-free, O(1), one cell) and the scheduler itself is lock-free
    // over ProtoObject::setAttributeIfEqual — protoCore's atomic attribute
    // CAS. ProtoMPSCQueue::takeAll admits a single consumer at a time, which
    // "at most one turn in flight per actor" guarantees: the __sched__ flag
    // stays non-zero for the whole turn — see STRuntime::drainOne /
    // STRuntime::schedule / STRuntime::finishDrain.

    return actor;
}

// Shared core for the three actor-creation primitives below. `band` is the
// scheduler priority (0=high, 1=medium, 2=low). asActor is the default
// medium path; asHighPriorityActor / asLowPriorityActor flip the
// `__priority__` attribute the scheduler reads at enqueueReady time.
//
// `actor` is returned by prim_Object_asActor with no live root from this
// function's stack — the next allocation (ctx->fromLong) can move/GC.
// Pin it across the SmallInt creation and the setAttribute.
static const proto::ProtoObject* makeActorWithPriority(
        STRuntime& rt, proto::ProtoContext* ctx,
        const proto::ProtoObject* r, long long band) {
    const proto::ProtoObject* actor = prim_Object_asActor(rt, ctx, r, nullptr, 0);
    if (!actor || actor == PROTO_NONE) return actor;
    TransientPin pinActor(ctx, actor);
    const proto::ProtoObject* prioVal = ctx->fromLong(band);
    TransientPin pinPrio(ctx, prioVal);
    const_cast<proto::ProtoObject*>(actor)
        ->setAttribute(ctx, rt.bootstrap().sym.priority, prioVal);
    return actor;
}

// Object>>asHighPriorityActor → an Actor wrapping recv that lands in the
// scheduler's High band. Drains before any Medium or Low actor; otherwise
// identical to `asActor` (same single-method invariant, same lock-free
// mailbox, same Future returns).
const proto::ProtoObject* prim_Object_asHighPriorityActor(
        STRuntime& rt, proto::ProtoContext* ctx,
        const proto::ProtoObject* r,
        const proto::ProtoObject* const*, int) {
    return makeActorWithPriority(rt, ctx, r, /*band=High*/ 0);
}

// Object>>asLowPriorityActor → an Actor that drains AFTER any Medium or
// High actor. Use for background hygiene work (telemetry, log flushes)
// that should yield to the data-plane traffic.
const proto::ProtoObject* prim_Object_asLowPriorityActor(
        STRuntime& rt, proto::ProtoContext* ctx,
        const proto::ProtoObject* r,
        const proto::ProtoObject* const*, int) {
    return makeActorWithPriority(rt, ctx, r, /*band=Low*/ 2);
}

// Object>>sleep:
//
// F6 v2 T6 test helper. Sleeps the current OS thread for the requested number
// of milliseconds and returns the receiver. Used exclusively by the
// wall-clock parallelism proof tests to make actor messages take an
// observable amount of real time without depending on Smalltalk-side busy
// loops (which would be sensitive to interpreter perf changes).
//
// This is a low-level helper meant for the test suite; it is intentionally
// not advertised in user-facing docs. It blocks the entire worker thread for
// the duration, which is exactly what the test needs to observe parallel
// execution on different workers.
const proto::ProtoObject* prim_Object_sleepMs(STRuntime&,
                                               proto::ProtoContext* ctx,
                                               const proto::ProtoObject* r,
                                               const proto::ProtoObject* const* a,
                                               int argc) {
    if (argc != 1) throw NativeError("sleep: expects 1 arg (milliseconds)");
    long long ms = a[0]->asLong(ctx);
    if (ms > 0) {
        // 2026-05-25: enter an unmanaged region for the duration of the
        // sleep so a concurrent GC stop-the-world phase does NOT wait
        // for this thread to reach a safepoint (it cannot — it is
        // suspended in the kernel until the timer fires). Without
        // this, a long `sleep:` on any worker stalls the entire GC
        // quorum for the full sleep duration. See protoCore DESIGN.md
        // §"Unmanaged regions" for the contract.
        proto::ProtoContext::UnmanagedScope u(ctx);
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    }
    return r;
}


namespace {
// The name a class object carries (`__class_name__`), or "" for none.
std::string ownClassName(const Bootstrap& b, proto::ProtoContext* ctx, const proto::ProtoObject* o) {
    if (!o || o == PROTO_NONE || o->isInteger(ctx) || o->asString(ctx)) return {};
    const proto::ProtoObject* n = o->getOwnAttributeDirect(ctx, b.sym.className);
    const proto::ProtoString* str = n && n != PROTO_NONE ? n->asString(ctx) : nullptr;
    return str ? str->toStdString(ctx) : std::string();
}

struct LateSite {
    const BytecodeModule* module;
    std::size_t opPos;    // byte offset of the opcode word (after any EXTEND)
    Op op;
    unsigned int arg;     // constant index of the variable's name
    // The sub-module chain from the method body to the site crosses a real
    // block (a module that is not a de-optimised copy).
    bool inClosure;
    // ... or a de-optimised copy of an inlined block. Such a copy inlines
    // nothing, so a block the method's code inlines can be a real block in
    // it; every site in it has a twin in the method's inlined code, which
    // decides whether it stands in a closure (explicit-state spec §6.2).
    bool inDeoptCopy;
};

// Calls `f` on every instruction of `m` and of its sub-modules, in code
// order, `m` first, as a LateSite (the operand decoded across EXTEND
// prefixes). `inClosure` and `inDeoptCopy` describe the chain from the
// method body down to `m` (both false for the body itself).
template <typename F>
void forEachSite(const BytecodeModule& m, F&& f, bool inClosure = false, bool inDeoptCopy = false) {
    const std::vector<uint8_t>& bytes = m.bytes();
    for (std::size_t pc = 0; pc + 1 < bytes.size(); ) {
        std::size_t opPos = pc;
        Op op = static_cast<Op>(bytes[pc]);
        unsigned int arg = bytes[pc + 1];
        pc += kInstrSize;
        while (op == Op::EXTEND && pc + 1 < bytes.size()) {
            opPos = pc;
            op  = static_cast<Op>(bytes[pc]);
            arg = (arg << 8) | bytes[pc + 1];
            pc += kInstrSize;
        }
        f(LateSite{&m, opPos, op, arg, inClosure, inDeoptCopy});
    }
    for (std::size_t i = 0; i < m.numBlocks(); ++i) {
        const BytecodeModule& sub = m.block(i);
        forEachSite(sub, f, inClosure || !sub.isDeoptCopy(), inDeoptCopy || sub.isDeoptCopy());
    }
}

// The late sites of `m` and of its sub-modules, in code order, `m` first.
void collectLateSites(const BytecodeModule& m, std::vector<LateSite>& out) {
    forEachSite(m, [&](const LateSite& site) {
        if (site.op == Op::PUSH_LATE_VAR || site.op == Op::STORE_LATE_VAR) out.push_back(site);
    });
}

// The store opcode of a late `:=` to the instance variable `name` of `cls`,
// by its modifier; M1, M2 and M4 are signalled with the compiler's texts.
// `where` is the method's class, as the compiler names it.
Op lateInstVarStoreOp(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                      const std::string& name, const std::string& selector,
                      const LateSite& site, const std::string& where) {
    const int line = site.module->lineForPc(site.opPos);
    // V12 (explicit-state spec §5.5): a field of a value class is never
    // assigned after birth. The compiler refuses it when it sees the class
    // as a value class; a method compiled without the class in view is
    // refused here, with the compiler's text. (The pre-birth initialize
    // reads and assigns its fields as temporaries, never late.)
    if (isValueClass(rt, ctx, cls))
        throw ClassedErrorSignal("Error", valueFieldAssignmentText(
            name, where, isDerivedValueField(rt, ctx, cls, name), line));
    switch (modifierOf(rt, ctx, cls, name, nullptr)) {
        case IvarModifier::Constant:
            if (selector != "initialize")
                throw ClassedErrorSignal("Error", assignmentRefusalText(
                    AssignmentRefusal::ConstantOutsideInitialize, name, where, line));
            // M2 skips a site inside a de-optimised copy. That is safe only
            // because every copy has an inlined twin in the method's code:
            // the same statements, compiled with the blocks the source
            // inlines inlined, whose sites are collected and checked here
            // too. The copy inlines nothing, so a block the twin inlines can
            // be a real block in the copy; the twin decides whether the
            // assignment stands in a closure, as the compiler decides it
            // (Compiler::compileDeoptBlock drops the copy's errors).
            if (site.inClosure && !site.inDeoptCopy)
                throw ClassedErrorSignal("Error", assignmentRefusalText(
                    AssignmentRefusal::ConstantInsideBlock, name, where, line));
            return Op::STORE_CONST_INSTVAR;
        case IvarModifier::Atomic:
            throw ClassedErrorSignal("Error", assignmentRefusalText(
                AssignmentRefusal::AtomicAssigned, name, where, line));
        case IvarModifier::WriteOnce:
            // Allowed anywhere. The compiler emits every late store as
            // `DUP STORE_LATE_VAR` (+ POP), the shape STORE_ONCE_INSTVAR
            // takes (pre-flight ruling C2).
            return Op::STORE_ONCE_INSTVAR;
        default:
            return Op::STORE_INSTVAR;
    }
}

// S37: resolve the late-bound variables of a method body (Op::PUSH_LATE_VAR,
// STORE_LATE_VAR) against `cls`, the class the method is being installed on
// (for a class-side method, the class whose metaclass receives it). The
// compiler emits them for every name it could not resolve in a method of a
// class whose superclass chain it could not see. Each becomes the access the
// class declares, with the compiler's precedence: an instance variable (on
// the class side, a class-instance variable), then a class variable. A read
// of any other name becomes a global lookup when the compiler would have
// emitted one (a name not starting with a lowercase letter, or any name in
// REPL code); any other name signals `undeclared variable`, the compiler's
// error, and the method is not installed; so does an argument or temporary that reuses an
// instance variable's name. A store to an instance variable follows its
// modifier (explicit-state spec §6.2, §6.4, §6.5), as the compiler does: a
// constant is stored by STORE_CONST_INSTVAR in `initialize` (`selector`, the
// selector being installed) outside real blocks, and refused anywhere else
// (M1, M2); an atomic variable is refused (M4); a write-once variable is
// stored by STORE_ONCE_INSTVAR (pre-flight rulings C2, C3). A read of a
// constant is PUSH_CONST_INSTVAR, the compiler's checked read (§6.2). Everything
// is checked before anything is rewritten, so a refused method leaves its
// body untouched.
void resolveLateVariables(STRuntime& rt, proto::ProtoContext* ctx,
                          const proto::ProtoObject* cls, bool classSide,
                          const proto::ProtoObject* methodObj, const std::string& selector) {
    const Bootstrap& b = rt.bootstrap();
    const BytecodeModule* code =
        blockCodeOf(ctx, methodObj->getOwnAttributeDirect(ctx, b.sym.bcPtr));
    if (!code || !code->hasLateBinding()) return;
    // One resolver; a concurrent install of the same body waits for it
    // (BytecodeModule::beginLateResolution). The wait leaves the
    // stop-the-world quorum, so a collection the resolver triggers runs.
    for (;;) {
        const int state = code->lateState();
        if (state == BytecodeModule::kLateResolved) return;
        if (state == BytecodeModule::kLateUnresolved && code->beginLateResolution()) break;
        proto::ProtoThread::yield(ctx);
    }
    struct Resolution {
        const BytecodeModule* code; bool resolved = false;
        ~Resolution() { code->finishLateResolution(resolved); }
    } resolution{code};
    const proto::ProtoString* ivKey = proto::ProtoString::createSymbol(ctx, "__instvar_names__");
    const proto::ProtoString* cvKey = proto::ProtoString::createSymbol(ctx, "__classvar_names__");
    std::unordered_set<std::string> ivars, cvars;
    forClassAndAncestors(ctx, cls, [&](const proto::ProtoObject* k) {
        addDeclaredNames(ctx, k, cvKey, cvars);
        if (!classSide) {
            addDeclaredNames(ctx, k, ivKey, ivars);
        } else if (!k->isInteger(ctx) && !k->asString(ctx)) {
            addDeclaredNames(ctx, k->getOwnAttributeDirect(ctx, b.sym.metaclass), ivKey, ivars);
        }
    });
    const std::string& where = code->definingClass();
    for (const auto& name : code->lateMethodNames())
        if (ivars.count(name))
            throw ClassedErrorSignal("Error",
                "'" + name + "' is already defined as an instance variable of "
                + where + " (in " + code->debugName() + ")");
    std::vector<LateSite> sites;
    collectLateSites(*code, sites);
    std::vector<Op> resolved;
    resolved.reserve(sites.size());
    for (const LateSite& site : sites) {
        const std::string& name = site.module->constSymbol(site.arg);
        const bool store = site.op == Op::STORE_LATE_VAR;
        Op to = Op::EXTEND;
        if (ivars.count(name) && store && !classSide)
            to = lateInstVarStoreOp(rt, ctx, cls, name, selector, site, where);
        else if (ivars.count(name) && classSide)
            to = store ? Op::STORE_INSTVAR : Op::PUSH_OWN_INSTVAR;
        else if (ivars.count(name))
            to = modifierOf(rt, ctx, cls, name, nullptr) == IvarModifier::Constant
                 ? Op::PUSH_CONST_INSTVAR : Op::PUSH_INSTVAR;
        else if (cvars.count(name))
            to = store ? Op::STORE_CLASSVAR : Op::PUSH_INSTVAR;
        else if (!store && (code->lateReadsFallBackToGlobals() || name.empty()
                            || !std::islower(static_cast<unsigned char>(name[0]))))
            to = Op::PUSH_GLOBAL;   // as the compiler reads a name it does not bind
        if (to == Op::EXTEND)
            throw ClassedErrorSignal("Error",
                "undeclared variable '" + name + "' in " + where + " (line "
                + std::to_string(site.module->lineForPc(site.opPos)) + ")");
        resolved.push_back(to);
    }
    for (std::size_t i = 0; i < sites.size(); ++i)
        sites[i].module->resolveLateOp(sites[i].opPos, resolved[i]);
    resolution.resolved = true;
}

// M10 (explicit-state spec §6.1): the classes on `cls`'s chain -- `cls`
// itself when it already records instance variables, its superclasses and
// its mixins -- must agree on the modifier of every instance variable two of
// them declare. Runs when a class is declared, when `uses:` assembles its
// chain, and when addBehavior: rebuilds it.
void checkModifierConflicts(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    const Bootstrap& b = rt.bootstrap();
    const proto::ProtoString* ivKey = proto::ProtoString::createSymbol(ctx, "__instvar_names__");
    struct Seen { IvarModifier modifier; std::string owner; };
    std::unordered_map<std::string, Seen> seen;
    forClassAndAncestors(ctx, cls, [&](const proto::ProtoObject* k) {
        if (!k || k == PROTO_NONE || k->isInteger(ctx) || k->isFloat(ctx) || k->asString(ctx)
            || k->hasOwnAttribute(ctx, ivKey) != PROTO_TRUE || isMetaclass(b, ctx, k))
            return;
        const proto::ProtoObject* v = k->getOwnAttributeDirect(ctx, ivKey);
        const proto::ProtoString* str = v && v != PROTO_NONE ? v->asString(ctx) : nullptr;
        if (!str) return;
        const std::vector<ModifiedIvar> modified = ownModifiersOf(ctx, k);
        const std::string owner = ownClassName(b, ctx, k);
        for (const std::string& iv : splitNames(str->toStdString(ctx))) {
            const IvarModifier mod = modifierIn(modified, iv);
            auto [it, inserted] = seen.emplace(iv, Seen{mod, owner});
            if (!inserted && it->second.modifier != mod)
                throw ClassedErrorSignal("Error",
                    "instance variable '" + iv + "' is " + modifierName(it->second.modifier)
                    + " in " + it->second.owner + " and " + modifierName(mod) + " in " + owner);
        }
    });
}

// The marker of a class user code declared (after the kernel loaded), on
// every path that builds one: M11 compares a redeclaration only with such a
// class, so re-declaring a kernel class name defines a new class, as before.
//
// Why two markers. `__user_class__` (set by __subclassNamed: only) means
// "this class object may be reused in place": the textual declaration path
// re-runs into the same object when its name and first parent match, so
// existing instances and methods stay attached. The uses: path and the
// message forms never reuse an object; they build a new class every time.
// `__user_declared__` (set on every path) means "user code declared this
// class", which is what M11 needs to know about the class still bound under
// a name, whichever path built it. Folding the two into one marker would
// either let the uses: and message paths reuse objects they must replace,
// or hide their classes from M11.
const proto::ProtoString* userDeclaredKey(proto::ProtoContext* ctx) {
    return proto::ProtoString::createSymbol(ctx, "__user_declared__");
}

void markUserDeclared(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    const proto::ProtoObject* g = rt.globals();
    if (g && g->getOwnAttributeDirect(ctx, proto::ProtoString::createSymbol(ctx, "__kernel_loaded__"))
                 == PROTO_TRUE)
        cls->setAttribute(ctx, userDeclaredKey(ctx), PROTO_TRUE);
}

// Explicit-state spec §6.9: the name of the kernel class UnsetConstantError is
// reserved, so that the runtime's M14 signal and every `on:
// UnsetConstantError do:` keep meaning the kernel class. Once the kernel is
// loaded, a declaration under that name is refused: the Error is signalled in
// place and its answer returned (nullptr means the name is free). The kernel
// value collections (addendum §8.1) are reserved too: declaring a class of
// one of their names would redeclare the kernel class, so it signals VC2, the
// text of subclassing one. Only these names are reserved here; the other
// kernel class names are a recorded gap (STATUS D64). The routes that bind a
// global directly (Smalltalk at:put:, STORE_GLOBAL, addBehavior:) are refused
// for UnsetConstantError by refuseReservedGlobalStore.
const proto::ProtoObject* refuseReservedClassName(STRuntime& rt, proto::ProtoContext* ctx,
                                                  const proto::ProtoObject* nameArg) {
    const proto::ProtoString* name = nameArg ? nameArg->asString(ctx) : nullptr;
    if (!name) return nullptr;
    const std::string text = name->toStdString(ctx);
    const bool valueCollection = text == "ValueSequence" || text == "ValueMap" || text == "ValueSet";
    if (text != "UnsetConstantError" && !valueCollection) return nullptr;
    const proto::ProtoObject* g = rt.globals();
    if (!g || g->getOwnAttributeDirect(ctx, proto::ProtoString::createSymbol(ctx, "__kernel_loaded__"))
                  != PROTO_TRUE)
        return nullptr;
    const proto::ProtoObject* v = signalErrorNamed(
        rt, ctx, "Error", valueCollection ? valueCollectionSubclassRefusalText(text)
                                          : std::string(kUnsetConstantErrorReservedText));
    return v ? v : PROTO_NONE;
}

// The earlier declaration M11 compares a class declaration with: the class
// itself when it already records its variables (the textual path answers the
// existing class again), or else the user-declared class still bound under
// its name (the uses: path and the message forms build a new class object
// each time, and bind it only after its variables are declared). nullptr
// when there is none.
const proto::ProtoObject* previousDeclaration(STRuntime& rt, proto::ProtoContext* ctx,
                                              const proto::ProtoObject* cls, const std::string& name,
                                              const proto::ProtoString* ivKey) {
    if (cls->hasOwnAttribute(ctx, ivKey) == PROTO_TRUE) return cls;
    const proto::ProtoObject* g = rt.globals();
    if (!g || name.empty()) return nullptr;
    const proto::ProtoObject* existing =
        g->getAttribute(ctx, proto::ProtoString::createSymbol(ctx, name.c_str()));
    if (!existing || existing == PROTO_NONE || existing == cls || existing->isInteger(ctx)
        || existing->isFloat(ctx) || existing->asString(ctx)
        || existing->getOwnAttributeDirect(ctx, userDeclaredKey(ctx)) != PROTO_TRUE
        || ownClassName(rt.bootstrap(), ctx, existing) != name
        || existing->hasOwnAttribute(ctx, ivKey) != PROTO_TRUE)
        return nullptr;
    return existing;
}

// V20 (addendum A11): a class keeps the kind it was declared with.
[[noreturn]] void refuseKindChange(const std::string& name, bool wasValue) {
    throw ClassedErrorSignal("Error", name + " is already declared as "
                                      + (wasValue ? "a value class" : "a mutable class")
                                      + "; a class keeps the kind it was declared with");
}

// The kind a class declaration gives the class it builds.
enum class DeclaredKind { Mutable, Value };

// The guard every class-creation path calls before it builds anything
// (pre-flight ruling C5), with the superclass, the declared name and the
// `uses:` mixins (nullptr for none):
// - V3 (explicit-state spec §5.1): a mutable class may not inherit from a
//   value class, as its superclass or as a mixin, because a mutable "kind of
//   Point" would break what every Point client relies on;
// - V20 (addendum A11): the user-declared class still bound under the name
//   keeps its kind, value or mutable.
// The checks a value class's own parents and fields pass are the declaration's
// (checkValueDeclaration, ValueClass.h), made once its parents are in place.
void refuseClassCreation(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* superCls,
                         const proto::ProtoObject* nameArg, DeclaredKind kind,
                         const proto::ProtoList* mixins) {
    const Bootstrap& b = rt.bootstrap();
    // VC2 (addendum §4.9, pre-flight ruling C25): a value collection is never
    // the superclass, or a mixin, of a class of either kind. Checked before
    // V3 and V18, the more general refusals of the same declaration.
    auto refuseValueCollection = [&](const proto::ProtoObject* parent) {
        for (const proto::ProtoObject* vc : {b.valueSequenceProto, b.valueMapProto, b.valueSetProto})
            if (parent && parent != PROTO_NONE && inheritsFromProto(ctx, parent, vc, b.objectProto))
                throw ClassedErrorSignal("Error", valueCollectionSubclassRefusalText(ownClassName(b, ctx, vc)));
    };
    refuseValueCollection(superCls);
    if (mixins) {
        TransientPin pinMixins(ctx, reinterpret_cast<const proto::ProtoObject*>(mixins));
        const proto::proto_ulong n = mixins->getSize(ctx);
        for (proto::proto_ulong i = 0; i < n; ++i) refuseValueCollection(mixins->getAt(ctx, listIndex(i)));
    }
    // S58: a class still being declared as a value class is no parent yet.
    refusePendingValueParent(rt, ctx, superCls);
    if (mixins) {
        TransientPin pinMixins(ctx, reinterpret_cast<const proto::ProtoObject*>(mixins));
        const proto::proto_ulong n = mixins->getSize(ctx);
        for (proto::proto_ulong i = 0; i < n; ++i) refusePendingValueParent(rt, ctx, mixins->getAt(ctx, listIndex(i)));
    }
    if (kind == DeclaredKind::Mutable) {
        auto refuseValueParent = [&](const proto::ProtoObject* parent) {
            if (isValueClass(rt, ctx, parent))
                throw ClassedErrorSignal("Error", ownClassName(b, ctx, parent)
                                                  + " is a value class: subclass it with valueSubclass:");
        };
        refuseValueParent(superCls);
        if (mixins) {
            TransientPin pinMixins(ctx, reinterpret_cast<const proto::ProtoObject*>(mixins));
            const proto::proto_ulong n = mixins->getSize(ctx);
            for (proto::proto_ulong i = 0; i < n; ++i) refuseValueParent(mixins->getAt(ctx, listIndex(i)));
        }
    }
    const proto::ProtoString* nameStr = nameArg ? nameArg->asString(ctx) : nullptr;
    const proto::ProtoObject* g = rt.globals();
    if (!nameStr || !g) return;
    const std::string name = nameStr->toStdString(ctx);
    const proto::ProtoObject* existing = g->getAttribute(ctx, proto::ProtoString::createSymbol(ctx, name.c_str()));
    if (!existing || existing == PROTO_NONE || existing->isInteger(ctx) || existing->isFloat(ctx)
        || existing->asString(ctx) || !proto::ProtoObject::isCellPointer(existing)
        || existing->getOwnAttributeDirect(ctx, userDeclaredKey(ctx)) != PROTO_TRUE
        || ownClassName(b, ctx, existing) != name)
        return;
    const bool wasValue = existing->getOwnAttributeDirect(
                              ctx, proto::ProtoString::createSymbol(ctx, "__value_class__"))
                          == PROTO_TRUE;
    if (wasValue != (kind == DeclaredKind::Value)) refuseKindChange(name, wasValue);
}

// Final review m3: a redeclaration that reuses the class object `cls` (the
// textual path re-running into it) keeps every method installed on the class
// and on the classes whose chain holds it. M11 compares the declaration with
// the previous one only, so a variable that the previous declaration dropped
// can come back with another modifier, and a method compiled while it had the
// old one would still write or read it with the old modifier's instruction:
// a write path that forgets the modifier (spec §2). For each such name
// (`reintroduced`, with the modifier it now takes), every installed method
// that names it is judged as a method installed late is (M1, M2, M4, with
// the compiler's texts), and is also refused when its source would be allowed
// but its instruction was chosen for the old modifier: compiled code is never
// rewritten in place. The first M1, M2 or M4, else the first other misfit
// (classes and selectors in name order), signals an Error before the
// declaration records anything, so the class
// keeps its previous declaration, as a script file refuses the same program
// at compile time.
using NamedClasses = std::vector<std::pair<std::string, const proto::ProtoObject*>>;

// The judging step of refuseStaleMethods and refuseStaleAncestorMethods: the
// methods of `classes` (in that order) against `reintroduced`.
void judgeStaleSites(STRuntime& rt, proto::ProtoContext* ctx, const NamedClasses& classes,
                     const std::string& className,
                     const std::unordered_map<std::string, IvarModifier>& reintroduced) {
    const Bootstrap& b = rt.bootstrap();
    struct Method { std::string selector; const BytecodeModule* code; };
    std::string refusal, misfit;   // the first of each, in that order of precedence
    for (const auto& [where, k] : classes) {
        struct MethodSink { const Bootstrap* b; std::vector<Method> methods; };
        MethodSink methodSink{&b, {}};
        k->processOwnAttributes(ctx, &methodSink,
            [](proto::ProtoContext* c, void* self, const proto::ProtoString* key,
               const proto::ProtoObject* v) {
                auto* s = static_cast<MethodSink*>(self);
                if (!key || !v || v == PROTO_NONE || v->isInteger(c) || v->isFloat(c)
                    || v->asString(c))
                    return;
                if (const BytecodeModule* code =
                        blockCodeOf(c, v->getOwnAttributeDirect(c, s->b->sym.bcPtr)))
                    s->methods.push_back(Method{key->toStdString(c), code});
            });
        std::sort(methodSink.methods.begin(), methodSink.methods.end(),
                  [](const Method& x, const Method& y) { return x.selector < y.selector; });
        for (const Method& method : methodSink.methods) {
            forEachSite(*method.code, [&](const LateSite& site) {
                const BytecodeModule& m = *site.module;
                const bool group = site.op == Op::IVAR_GROUP || site.op == Op::IVAR_GROUP_END;
                const bool store = group || site.op == Op::STORE_INSTVAR
                                   || site.op == Op::STORE_CONST_INSTVAR
                                   || site.op == Op::STORE_ONCE_INSTVAR;
                const bool read = site.op == Op::PUSH_INSTVAR || site.op == Op::PUSH_CONST_INSTVAR;
                if (!store && !read) return;
                const std::string& var =
                    m.constSymbol(group ? m.instVarGroupEntry(site.arg).nameConst : site.arg);
                const auto it = reintroduced.find(var);
                if (it == reintroduced.end()) return;
                const IvarModifier now = it->second;
                const std::string redo = ": redefine it first, then declare " + className + " again";
                const std::string head = where + " >> " + method.selector + " was compiled when '"
                                         + var + "' was ";
                if (read) {
                    const bool wasConstant = site.op == Op::PUSH_CONST_INSTVAR;
                    if (wasConstant != (now == IvarModifier::Constant) && misfit.empty())
                        misfit = head + (wasConstant ? "constant" : "not constant")
                                 + " and does not fit '" + var + "' " + modifierName(now) + redo;
                    return;
                }
                const IvarModifier was = site.op == Op::STORE_CONST_INSTVAR ? IvarModifier::Constant
                                       : site.op == Op::STORE_ONCE_INSTVAR  ? IvarModifier::WriteOnce
                                                                            : IvarModifier::Plain;
                const int line = m.lineForPc(site.opPos);
                auto refuse = [&](AssignmentRefusal why) {
                    if (refusal.empty())
                        refusal = assignmentRefusalText(why, var, where, line) + "; " + head
                                  + modifierName(was) + redo;
                };
                if (now == IvarModifier::Atomic)
                    refuse(AssignmentRefusal::AtomicAssigned);
                else if (now == IvarModifier::Constant && method.selector != "initialize")
                    refuse(AssignmentRefusal::ConstantOutsideInitialize);
                else if (now == IvarModifier::Constant && site.inClosure && !site.inDeoptCopy)
                    refuse(AssignmentRefusal::ConstantInsideBlock);
                else if (was != now && misfit.empty())
                    misfit = head + modifierName(was) + " and does not fit '" + var + "' "
                             + modifierName(now) + redo;
            });
        }
    }
    if (!refusal.empty()) throw ClassedErrorSignal("Error", refusal);
    if (!misfit.empty()) throw ClassedErrorSignal("Error", misfit);
}

void refuseStaleMethods(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                        const std::string& className,
                        const std::unordered_map<std::string, IvarModifier>& reintroduced) {
    const Bootstrap& b = rt.bootstrap();
    // The class, then those whose chain holds it, in name order.
    NamedClasses classes{{className, cls}};
    NamedClasses users;
    for (const proto::ProtoObject* k : classesHolding(rt, ctx, cls))
        users.emplace_back(ownClassName(b, ctx, k), k);
    std::sort(users.begin(), users.end(),
              [](const auto& x, const auto& y) { return x.first < y.first; });
    classes.insert(classes.end(), users.begin(), users.end());
    judgeStaleSites(rt, ctx, classes, className, reintroduced);
}

// The same hazard from above (final re-review, New Issue 1): a class on
// `cls`'s chain that cannot see the class declaring a constant, write-once
// or atomic variable may still hold a method compiled when it declared that
// name itself (it was redeclared without it since). Its instruction was
// chosen for the old declaration, so it would write the variable of an
// instance of `cls` past the modifier. `own` is the modified variables of
// `cls` itself: the ones a declaration is about to record, or, when it is
// null (addBehavior: rebuilt `cls` with its records), the ones `cls` records;
// the ones `cls` inherits are read from the chain. Each class of the chain (`cls` excluded: its own
// methods are judged by refuseStaleMethods) that neither is nor inherits the
// declaring class is judged as refuseStaleMethods judges a reused class. A
// chain with no modified variable, the kernel's, costs one pass over its
// records and no method scan.
void refuseStaleAncestorMethods(STRuntime& rt, proto::ProtoContext* ctx,
                                const proto::ProtoObject* cls, const std::string& className,
                                const std::unordered_map<std::string, IvarModifier>* own) {
    const Bootstrap& b = rt.bootstrap();
    struct Declared { IvarModifier modifier; const proto::ProtoObject* owner; };
    std::unordered_map<std::string, Declared> modified;
    if (own) {
        for (const auto& [name, mod] : *own)
            if (mod != IvarModifier::Plain) modified.emplace(name, Declared{mod, cls});
    } else {
        for (const ModifiedIvar& e : ownModifiersOf(ctx, cls))
            if (e.modifier != IvarModifier::Plain)
                modified.emplace(e.name, Declared{e.modifier, cls});
    }
    std::vector<const proto::ProtoObject*> chain;
    forClassAndAncestors(ctx, cls, [&](const proto::ProtoObject* k) {
        if (k == cls || k->isInteger(ctx) || k->isFloat(ctx) || k->asString(ctx)
            || isMetaclass(b, ctx, k))
            return;
        chain.push_back(k);
        for (const ModifiedIvar& e : ownModifiersOf(ctx, k))
            if (e.modifier != IvarModifier::Plain)
                modified.emplace(e.name, Declared{e.modifier, k});
    });
    if (modified.empty()) return;
    auto sees = [&](const proto::ProtoObject* k, const proto::ProtoObject* owner) {
        bool found = false;
        forClassAndAncestors(ctx, k, [&](const proto::ProtoObject* p) { found = found || p == owner; });
        return found;
    };
    // A class that sees one declaring class may be blind to another: each
    // class is judged only against the names it cannot see.
    for (const proto::ProtoObject* k : chain) {
        std::unordered_map<std::string, IvarModifier> blind;
        for (const auto& [name, d] : modified)
            if (!sees(k, d.owner)) blind.emplace(name, d.modifier);
        if (!blind.empty())
            judgeStaleSites(rt, ctx, NamedClasses{{ownClassName(b, ctx, k), k}}, className, blind);
    }
}

// Records the instance-variable names a class declares (`names`, a string of
// space-separated names) on the class object, `__instvar_names__`, which
// `instVarNames` and resolveLateVariables read, and their modifiers
// (`modifiers`, aligned with the names; empty means every one is plain) as
// plan decision D-a describes: `__ivar_modifiers__` and `__has_constants__`.
// For a class (not a metaclass) it first applies the rules the compiler
// applies to a class declaration it can see whole: a name is declared once,
// and a class may not redeclare an instance variable it inherits (both would
// name the same slot of the object). The compiler cannot apply the second one
// when the superclass is not known to it (S37: an imported class, a class
// built by the `subclass:` message), so it is checked here, when the class is
// built. Then the explicit-state rules: a redeclaration keeps the modifier of
// every variable it repeats (M11), and the class's parents agree on the
// modifiers of the names they share (M10). Modifiers apply to instance
// variables only, so a metaclass (class-instance variables) takes none (G1).
//
// `selector` is the message that declared the variables, for the error that
// reports `modifiers` not matching the names.
void declareInstVarNames(STRuntime& rt, proto::ProtoContext* ctx,
                         const proto::ProtoObject* cls, const proto::ProtoObject* names,
                         const std::vector<IvarModifier>& modifiers, std::string_view selector,
                         DeclaredKind kind = DeclaredKind::Mutable) {
    const Bootstrap& b = rt.bootstrap();
    const proto::ProtoString* ivKey = proto::ProtoString::createSymbol(ctx, "__instvar_names__");
    const proto::ProtoString* modKey = proto::ProtoString::createSymbol(ctx, "__ivar_modifiers__");
    const proto::ProtoString* hasConstKey = proto::ProtoString::createSymbol(ctx, "__has_constants__");
    const proto::ProtoString* str = names && names != PROTO_NONE ? names->asString(ctx) : nullptr;
    const bool meta = isMetaclass(b, ctx, cls);
    // A class object that already records variables is being redeclared in
    // place: classes whose chain holds it may gain or lose constants.
    const bool inPlace = cls->hasOwnAttribute(ctx, ivKey) == PROTO_TRUE;
    const bool anyModifier = std::any_of(modifiers.begin(), modifiers.end(),
                                         [](IvarModifier m) { return m != IvarModifier::Plain; });
    if (meta && anyModifier)
        throw ClassedErrorSignal("Error",
            "class-instance variables take no modifiers: only instance variables are constant, "
            "writeOnce or atomic");
    std::vector<std::string> declared;
    if (str) declared = splitNames(str->toStdString(ctx));
    if (!modifiers.empty() && modifiers.size() != declared.size())
        throw NativeError(std::string(selector) + ": the modifiers do not match the names");
    if (str && !meta) {
        const std::string name = ownClassName(b, ctx, cls);
        std::unordered_set<std::string> seen;
        for (const auto& iv : declared)
            if (!seen.insert(iv).second)
                throw ClassedErrorSignal("Error",
                    "instance variable '" + iv + "' is declared twice in " + name);
        // D84: a Fraction is born with its two parts only (the one-step
        // birth, __immutableNumerator:denominator:), so a class that inherits
        // from the kernel's Fraction, a subclass or a class given it as a
        // mixin, could never set a variable of its own. The chain read runs
        // at declaration only.
        if (!declared.empty() && b.fractionClass && cls != b.fractionClass
            && isFractionClass(rt, ctx, cls))
            throw ClassedErrorSignal("Error",
                name + " inherits from Fraction and cannot declare instance variables ("
                + str->toStdString(ctx) + "): a Fraction is born immutable with its numerator and "
                "denominator only (D84); hold other state in another object");
        if (const proto::ProtoList* chain = cls->getParents(ctx)) {
            TransientPin pinChain(ctx, reinterpret_cast<const proto::ProtoObject*>(chain));
            const proto::proto_ulong n = chain->getSize(ctx);
            for (proto::proto_ulong i = 0; i < n; ++i) {
                const proto::ProtoObject* p = chain->getAt(ctx, listIndex(i));
                std::unordered_set<std::string> inherited;
                addDeclaredNames(ctx, p, ivKey, inherited);
                for (const auto& iv : declared)
                    if (inherited.count(iv))
                        throw ClassedErrorSignal("Error",
                            "instance variable '" + iv + "' of " + name
                            + " is already defined in its superclass " + ownClassName(b, ctx, p));
            }
        }
        // M11: a redeclaration keeps the modifier of every variable it
        // declares again, whichever path declares it.
        if (const proto::ProtoObject* prev = previousDeclaration(rt, ctx, cls, name, ivKey)) {
            // V20, next to M11: the declaration keeps the kind of the one it
            // repeats, whichever path declares it (the creation paths refuse
            // it first, refuseClassCreation; this covers a direct
            // __setInstVarNames: on a value class).
            const bool wasValue =
                prev->getOwnAttributeDirect(ctx, proto::ProtoString::createSymbol(ctx, "__value_class__"))
                == PROTO_TRUE;
            if (wasValue != (kind == DeclaredKind::Value)) refuseKindChange(name, wasValue);
            std::unordered_set<std::string> before;
            addDeclaredNames(ctx, prev, ivKey, before);
            // m3: the methods a reused class object keeps must fit the
            // modifier of every variable this declaration brings back.
            if (prev == cls) {
                std::unordered_map<std::string, IvarModifier> reintroduced;
                for (std::size_t i = 0; i < declared.size(); ++i)
                    if (!before.count(declared[i]))
                        reintroduced.emplace(declared[i], modifiers.empty() ? IvarModifier::Plain
                                                                            : modifiers[i]);
                if (!reintroduced.empty()) refuseStaleMethods(rt, ctx, cls, name, reintroduced);
            }
            const std::vector<ModifiedIvar> recorded = ownModifiersOf(ctx, prev);
            for (std::size_t i = 0; i < declared.size(); ++i) {
                if (!before.count(declared[i])) continue;
                const IvarModifier was = modifierIn(recorded, declared[i]);
                const IvarModifier now = modifiers.empty() ? IvarModifier::Plain : modifiers[i];
                if (was != now)
                    throw ClassedErrorSignal("Error",
                        name + " is already declared with '" + declared[i] + "' "
                        + modifierName(was) + "; a class keeps the modifiers it was declared with");
            }
        }
        // M10: the parents agree on the modifiers of the names they share.
        checkModifierConflicts(rt, ctx, cls);
        {
            std::unordered_map<std::string, IvarModifier> own;
            for (std::size_t i = 0; i < modifiers.size(); ++i)
                if (modifiers[i] != IvarModifier::Plain) own.emplace(declared[i], modifiers[i]);
            refuseStaleAncestorMethods(rt, ctx, cls, name, &own);
        }
        // M9: the generated constructor this declaration gives the class must
        // not take a selector a user method of the class already holds
        // (Task 6 ruling I1). Checked before anything is recorded.
        std::vector<std::string> ownConstants;
        for (std::size_t i = 0; i < modifiers.size(); ++i)
            if (modifiers[i] == IvarModifier::Constant) ownConstants.push_back(declared[i]);
        checkConstantConstructorFree(rt, ctx, cls, ownConstants);
    }
    // Every instance template and constant cache built before this
    // declaration may now be wrong (this class's or, for a subclass or a
    // class using this one, an inherited variable). The epoch advances when
    // the declaration ends, after its last record, and also when a later
    // step throws, so no cache
    // outlives the records it was built from.
    struct AdvanceLayoutEpoch { ~AdvanceLayoutEpoch() { noteInstanceLayoutChanged(); } } advance;
    auto* mcls = const_cast<proto::ProtoObject*>(cls);
    mcls->setAttribute(ctx, ivKey, names);
    if (!meta) {
        const std::string encoded = encodeModifiers(declared, modifiers);
        if (!encoded.empty() || cls->hasOwnAttribute(ctx, modKey) == PROTO_TRUE)
            mcls->setAttribute(ctx, modKey, ctx->fromUTF8String(encoded.c_str()));
        // `__has_constants__` answers, through the chain, whether the class
        // declares or inherits a constant. Only `true` is ever recorded, on a
        // class that declares a constant itself; a class that no longer does
        // drops its own record, so the chain answers for it, a superclass
        // that gains a constant later included.
        const bool ownConstant = std::find(modifiers.begin(), modifiers.end(),
                                           IvarModifier::Constant) != modifiers.end();
        if (ownConstant)
            mcls->setAttribute(ctx, hasConstKey, PROTO_TRUE);
        else
            mcls->removeAttribute(ctx, hasConstKey);
        // The generated constructor over every constant, own and inherited
        // (§6.2, D-d); a subclass that adds none inherits its superclass's.
        // It also installs the generated new.
        installConstantConstructor(rt, ctx, cls);
        // The generated new of every class whose chain holds this one: a
        // subclass or a class using it as a mixin may have gained or lost
        // constants through it.
        if (inPlace) refreshDependentGeneratedNews(rt, ctx, cls);
    }
}
} // namespace

// class __installMethod: methodObj as: selectorSym
//   → setAttribute(class, selectorSym, methodObj)
//   → returns class (recv)
//
// Used by MethodDecl compilation (F4-U3) to attach a compiled method wrapper
// (a BlockClosure-shaped object) to a class proto under its selector symbol.
// M9 (explicit-state spec §6.2, §12): a class-side method of `cls` cannot
// take the selector of its generated constructor, its own or the one it
// inherits (read through the chain, pre-flight ruling C9). V8 (spec §5.2) is
// the same rule for the generated constructor of a value class, its own. The
// compiler refuses it for a class it can see; this refuses it at install time for
// every other class, on both install paths (__installClassMethod:as: on the
// class, __installMethod:as: on its metaclass), so no install bypasses it.
// (A user class-side new is allowed: the generated new lives in a hidden
// parent of the metaclass, and the user's `super new` reaches it.)
static void refuseGeneratedSelector(STRuntime& rt, proto::ProtoContext* ctx,
                                    const proto::ProtoObject* cls, const std::string& selector,
                                    const proto::ProtoObject* methodObj) {
    const Bootstrap& b = rt.bootstrap();
    if (selector.empty()) return;
    std::string text;
    if (selector == constantConstructorOf(rt, ctx, cls))
        text = constructorRedefinitionText(selector, ownClassName(b, ctx, cls));
    else if (selector == ownValueConstructorOf(rt, ctx, cls))   // V8 (spec §5.2)
        text = valueConstructorRedefinitionText(selector, ownClassName(b, ctx, cls));
    else
        return;
    const BytecodeModule* code = blockCodeOf(ctx, methodObj->getOwnAttributeDirect(ctx, b.sym.bcPtr));
    if (code) text += " (line " + std::to_string(code->methodLine()) + ")";
    throw ClassedErrorSignal("Error", text);
}

const proto::ProtoObject* prim_Object_installMethod(STRuntime& rt,
                                                     proto::ProtoContext* ctx,
                                                     const proto::ProtoObject* r,
                                                     const proto::ProtoObject* const* a,
                                                     int argc) {
    if (argc != 2) throw NativeError("__installMethod:as: expects 2 args");
    // a[0] = methodObj (BlockClosure-shaped)
    // a[1] = selector symbol (ProtoString tagged as symbol)
    auto* selStr = a[1]->asString(ctx);
    if (!selStr) throw NativeError("__installMethod:as: selector must be a symbol");
    // On a metaclass, the method is class-side for its sole instance (M9).
    if (isMetaclass(rt.bootstrap(), ctx, r)) {
        const proto::ProtoObject* cls =
            r->getOwnAttributeDirect(ctx, rt.bootstrap().sym.soleInstance);
        if (cls && cls != PROTO_NONE)
            refuseGeneratedSelector(rt, ctx, cls, selStr->toStdString(ctx), a[0]);
    }
    // Explicit state II (spec §5.3, addendum A6): the initialize of a value
    // class is its pre-birth initializer, run by the construction only;
    // V9 refuses one the compiler could not compile before birth.
    const std::string selector = selStr->toStdString(ctx);
    // V8 (spec §5.2): a value class's generated withX: and withAll: cannot be
    // redefined.
    if (isValueUpdateSelector(rt, ctx, r, selector)) {
        std::string text = valueUpdateRedefinitionText(selector, ownClassName(rt.bootstrap(), ctx, r));
        const BytecodeModule* code =
            blockCodeOf(ctx, a[0]->getOwnAttributeDirect(ctx, rt.bootstrap().sym.bcPtr));
        if (code) text += " (line " + std::to_string(code->methodLine()) + ")";
        throw ClassedErrorSignal("Error", text);
    }
    const bool prebirth = isPrebirthInitializerInstall(rt, ctx, r, selector, a[0]);
    resolveLateVariables(rt, ctx, r, /*classSide=*/false, a[0], selector);
    stampDefiningClass(rt, ctx, r, a[0]);
    if (prebirth) {
        installPrebirthInitializer(rt, ctx, r, a[0]);
        return r;
    }
    r->setAttribute(ctx, selStr, a[0]);
    return r;
}

// class __installClassMethod: methodObj as: selectorSym
//   → setAttribute(class's metaclass, selectorSym, methodObj)
//   → returns class (recv)
//
// K14, D52: the class-side counterpart of `__installMethod:as:`. The method
// lands on the class's metaclass (ensureMetaclass, Bootstrap.h), the method
// holder of the class object: the class understands it, its instances do not,
// and `Foo >> x` and `Foo class >> x` are two methods on two objects.
const proto::ProtoObject* prim_Object_installClassMethod(STRuntime& rt,
                                                         proto::ProtoContext* ctx,
                                                         const proto::ProtoObject* r,
                                                         const proto::ProtoObject* const* a,
                                                         int argc) {
    if (argc != 2)
        throw NativeError("__installClassMethod:as: expects 2 args");
    auto* selStr = a[1]->asString(ctx);
    if (!selStr)
        throw NativeError(
            "__installClassMethod:as: selector must be a symbol");
    const std::string selector = selStr->toStdString(ctx);
    refuseGeneratedSelector(rt, ctx, r, selector, a[0]);
    resolveLateVariables(rt, ctx, r, /*classSide=*/true, a[0], selector);
    const proto::ProtoObject* meta = ensureMetaclass(rt.bootstrap(), ctx, r);
    stampDefiningClass(rt, ctx, meta, a[0]);
    meta->setAttribute(ctx, selStr, a[0]);
    return r;
}

// class __initClassVars: namesString
//   → for each whitespace-separated name in namesString, install `_iv_<name>`
//     = nil on the receiver (the class object). Returns recv so the SEND
//     leaves the class on the stack for whatever the compiler does next
//     (STORE_GLOBAL, DUP, etc.).
//
// D19 (2026-06-13): emitted by the compiler's ClassDecl path when the class
// declares `classVariableNames: '...'`. Class variables share the `_iv_<name>`
// mangled attribute key with instance variables, so the existing PUSH_INSTVAR
// chain walk picks them up from any instance. Mutation from instance-side
// methods is rejected at compile time — see Compiler emitExpr / emitStatement
// NodeKind::Assignment handlers and docs/STATUS.md D19.
const proto::ProtoObject* prim_Object_initClassVars(STRuntime&,
                                                    proto::ProtoContext* ctx,
                                                    const proto::ProtoObject* r,
                                                    const proto::ProtoObject* const* a,
                                                    int argc) {
    if (argc != 1) throw NativeError("__initClassVars: expects 1 arg");
    auto* namesObj = a[0] ? a[0]->asString(ctx) : nullptr;
    if (!namesObj)
        throw NativeError(
            "__initClassVars:: names must be a string");
    auto* cls = const_cast<proto::ProtoObject*>(r);
    // The names are split as every declaration clause is (splitNames).
    for (const std::string& name : splitNames(namesObj->toStdString(ctx))) {
        const proto::ProtoString* key =
            proto::ProtoString::createSymbol(ctx, ("_iv_" + name).c_str());
        // A redefined class keeps the values its class variables already have.
        if (cls->hasOwnAttribute(ctx, key) != PROTO_TRUE)
            cls->setAttribute(ctx, key, PROTO_NONE);
    }
    // S37: the declared names, for a method compiled without knowing this
    // class (resolveLateVariables).
    cls->setAttribute(ctx, proto::ProtoString::createSymbol(ctx, "__classvar_names__"), a[0]);
    return r;
}

// class __setClassName: nameString
//   → setAttribute(class, #__class_name__, nameString)
//   → returns class (recv)
//
// BL-3: emitted by the compiler's ClassDecl path right after `newChild`, so
// every user class object carries its declared name. printString reads this
// attribute (walking the prototype chain) to render "a Counter" etc.
const proto::ProtoObject* prim_Object_setClassName(STRuntime& rt,
                                                    proto::ProtoContext* ctx,
                                                    const proto::ProtoObject* r,
                                                    const proto::ProtoObject* const* a,
                                                    int argc) {
    if (argc != 1) throw NativeError("__setClassName: expects 1 arg");
    // Resolve the symbol fresh from the live ctx — symbols are interned
    // per-ProtoSpace, so a function-local `static` would stamp later runtimes'
    // classes under a stale key from the first runtime's space. The D5
    // class/instance-side test reads this attribute back via `__class_name__`;
    // a stale key here would make every class look like a non-class.
    const proto::ProtoString* nameKey =
        proto::ProtoString::createSymbol(ctx, "__class_name__");
    const_cast<proto::ProtoObject*>(r)->setAttribute(ctx, nameKey, a[0]);
    // D52: a class has its metaclass from the start, so its class-side sends
    // never reach its own instance side.
    ensureMetaclass(rt.bootstrap(), ctx, r);
    return r;
}

// --- T3-a: subclass: as a runtime message ----------------------------------
//
// The compiler recognises the textual form `Identifier subclass: #Name …` and
// desugars it to `newChild` + `__setClassName:` (see Compiler::emitStatement).
// That textual form ONLY fires when the receiver is a bare identifier — it can
// not subclass a class reached through an expression, e.g. an imported module
// class: `(lib Counter) subclass: #FastCounter …`.
//
// These primitives make `subclass:` a genuine message on every object, so any
// class object — wherever it came from, including across a module boundary —
// can be subclassed. The new class is a fresh mutable child of the receiver
// (its prototype parent), stamped with its class name. Method lookup, `super`,
// and instance-variable access all walk the parent chain by object identity,
// so the parent living in another module is irrelevant.
//
// Like the compiler's textual form, the new class is also bound into globals
// under its name — so `lib Counter subclass: #FastCounter …` followed by
// `FastCounter >> incrementBy: …` resolves `FastCounter` (a PUSH_GLOBAL emitted
// by the MethodDecl path) with no separate assignment required. The primitive
// still returns the class, so an explicit `Sub := … subclass: …` also works.

namespace {
// Shared helper: create a named subclass of `superCls` and bind it as a global.
// Bind `cls` as a global under its declared name (`__class_name__`), as the
// textual `subclass:` form's STORE_GLOBAL does; the global key is the name's
// interned-symbol form.
void bindClassGlobal(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    const std::string name = ownClassName(rt.bootstrap(), ctx, cls);
    if (name.empty()) return;
    auto* nameSym = proto::ProtoString::createSymbol(ctx, name.c_str());
    if (auto* g = rt.globals()) g->setAttribute(ctx, nameSym, cls);
}

// Shared helper: create a named subclass of `superCls`, and bind it as a
// global unless `bind` is false: a caller that declares the class's variables
// binds it afterwards (bindClassGlobal), so a refused declaration binds
// nothing and M11 still sees the class the name was bound to.
const proto::ProtoObject* makeSubclass(STRuntime& rt, proto::ProtoContext* ctx,
                                       const proto::ProtoObject* superCls,
                                       const proto::ProtoObject* nameArg, bool bind = true,
                                       DeclaredKind kind = DeclaredKind::Mutable) {
    if (!superCls || superCls == PROTO_NONE)
        throw NativeError("subclass:: superclass is nil");
    auto* nameStr = nameArg ? nameArg->asString(ctx) : nullptr;
    if (!nameStr)
        throw NativeError(
            "subclass:: class name must be a symbol or string");
    refuseClassCreation(rt, ctx, superCls, nameArg, kind, nullptr);
    auto* sub = superCls->newChild(ctx, /*isMutable=*/true);
    TransientPin pinSub(ctx, sub);
    const proto::ProtoString* nameKey =
        proto::ProtoString::createSymbol(ctx, "__class_name__");
    const_cast<proto::ProtoObject*>(sub)->setAttribute(
        ctx, nameKey, nameStr->asObject(ctx));
    markUserDeclared(rt, ctx, sub);
    ensureMetaclass(rt.bootstrap(), ctx, sub);
    if (bind) bindClassGlobal(rt, ctx, sub);
    return sub;
}
} // namespace

// --- T3-b: multiple inheritance / mixins -----------------------------------
//
// A mixin is just a class; "mixing in" means adding it as an additional
// parent. protoCore's prototype model supports several parents natively, and
// attribute/method lookup already walks the whole linearised parent chain, so
// protoST only adds the surface syntax (`uses:`) and assembles the chain.
//
// A protoCore object captures its parent chain at construction: `newChild`
// copies the prototype's chain into the child, and the child never re-reads
// it. So a parent added to a class AFTER an instance exists is invisible to
// that instance. (Since protoCore 2.0.0 `newChild` copies the prototype's
// CURRENT chain, so instances created after such a mutation DO see it —
// but existing ones still do not.) A multiply-inheriting class therefore has
// its FULL parent chain in place before any instance is created.
//
// The class is assembled as a mutable `newChild` of an immutable "shape"
// object that carries the full linearised chain. The shape is built by
// applying protoCore's own `addParent` to an immutable cell — on an immutable
// object `addParent` returns a fresh cell with the parent (and its flattened
// ancestors) baked into the BASE chain, exactly what `newChild` later copies.
//
// Resolution order: the primary superclass subtree first, then each `uses:`
// mixin subtree in listed order. `addParent` prepends at the chain head, so
// the mixins are added in REVERSE listed order and the primary superclass is
// added last — leaving the head-first walk order
// [primary, primary-ancestors…, mixin0, mixin0-ancestors…, mixin1, …]. The
// diamond case (a selector reachable via two parents) resolves to the first
// in this order; `addParent` already de-duplicates shared ancestors.

namespace {
// Extract the backing ProtoList of the `uses:` collection. The collection is
// an Array-shaped object (its `__data__` attribute holds the ProtoList) —
// exactly what a `{ … }` dynamic-array literal evaluates to. A nil collection
// yields nullptr (no mixins).
const proto::ProtoList* mixinList(proto::ProtoContext* ctx,
                                  const proto::ProtoObject* mixinColl) {
    if (!mixinColl || mixinColl == PROTO_NONE) return nullptr;
    const proto::ProtoString* dataKey =
        proto::ProtoString::createSymbol(ctx, "__data__");
    const proto::ProtoObject* dataObj = mixinColl->getAttribute(ctx, dataKey);
    const proto::ProtoList* list =
        (dataObj && dataObj != PROTO_NONE) ? dataObj->asList(ctx)
                                           : mixinColl->asList(ctx);
    if (!list)
        throw NativeError(
            "uses:: argument must be a collection of classes");
    return list;
}

// Build a named subclass of `superCls` that also inherits every class in the
// `uses:` collection, with the full prototype chain baked into the new class's
// base cell so instances see all parents. Stamps the class name and binds the
// class as a global, mirroring `makeSubclass`.
const proto::ProtoObject* makeSubclassWithMixins(
    STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* superCls,
    const proto::ProtoObject* nameArg, const proto::ProtoObject* mixinColl, bool bind = true,
    DeclaredKind kind = DeclaredKind::Mutable) {
    if (!superCls || superCls == PROTO_NONE)
        throw NativeError("subclass:uses:: superclass is nil");
    auto* nameStr = nameArg ? nameArg->asString(ctx) : nullptr;
    if (!nameStr)
        throw NativeError(
            "subclass:uses:: class name must be a symbol or string");
    const proto::ProtoList* mixins = mixinList(ctx, mixinColl);
    refuseClassCreation(rt, ctx, superCls, nameArg, kind, mixins);

    // Build the immutable "shape" carrying the full linearised parent chain.
    // `addParent` PREPENDS the new parent (and its flattened, de-duplicated
    // ancestors) at the chain head. To leave the head-first walk order
    //   [primary, primary-ancestors…, mixin0, mixin0-ancestors…, mixin1, …]
    // the parents are added LAST-WANTED-FIRST: each mixin in reverse listed
    // order, then the primary superclass last so it becomes the chain head.
    //
    // The shape starts from an immutable child of objectProto purely as a
    // construction anchor (objectProto is an ancestor of every class and gets
    // de-duplicated by `addParent` into its natural tail position).
    const proto::ProtoObject* shape =
        rt.bootstrap().objectProto->newChild(ctx, /*isMutable=*/false);
    TransientPin pinShape(ctx, shape);
    if (mixins) {
        for (proto::proto_long i = static_cast<proto::proto_long>(mixins->getSize(ctx)) - 1; i >= 0;
             --i) {
            const proto::ProtoObject* mixin =
                mixins->getAt(ctx, listIndex(i));
            if (!mixin || mixin == PROTO_NONE)
                throw NativeError("uses:: a mixin is nil");
            // addParent on an immutable cell returns a fresh immutable cell
            // with the parent baked into the base chain.
            shape = shape->addParent(ctx, mixin);
            pinShape.reset(shape);
        }
    }
    // Primary superclass added last → it becomes the chain head, so its
    // subtree is searched before any mixin subtree.
    shape = shape->addParent(ctx, superCls);
    pinShape.reset(shape);

    // The class object itself: a mutable child of the shape, so `>>` can
    // install methods in place. Its base parent is the shape, whose base
    // chain is the full linearised MRO — so `class new` instances inherit
    // every parent.
    auto* sub = shape->newChild(ctx, /*isMutable=*/true);
    TransientPin pinSub(ctx, sub);
    // M10: the parents must agree on the modifiers of the instance variables
    // they share. Checked before the class is named and bound, so a refused
    // composition leaves no class behind.
    checkModifierConflicts(rt, ctx, sub);
    const proto::ProtoString* nameKey =
        proto::ProtoString::createSymbol(ctx, "__class_name__");
    const_cast<proto::ProtoObject*>(sub)->setAttribute(
        ctx, nameKey, nameStr->asObject(ctx));
    markUserDeclared(rt, ctx, sub);
    // D52: the metaclass chain mirrors the class chain, mixins included.
    ensureMetaclass(rt.bootstrap(), ctx, sub);
    // A class that declares no variables of its own still inherits its
    // parents' constants, and gets their generated constructor (§6.2,
    // pre-flight ruling C9).
    installConstantConstructor(rt, ctx, sub);
    // As makeSubclass: a caller that declares variables binds afterwards.
    if (bind) bindClassGlobal(rt, ctx, sub);
    return sub;
}
} // namespace

// --- T3-c: on-the-fly behaviour composition --------------------------------
//
// `aClass addBehavior: aMixin` composes a behaviour (a mixin — just a class
// carrying methods) into a class at runtime, with no recompilation. After the
// call the class — and every instance created AFTER the call — responds to the
// mixin's methods.
//
// THE PROTOCORE CONSTRAINT (probed directly against protoCore 2.0.0):
// protoCore captures an object's parent chain into its BASE CELL at
// construction, and the object never re-reads it. `newChild` copies the
// prototype's chain at the moment of the call, so a later `addParent` or
// `setParents` on the (mutable) class is invisible to instances that ALREADY
// exist. Instances created AFTER the mutation do see it — protoCore 1.x
// hid it from those too, because `newChild` copied the prototype's
// birth-state chain rather than its current one; protoCore 2.0.0 corrected
// that (CHANGELOG "Upgrading from 1.2.0", item 4). (Method *attributes*
// installed directly on the class via `>>` ARE seen by existing instances —
// lookup reaches the class object and reads its current own-attributes — but
// new *parents* are not.)
//
// So no construction can give the mixin to instances that already exist, and
// `addBehavior:` does not try. It REBUILDS the class as a fresh object whose
// base cell carries the mixin:
//
//   1. Take the old class's full (flattened) parent chain via `getParents`.
//   2. Build an immutable "shape" — `addParent` on an immutable cell bakes the
//      parent and its de-duplicated ancestors into the BASE chain — carrying
//      [old-parents…, aMixin], so the mixin is searched AFTER the existing
//      superclass/`uses:` subtrees (consistent with `uses:` resolution order).
//   3. The new class is a mutable `newChild` of that shape.
//   4. Copy every OWN attribute of the old class onto the new class — its
//      methods, `__class_name__`, class-side methods. The new class is thus a
//      single object carrying all the old behaviour PLUS the mixin in its base
//      chain, so `newChild` instances inherit everything.
//   5. Rebind the class's global name to the new object, so subsequent
//      `ClassName` references (every `PUSH_GLOBAL` re-resolves) and subsequent
//      `ClassName >> sel` method installs land on the rebuilt class.
//
// Because the rebuilt class is a single object (the old class is NOT kept in
// the chain), there is exactly one entry carrying the class's `__class_name__`
// — so `super` (which locates the defining class by walking the receiver's
// chain for a name match) stays correct for methods defined before OR after
// the `addBehavior:` call.
//
// DOCUMENTED LIMITATION — pre-existing instances. An instance created before
// `addBehavior:` captured its parent chain at its own construction; it keeps
// that chain and does NOT gain the mixin. Lifting this would require protoCore
// to let a constructed object observe later parent mutations of its prototype,
// which it deliberately does not do (a captured chain is what makes lookup
// allocation-free and snapshot-stable) — out of scope here. `addBehavior:`
// therefore has "future instances" semantics: it affects the class object and
// instances created after the call.
//
// NOTE (protoCore 2.0.0): a plain `addParent` on the live mutable class would
// now also give "future instances" semantics, so the rebuild is no longer the
// only way to reach them. The rebuild is kept because it is what the shipped
// resolution order, the `super` lookup (exactly one chain entry carries
// `__class_name__`) and the global rebind are specified against; replacing it
// with an in-place `addParent` is a behaviour change, not a migration.

namespace {
// Rebuild `oldCls` as a fresh class object inheriting every parent of
// `oldCls` plus `mixin` (added last → searched after the existing parents),
// carrying a copy of every own attribute of `oldCls`. Rebinds the class's
// global name to the rebuilt object and returns it.
// D52: give `newCls`, a class built from `oldCls` (rebuilt by addBehavior:,
// or copied), a metaclass of its own -- on newCls's own chain -- holding the
// class-side methods and class-instance variables of oldCls's metaclass.
// newCls must not own `__metaclass__` yet.
void giveOwnMetaclass(STRuntime& rt, proto::ProtoContext* ctx,
                      const proto::ProtoObject* oldCls, const proto::ProtoObject* newCls) {
    const proto::ProtoObject* oldMeta =
        oldCls->getOwnAttributeDirect(ctx, rt.bootstrap().sym.metaclass);
    const proto::ProtoObject* newMeta = ensureMetaclass(rt.bootstrap(), ctx, newCls);
    if (!oldMeta || oldMeta == PROTO_NONE) return;
    // Everything but what names the metaclass and its class.
    struct MetaSink { const proto::ProtoObject* to; const Bootstrap* b; };
    MetaSink toMeta{newMeta, &rt.bootstrap()};
    oldMeta->processOwnAttributes(ctx, &toMeta,
        [](proto::ProtoContext* c, void* self, const proto::ProtoString* name,
           const proto::ProtoObject* val) {
            auto* k = static_cast<MetaSink*>(self);
            if (!name || name == k->b->sym.metaclass || name == k->b->sym.soleInstance
                || name == k->b->sym.className)
                return;
            k->to->setAttribute(c, name, val);
        });
    // The copied class carries the record of the original's hidden parent,
    // built for the original's metaclass: the copy gets its own.
    installGeneratedNew(rt, ctx, newCls);
}

const proto::ProtoObject* addBehaviorToClass(STRuntime& rt,
                                             proto::ProtoContext* ctx,
                                             const proto::ProtoObject* oldCls,
                                             const proto::ProtoObject* mixin) {
    if (!oldCls || oldCls == PROTO_NONE)
        throw NativeError("addBehavior:: receiver is nil");
    if (!mixin || mixin == PROTO_NONE)
        throw NativeError("addBehavior:: behaviour (mixin) is nil");
    // The rebuild rebinds the class's name. A class named UnsetConstantError
    // (the kernel class, or a copy carrying its name) would rebind the
    // reserved global: refused before anything changes (spec §6.9).
    {
        const std::string name = ownClassName(rt.bootstrap(), ctx, oldCls);
        if (!name.empty()) {
            const proto::ProtoString* key = proto::ProtoString::createSymbol(ctx, name.c_str());
            if (const proto::ProtoObject* refused = refuseReservedGlobalStore(rt, ctx, key, nullptr))
                return refused;
        }
    }
    // Explicit-state spec §5.1: a value class gains only mixins without
    // instance variables (V2), and a mutable class never gains a value class
    // as a parent (V3). Checked before anything changes. A class still being
    // declared as a value class is no mixin yet (S58).
    refusePendingValueParent(rt, ctx, mixin);
    if (isValueClass(rt, ctx, oldCls))
        checkValueClassMixin(rt, ctx, oldCls, mixin);
    else
        refuseClassCreation(rt, ctx, mixin, nullptr, DeclaredKind::Mutable, nullptr);

    // Build the immutable shape carrying [old parents…, mixin]. `addParent`
    // PREPENDS at the chain head, so to leave the head-first walk order
    //   [old-parent0, old-parent1, …, mixin]
    // the mixin is added first (becomes the tail-most non-Object entry) and
    // the old parents are added in reverse so parent 0 ends at the head.
    const proto::ProtoObject* shape =
        rt.bootstrap().objectProto->newChild(ctx, /*isMutable=*/false);
    TransientPin pinShape(ctx, shape);
    shape = shape->addParent(ctx, mixin);
    pinShape.reset(shape);
    const proto::ProtoList* oldParents = oldCls->getParents(ctx);
    if (oldParents) {
        for (proto::proto_long i = static_cast<proto::proto_long>(oldParents->getSize(ctx)) - 1; i >= 0;
             --i) {
            const proto::ProtoObject* p =
                oldParents->getAt(ctx, listIndex(i));
            if (!p || p == PROTO_NONE) continue;
            shape = shape->addParent(ctx, p);
            pinShape.reset(shape);
        }
    }

    // The rebuilt class: a mutable child of the shape, so `>>` can keep
    // installing methods in place and the base chain carries the mixin.
    auto* newCls = shape->newChild(ctx, /*isMutable=*/true);
    TransientPin pinNew(ctx, newCls);

    // Copy every OWN attribute of the old class onto the rebuilt class — its
    // methods, `__class_name__`, class-side markers. processOwnAttributes does
    // NOT walk the parent chain, so only the class's own behaviour is copied;
    // the inherited behaviour comes from the shape's parent chain. The name it
    // reports is the canonical symbol the attribute was set with, and newCls
    // is pinned above, so the allocations setAttribute makes in the callback
    // cannot orphan it.
    struct CopySink { const proto::ProtoObject* to; const proto::ProtoString* skip; };
    CopySink toNew{newCls, rt.bootstrap().sym.metaclass};
    auto copyOwn = [](proto::ProtoContext* c, void* self, const proto::ProtoString* name,
                      const proto::ProtoObject* val) {
        auto* k = static_cast<CopySink*>(self);
        if (name && name != k->skip) k->to->setAttribute(c, name, val);
    };
    oldCls->processOwnAttributes(ctx, &toNew, copyOwn);

    // M10: the class's own instance variables, its parents' and the new
    // behaviour's must agree on the modifier of every name two of them
    // declare. Checked before the global is rebound, so a refused composition
    // leaves the class as it was.
    checkModifierConflicts(rt, ctx, newCls);
    refuseStaleAncestorMethods(rt, ctx, newCls, ownClassName(rt.bootstrap(), ctx, newCls),
                               nullptr);

    // D52: the rebuilt class gets its own metaclass, whose chain carries the
    // mixin's metaclass, and the class-side methods of the old one.
    giveOwnMetaclass(rt, ctx, oldCls, newCls);

    // The new behaviour may bring constants: the generated constructor
    // covers them, replacing the copied one (§6.2, pre-flight ruling C9). A
    // copied user class method under the new selector refuses the
    // composition with M9 (Task 6 ruling I1), before the global is rebound.
    // The rebuilt class carries copies of the old one's per-epoch caches
    // (instance template, constant cache), which a new epoch invalidates.
    installConstantConstructor(rt, ctx, newCls);
    // A value class's generated protocol, on the rebuilt class (spec §5.7):
    // it keeps its hidden parent, which the rebuilt chain still holds.
    installValueProtocol(rt, ctx, newCls);
    noteInstanceLayoutChanged();

    // Rebind the class's global name to the rebuilt object so subsequent
    // `ClassName` PUSH_GLOBALs and `ClassName >> sel` installs see it.
    const proto::ProtoString* nameKey =
        proto::ProtoString::createSymbol(ctx, "__class_name__");
    const proto::ProtoObject* nameObj =
        oldCls->getOwnAttributeDirect(ctx, nameKey);
    if (nameObj && nameObj != PROTO_NONE) {
        auto* nameStr = nameObj->asString(ctx);
        if (nameStr) {
            std::string name = nameStr->toStdString(ctx);
            auto* nameSym =
                proto::ProtoString::createSymbol(ctx, name.c_str());
            if (auto* g = rt.globals()) g->setAttribute(ctx, nameSym, newCls);
        }
    }
    return newCls;
}
} // namespace

// aClass addBehavior: aMixin   (alias: aClass addParent: aClass2)
//   → composes `aMixin`'s behaviour into `aClass` at runtime. Returns the
//     rebuilt class. The class object and every instance created AFTER the
//     call respond to the mixin's methods; pre-existing instances keep the
//     parent chain frozen at their construction (see docs/LANGUAGE.md §4.12).
const proto::ProtoObject* prim_Object_addBehavior(STRuntime& rt,
                                                  proto::ProtoContext* ctx,
                                                  const proto::ProtoObject* r,
                                                  const proto::ProtoObject* const* a,
                                                  int argc) {
    if (argc != 1)
        throw NativeError("addBehavior: expects 1 arg (a mixin class)");
    return addBehaviorToClass(rt, ctx, r, a[0]);
}

// superClass subclass: #Name uses: aCollection
//   → fresh named subclass of superClass that also inherits each class in the
//     `uses:` collection. The expression-receiver counterpart of the textual
//     `subclass:uses:` form, so an imported module class can be the primary
//     superclass: `(lib Counter) subclass: #Fast uses: { MixA }`.
const proto::ProtoObject* prim_Object_subclassUses(
    STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
    const proto::ProtoObject* const* a, int argc) {
    if (argc != 2)
        throw NativeError("subclass:uses: expects 2 args");
    if (const proto::ProtoObject* refused = refuseReservedClassName(rt, ctx, a[0]))
        return refused;
    return makeSubclassWithMixins(rt, ctx, r, a[0], a[1]);
}

// superClass subclass: #Name instanceVariableNames: 'a b' uses: aCollection
//   → as subclass:instanceVariableNames:, plus the `uses:` mixins.
const proto::ProtoObject* prim_Object_subclassIvarsUses(
    STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
    const proto::ProtoObject* const* a, int argc) {
    if (argc != 3)
        throw NativeError(
            "subclass:instanceVariableNames:uses: expects 3 args");
    if (const proto::ProtoObject* refused = refuseReservedClassName(rt, ctx, a[0]))
        return refused;
    if (a[1] && a[1] != PROTO_NONE && !a[1]->asString(ctx))
        throw NativeError(
            "subclass:instanceVariableNames:uses:: ivar names must be a string");
    const proto::ProtoObject* sub = makeSubclassWithMixins(rt, ctx, r, a[0], a[2], /*bind=*/false);
    TransientPin pinSub(ctx, sub);
    if (a[1] && a[1] != PROTO_NONE)
        declareInstVarNames(rt, ctx, sub, a[1], {}, "subclass:instanceVariableNames:uses:");
    bindClassGlobal(rt, ctx, sub);
    return sub;
}

// superClass subclass: #Name
//   → fresh mutable child of superClass, stamped with the class name.
const proto::ProtoObject* prim_Object_subclass(STRuntime& rt,
                                               proto::ProtoContext* ctx,
                                               const proto::ProtoObject* r,
                                               const proto::ProtoObject* const* a,
                                               int argc) {
    if (argc != 1) throw NativeError("subclass: expects 1 arg");
    if (const proto::ProtoObject* refused = refuseReservedClassName(rt, ctx, a[0]))
        return refused;
    return makeSubclass(rt, ctx, r, a[0]);
}

// superClass subclass: #Name instanceVariableNames: 'a b c'
//   → same as subclass:, plus the instance-variable names string is accepted.
//
// Instance variables in protoST are plain attributes resolved by symbol on
// `self` (STORE_INSTVAR / PUSH_INSTVAR walk the parent chain), so no slot
// layout has to be reserved here. The names are recorded on the class, as the
// textual form records them (S37): `instVarNames` answers them, and the
// methods of the class, which the compiler could not resolve against a class
// built by a message, are resolved against them when installed.
const proto::ProtoObject* prim_Object_subclassIvars(
    STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
    const proto::ProtoObject* const* a, int argc) {
    if (argc != 2)
        throw NativeError(
            "subclass:instanceVariableNames: expects 2 args");
    if (const proto::ProtoObject* refused = refuseReservedClassName(rt, ctx, a[0]))
        return refused;
    // a[1] is the instance-variable-names string; accept any string (incl. '').
    if (a[1] && a[1] != PROTO_NONE && !a[1]->asString(ctx))
        throw NativeError(
            "subclass:instanceVariableNames:: ivar names must be a string");
    const proto::ProtoObject* sub = makeSubclass(rt, ctx, r, a[0], /*bind=*/false);
    TransientPin pinSub(ctx, sub);
    if (a[1] && a[1] != PROTO_NONE)
        declareInstVarNames(rt, ctx, sub, a[1], {}, "subclass:instanceVariableNames:");
    bindClassGlobal(rt, ctx, sub);
    return sub;
}

// --- reflection --------------------------------------------------------------

} // namespace (reopened below)

// Look up `selector` on `recv` and run it with `args`: a user method (a
// block-shaped wrapper carrying __bc_ptr__) runs in a nested engine with self
// bound, a primitive through the registry. Answers nullptr when the receiver
// does not understand the selector. Shared by perform: and the kernel's
// reflective primitives.
const proto::ProtoObject* sendDynamicFrom(STRuntime& rt, proto::ProtoContext* ctx,
                                          const proto::ProtoObject* recv,
                                          const proto::ProtoObject* lookupRoot,
                                          const proto::ProtoString* selector,
                                          const proto::ProtoObject* const* args, int argc,
                                          bool* understood);

const proto::ProtoObject* sendDynamic(STRuntime& rt, proto::ProtoContext* ctx,
                                      const proto::ProtoObject* recv,
                                      const proto::ProtoString* selector,
                                      const proto::ProtoObject* const* args, int argc,
                                      bool* understood) {
    return sendDynamicFrom(rt, ctx, recv, methodHolder(rt.bootstrap(), ctx, recv),
                           selector, args, argc, understood);
}

// sendDynamic with the method looked up on `lookupRoot` rather than on the
// receiver: the Exception protocol answering for a foreign exception
// (exception_prims.cpp) runs Error's methods on a value that does not inherit
// them.
const proto::ProtoObject* sendDynamicFrom(STRuntime& rt, proto::ProtoContext* ctx,
                                          const proto::ProtoObject* recv,
                                          const proto::ProtoObject* lookupRoot,
                                          const proto::ProtoString* selector,
                                          const proto::ProtoObject* const* args, int argc,
                                          bool* understood) {
    if (understood) *understood = false;
    const proto::ProtoObject* method =
        lookupRoot ? lookupRoot->getAttribute(ctx, selector) : nullptr;
    if (!method || method == PROTO_NONE) return nullptr;
    if (const BytecodeModule* sub =
            blockCodeOf(ctx, method->getOwnAttributeDirect(ctx, rt.bootstrap().sym.bcPtr))) {
        if (sub->argCount() != argc + 1)
            throw NativeError("wrong number of arguments for "
                                     + selector->toStdString(ctx));
        // [receiver, args...] on the C++ stack up to 8 arguments (0.10.0;
        // a heap vector per call before). The values are the caller's,
        // rooted where the caller holds them.
        const proto::ProtoObject* inlineArgs[9];
        std::vector<const proto::ProtoObject*> wideArgs;
        const proto::ProtoObject** methodArgs = inlineArgs;
        if (argc > 8) {
            wideArgs.resize(static_cast<size_t>(argc) + 1);
            methodArgs = wideArgs.data();
        }
        methodArgs[0] = recv ? recv : PROTO_NONE;
        for (int i = 0; i < argc; ++i) methodArgs[i + 1] = args[i];
        const proto::ProtoObject* capDict = method->getOwnAttributeDirect(ctx, rt.bootstrap().sym.captured);
        if (capDict == PROTO_NONE) capDict = nullptr;
        if (understood) *understood = true;
        ExecutionEngine eng(rt);
        return eng.runWithArgs(ctx, *sub, recv ? recv : PROTO_NONE, methodArgs,
                               argc + 1, capDict);
    }
    if (const proto::ProtoMethod native = method->asMethod(ctx)) {
        // A primitive, or another runtime's exported method.
        const proto::ProtoArguments positional(args, static_cast<unsigned>(argc));
        if (understood) *understood = true;
        return callMethodCell(native, ctx, recv ? recv : PROTO_NONE, &positional, nullptr);
    }
    return nullptr;
}

namespace {
namespace {
const proto::ProtoString* selectorArg(proto::ProtoContext* ctx, const proto::ProtoObject* sel) {
    const proto::ProtoString* s = sel ? sel->asString(ctx) : nullptr;
    if (!s) throw NativeError("a selector (Symbol) was expected");
    return s->intern(ctx);
}
} // namespace

// A selector that begins with two underscores is private to the runtime
// (LANGUAGE.md section 3.3): the kernel and the primitives send it, but
// reflection does not report it, as `selectors` does not, and perform: does
// not send it -- `__st_send__`, the entry another runtime sends through, is
// one of them.
// The first two characters are read in place (a character is an embedded
// value), so no selector is copied out.
static bool isRuntimePrivateSelector(proto::ProtoContext* ctx, const proto::ProtoString* sel) {
    const proto::ProtoObject* underscore = ctx->fromUnicodeChar('_');
    return sel->getSize(ctx) >= 2 && sel->getAt(ctx, 0) == underscore &&
           sel->getAt(ctx, 1) == underscore;
}

// recv perform: #selector withArguments: anArray
const proto::ProtoObject* prim_Object_performWithArguments(STRuntime& rt, proto::ProtoContext* ctx,
                                                           const proto::ProtoObject* r,
                                                           const proto::ProtoObject* const* a, int argc) {
    if (argc != 2) throw NativeError("perform:withArguments: expects 2 args");
    const proto::ProtoString* sel = selectorArg(ctx, a[0]);
    std::vector<const proto::ProtoObject*> args;
    if (a[1] && a[1] != PROTO_NONE) {
        const proto::ProtoString* dataKey = rt.bootstrap().sym.data;
        const proto::ProtoObject* elems = a[1]->getAttribute(ctx, dataKey);
        const proto::ProtoList* list = elems && elems != PROTO_NONE ? elems->asList(ctx) : nullptr;
        if (!list) throw NativeError("perform:withArguments: expects an Array of arguments");
        for (proto::proto_ulong i = 0; i < list->getSize(ctx); ++i)
            args.push_back(list->getAt(ctx, listIndex(i)));
    }
    bool understood = false;
    const proto::ProtoObject* res = isRuntimePrivateSelector(ctx, sel)
        ? nullptr
        : sendDynamic(rt, ctx, r, sel, args.data(), static_cast<int>(args.size()), &understood);
    // Not understood: doesNotUnderstand:, as a direct send (a user override
    // answers, else a resumable MessageNotUnderstood), as in Pharo.
    if (!understood)
        res = sendDoesNotUnderstand(rt, ctx, r, sel->toStdString(ctx), args.data(),
                                    static_cast<int>(args.size()));
    return res ? res : PROTO_NONE;
}

// recv perform: #selector, perform: #selector with: a1 ... (up to three):
// the arguments are the primitive's own, so no Array is built (0.10.0; these
// were kernel methods building an Array for perform:withArguments:).
const proto::ProtoObject* prim_Object_performWith(STRuntime& rt, proto::ProtoContext* ctx,
                                                  const proto::ProtoObject* r,
                                                  const proto::ProtoObject* const* a, int argc) {
    if (argc < 1) throw NativeError("perform: expects a selector");
    const proto::ProtoString* sel = selectorArg(ctx, a[0]);
    bool understood = false;
    const proto::ProtoObject* res = isRuntimePrivateSelector(ctx, sel)
        ? nullptr
        : sendDynamic(rt, ctx, r, sel, a + 1, argc - 1, &understood);
    if (!understood)
        res = sendDoesNotUnderstand(rt, ctx, r, sel->toStdString(ctx), a + 1, argc - 1);
    return res ? res : PROTO_NONE;
}

// recv respondsTo: #selector → true when a method answers it.
const proto::ProtoObject* prim_Object_respondsTo(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* r,
                                                 const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("respondsTo: expects 1 arg");
    const proto::ProtoString* sel = selectorArg(ctx, a[0]);
    if (isRuntimePrivateSelector(ctx, sel)) return PROTO_FALSE;
    // The lookup a send does: from the receiver's method holder (a class's
    // metaclass, D52).
    const proto::ProtoObject* m = methodHolder(rt.bootstrap(), ctx, r)->getAttribute(ctx, sel);
    if (!m || m == PROTO_NONE) return PROTO_FALSE;
    if (blockCodeOf(ctx, m->getOwnAttributeDirect(ctx, rt.bootstrap().sym.bcPtr)))
        return PROTO_TRUE;
    return m->isMethod(ctx) ? PROTO_TRUE : PROTO_FALSE;
}

// aClass superclass → the next class up the chain, nil for Object.
const proto::ProtoObject* prim_Object_class(STRuntime& rt, proto::ProtoContext* ctx,
                                            const proto::ProtoObject* r,
                                            const proto::ProtoObject* const*, int);

const proto::ProtoObject* prim_Object_superclass(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* r,
                                                 const proto::ProtoObject* const*, int) {
    const proto::ProtoString* nameKey = rt.bootstrap().sym.className;
    if (!r || r == PROTO_NONE) return PROTO_NONE;
    // A metaclass's superclass is its class's superclass's metaclass
    // (B class superclass is A class), and Object class's is Class (D52).
    if (const proto::ProtoObject* sole = r->isInteger(ctx) || r->asString(ctx) ? nullptr
            : r->getOwnAttributeDirect(ctx, rt.bootstrap().sym.soleInstance)) {
        if (sole != PROTO_NONE) {
            const proto::ProtoObject* sup = prim_Object_superclass(rt, ctx, sole, nullptr, 0);
            return (sup && sup != PROTO_NONE) ? prim_Object_class(rt, ctx, sup, nullptr, 0)
                                              : rt.bootstrap().classProto;
        }
    }
    for (const proto::ProtoObject* p = r->getFirstParent(ctx); p && p != PROTO_NONE;
         p = p->getFirstParent(ctx)) {
        const proto::ProtoObject* n = p->getOwnAttributeDirect(ctx, nameKey);
        if (n && n != PROTO_NONE) return p;
    }
    return PROTO_NONE;
}

// Whether `r`, a receiver the generic shallowCopy answered unchanged (an
// immutable object or a non-object), is a value: an object whose first
// parent owns the value-class mark (S56). A class or a metaclass is mutable,
// so the caller never asks about one.
static bool isValueReceiver(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r) {
    if (!r || r == PROTO_NONE || r == PROTO_TRUE || r == PROTO_FALSE) return false;
    if (r->isInteger(ctx) || r->isFloat(ctx) || r->asString(ctx)) return false;
    const proto::ProtoObject* parent = r->getFirstParent(ctx);
    if (!parent || parent == PROTO_NONE) return false;
    return ownsValueClassMark(rt, ctx, parent);
}

// recv shallowCopy → a new instance of the same class holding the same
// instance-variable values. Values (numbers, strings, nil, booleans) answer
// themselves. Collections copy their element storage attribute, which is an
// immutable protoCore list, so the copy and the original evolve independently.
//
// A class is copied as Pharo copies one: the copy gets a metaclass of its own
// with the original's class-side methods and class-instance variables (D52),
// so the two classes' class sides evolve independently and `copy class
// soleInstance` is the copy.
//
// A value or a kernel object born immutable has no mutable copy: the
// primitive answers it itself (S56, S59). An instance-side super send
// reaches it past the class's own copies: past a value's generated
// shallowCopy (V5, §5.6), and from a program's extension method past the
// kernel's shallowCopy of an Association, an Interval, a NumericInterval or
// a value collection. Two reads decide it. The first is the one S56 already
// paid on every copy: the value-class mark of the receiver's first parent,
// which a value class and those kernel classes own (ValueClass.h); an
// ordinary object stops there. The second asks protoCore about the cell
// itself (receiverIsWritable, the state primitives' probe), so a mutable
// instance of such a class (made by newChild, D81, or an instance of a class
// copy) keeps its ordinary copy. The probe publishes a state on a mutable
// cell, so it runs only behind the mark. A class object is excluded
// first: a value subclass's first parent is a value class too. A literal
// Array (D76) keeps its writable copy: Array owns no mark.
const proto::ProtoObject* prim_Object_shallowCopy(STRuntime& rt, proto::ProtoContext* ctx,
                                                  const proto::ProtoObject* r,
                                                  const proto::ProtoObject* const*, int) {
    if (!r || r == PROTO_NONE || r == PROTO_TRUE || r == PROTO_FALSE) return r;
    if (r->isInteger(ctx) || r->isFloat(ctx) || r->asString(ctx)) return r;
    const proto::ProtoObject* parent = r->getFirstParent(ctx);
    if (!parent || parent == PROTO_NONE) return r;
    const Bootstrap& b = rt.bootstrap();
    const proto::ProtoObject* meta = r->getOwnAttributeDirect(ctx, b.sym.metaclass);
    const bool isClass = meta && meta != PROTO_NONE && !isMetaclass(b, ctx, r);
    if (!isClass && ownsValueOrKernelValueMark(rt, ctx, parent) && !receiverIsWritable(rt, ctx, r))
        return r;
    const proto::ProtoObject* copy = parent->newChild(ctx, /*isMutable=*/true);
    TransientPin pinCopy(ctx, copy);
    struct Sink { const proto::ProtoObject* copy; const proto::ProtoString* skip; };
    Sink sink{copy, isClass ? b.sym.metaclass : nullptr};
    r->processOwnAttributes(ctx, &sink,
        [](proto::ProtoContext* c, void* self, const proto::ProtoString* key,
           const proto::ProtoObject* value) {
            auto* s = static_cast<Sink*>(self);
            if (key != s->skip) s->copy->setAttribute(c, key, value);
        });
    if (isClass) giveOwnMetaclass(rt, ctx, r, copy);
    return copy;
}

// recv identityHash → a SmallInteger fixed for the object's lifetime.
const proto::ProtoObject* prim_Object_identityHash(STRuntime&, proto::ProtoContext* ctx,
                                                   const proto::ProtoObject* r,
                                                   const proto::ProtoObject* const*, int) {
    const auto bits = reinterpret_cast<std::uintptr_t>(r);
    return ctx->fromLong(static_cast<long long>((bits >> 4) & ((1ULL << 54) - 1)));
}

// recv hash → consistent with =: numbers by value (1 hash = 1.0 hash), strings
// and symbols by content, every other object by identity.
//
// The hash of a number is CPython's numeric hash (R3; Python's "Hashing of
// numeric types", sys.hash_info): with P = 2^61 - 1, a prime, a rational
// value x = m / n hashes to sign(x) * (|m| * n^-1 mod P), so equal values of
// any kind -- Integer, LargeInteger, Float, and in the kernel Fraction and
// Decimal, which compute the same function -- hash alike, and alike to
// Python, which ProtoBase relies on. The infinities hash to +-314159, a value
// whose denominator is a multiple of P (no inverse) to +-314159 as well, and
// a hash of -1 becomes -2. A NaN equals nothing, so it hashes by identity, as
// in Python 3.10 and later. The hash is shared by `hash` and the hashed
// collections' key hash (stKeyHash).
namespace {
constexpr int           kHashBits    = 61;
constexpr std::uint64_t kHashModulus = (std::uint64_t{1} << kHashBits) - 1;
constexpr long long     kHashInf     = 314159;

long long finishHash(std::uint64_t magnitude, bool negative) {
    const long long h = negative ? -static_cast<long long>(magnitude)
                                 : static_cast<long long>(magnitude);
    return h == -1 ? -2 : h;
}

// CPython's _Py_HashDouble for a finite double: the mantissa is consumed 28
// bits at a time, reducing modulo P, and the binary exponent becomes a
// rotation (2^61 = 1 mod P, so multiplying by 2^e is rotating by e mod 61).
long long hashFiniteDouble(double v) {
    int e = 0;
    double m = std::frexp(v, &e);
    const bool negative = m < 0;
    if (negative) m = -m;
    std::uint64_t x = 0;
    while (m != 0.0) {
        x = ((x << 28) & kHashModulus) | (x >> (kHashBits - 28));
        m *= 268435456.0;   // 2^28
        e -= 28;
        const auto y = static_cast<std::uint64_t>(m);
        m -= static_cast<double>(y);
        x += y;
        if (x >= kHashModulus) x -= kHashModulus;
    }
    e = e >= 0 ? e % kHashBits : kHashBits - 1 - ((-1 - e) % kHashBits);
    x = ((x << e) & kHashModulus) | (x >> (kHashBits - e));
    return finishHash(x, negative);
}

// The value of an Integer when it fits a machine word: a SmallInteger
// always, a LargeInteger below 2^63 in magnitude (protoCore's asLong reads it
// without allocating, and throws for a larger one).
bool integerWord(proto::ProtoContext* ctx, const proto::ProtoObject* r, long long& out) {
    if (proto::isSmallInt(r)) { out = r->asLong(ctx); return true; }
    try {
        out = r->asLong(ctx);
        return true;
    } catch (...) {
        return false;
    }
}

// |r| modulo P for an Integer r, and its sign. Allocates only for an integer
// that does not fit a word.
std::uint64_t hashResidue(proto::ProtoContext* ctx, const proto::ProtoObject* r, bool& negative) {
    long long v = 0;
    if (integerWord(ctx, r, v)) {
        negative = v < 0;
        const std::uint64_t mag = negative ? std::uint64_t{0} - static_cast<std::uint64_t>(v)
                                           : static_cast<std::uint64_t>(v);
        return mag % kHashModulus;
    }
    negative = r->integerSign(ctx) < 0;
    const proto::ProtoObject* magnitude = r->abs(ctx);
    TransientPin pinMagnitude(ctx, magnitude);
    const proto::ProtoObject* residue =
        magnitude->modulo(ctx, ctx->fromLong(static_cast<long long>(kHashModulus)));
    return static_cast<std::uint64_t>(residue->asLong(ctx));
}

// a * b modulo P for a, b < P: 2^61 = 1 modulo P, so the 122-bit product
// folds into its low 61 bits plus the rest.
std::uint64_t mulModP(std::uint64_t a, std::uint64_t b) {
#if defined(__SIZEOF_INT128__)
    const unsigned __int128 prod = static_cast<unsigned __int128>(a) * b;
    std::uint64_t r = static_cast<std::uint64_t>(prod & kHashModulus)
                    + static_cast<std::uint64_t>(prod >> kHashBits);
    if (r >= kHashModulus) r -= kHashModulus;
    return r;
#else
    std::uint64_t r = 0;
    while (b) {
        if (b & 1) { r += a; if (r >= kHashModulus) r -= kHashModulus; }
        a += a; if (a >= kHashModulus) a -= kHashModulus;
        b >>= 1;
    }
    return r;
#endif
}

// x^-1 modulo P for 0 < x < P: x^(P - 2), P being prime.
std::uint64_t inverseModP(std::uint64_t x) {
    std::uint64_t result = 1, base = x, e = kHashModulus - 2;
    while (e) {
        if (e & 1) result = mulModP(result, base);
        base = mulModP(base, base);
        e >>= 1;
    }
    return result;
}
} // namespace

long long numericHashImpl(proto::ProtoContext* ctx, const proto::ProtoObject* r) {
    if (r->isFloat(ctx)) {
        const double d = r->asDouble(ctx);
        if (std::isnan(d)) {
            const auto bits = reinterpret_cast<std::uintptr_t>(r);
            return static_cast<long long>((bits >> 4) & ((1ULL << 54) - 1));
        }
        if (std::isinf(d)) return d > 0 ? kHashInf : -kHashInf;
        return hashFiniteDouble(d);
    }
    if (proto::isSmallInt(r)) {
        const long long v = r->asLong(ctx);
        // |v| < 2^54 < P: the value is its own residue.
        return finishHash(static_cast<std::uint64_t>(v < 0 ? -v : v), v < 0);
    }
    // A LargeInteger: |v| mod P, on a machine word when it fits one.
    bool negative = false;
    const std::uint64_t residue = hashResidue(ctx, r, negative);
    return finishHash(residue, negative);
}

// aNumerator __hashOver: aDenominator → CPython's hash of the rational
// aNumerator / aDenominator (aDenominator > 0, the two coprime): |numerator| *
// denominator^-1 modulo P with the numerator's sign, +-314159 when the
// denominator is a multiple of P, -1 becoming -2. Fraction >> hash; computed
// on machine words, so only a result beyond the SmallInteger range allocates.
const proto::ProtoObject* prim_Integer_hashOver(STRuntime&, proto::ProtoContext* ctx,
                                               const proto::ProtoObject* r,
                                               const proto::ProtoObject* const* a, int argc) {
    if (argc != 1 || !r || !r->isInteger(ctx) || !a[0] || !a[0]->isInteger(ctx)
        || a[0]->integerSign(ctx) <= 0)
        throw NativeError("__hashOver: expects an Integer receiver and a positive Integer");
    bool negative = false, ignored = false;
    const std::uint64_t num = hashResidue(ctx, r, negative);
    const std::uint64_t den = hashResidue(ctx, a[0], ignored);
    const std::uint64_t h = den == 0 ? static_cast<std::uint64_t>(kHashInf)
                                     : mulModP(num, inverseModP(den));
    return ctx->fromLong(finishHash(h, negative));
}

namespace {
// x's `hash` modulo P, in [0, P): a number's numeric hash computed here, on
// machine words; any other object's `hash` sent (a user override answers),
// then reduced. Equal to `x hash \\ P` in Smalltalk.
std::uint64_t hashModP(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* x) {
    long long h = 0;
    bool negative = false;
    std::uint64_t mag = 0;
    if (x && x != PROTO_NONE && (x->isInteger(ctx) || x->isFloat(ctx))) {
        h = numericHashImpl(ctx, x);
    } else {
        bool understood = false;
        const proto::ProtoObject* hv = sendDynamic(
            rt, ctx, x, rt.bootstrap().sym.hash, nullptr, 0, &understood);
        if (!understood || !hv || !hv->isInteger(ctx))
            throw NativeError("__hashMix: a hash method must answer an Integer");
        if (!integerWord(ctx, hv, h)) {
            mag = hashResidue(ctx, hv, negative);
            return negative && mag != 0 ? kHashModulus - mag : mag;
        }
    }
    negative = h < 0;
    mag = (negative ? std::uint64_t{0} - static_cast<std::uint64_t>(h)
                    : static_cast<std::uint64_t>(h)) % kHashModulus;
    return negative && mag != 0 ? kHashModulus - mag : mag;
}
} // namespace

// a __hashMix: b → (a hash * 1000003 + b hash) \\ P, P = 2^61 - 1: the
// combined hash of the kernel's composite values (Point, Association,
// SequenceableCollection, MessagePackMap). An accumulated hash h, already in
// [0, P), is its own hash, so `h __hashMix: e` folds one more element. The
// numeric hashes are computed natively, so a Float or Fraction coordinate
// costs no LargeInteger (R3, review round 2); only a result beyond the
// SmallInteger range is boxed.
const proto::ProtoObject* prim_Object_hashMix(STRuntime& rt, proto::ProtoContext* ctx,
                                              const proto::ProtoObject* r,
                                              const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("__hashMix: expects 1 arg");
    const std::uint64_t hr = hashModP(rt, ctx, r);
    const std::uint64_t ha = hashModP(rt, ctx, a[0]);
    std::uint64_t h = mulModP(hr, 1000003) + ha;
    if (h >= kHashModulus) h -= kHashModulus;
    return ctx->fromLong(static_cast<long long>(h));
}

const proto::ProtoObject* prim_Object_hash(STRuntime& rt, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* r,
                                           const proto::ProtoObject* const* a, int argc) {
    if (!r || r == PROTO_NONE) return ctx->fromLong(0);
    if (r == PROTO_TRUE) return ctx->fromLong(1);
    if (r == PROTO_FALSE) return ctx->fromLong(2);
    if (r->isFloat(ctx) || r->isInteger(ctx)) return ctx->fromLong(numericHashImpl(ctx, r));
    if (const proto::ProtoString* s = r->asString(ctx))
        return ctx->fromLong(static_cast<long long>(
            std::hash<std::string>{}(s->toStdString(ctx)) & ((1ULL << 54) - 1)));
    return prim_Object_identityHash(rt, ctx, r, a, argc);
}

// Nesting depth of printOn: on this thread: a collection that contains itself
// would otherwise recurse without end. The kernel stops at a fixed depth.
namespace { thread_local int t_printDepth = 0; }

const proto::ProtoObject* prim_Object_printEnter(STRuntime&, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject*,
                                                 const proto::ProtoObject* const*, int) {
    return ctx->fromLong(++t_printDepth);
}

const proto::ProtoObject* prim_Object_printExit(STRuntime&, proto::ProtoContext*,
                                                const proto::ProtoObject* r,
                                                const proto::ProtoObject* const*, int) {
    if (t_printDepth > 0) --t_printDepth;
    return r;
}

// recv __stdout: aString — write the text to standard output as is (the
// kernel's printNl / displayNl / Transcript build on it).
const proto::ProtoObject* prim_Object_stdout(STRuntime&, proto::ProtoContext* ctx,
                                             const proto::ProtoObject* r,
                                             const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("__stdout: expects 1 arg");
    const proto::ProtoString* s = a[0] ? a[0]->asString(ctx) : nullptr;
    if (!s) throw NativeError("__stdout: expects a String");
    const std::string text = s->toStdString(ctx);
    std::fwrite(text.data(), 1, text.size(), stdout);
    if (!text.empty() && text.back() == '\n') std::fflush(stdout);
    return r;
}

// The globals namespace, for Smalltalk at: / at:put: / includesKey: (kernel).
namespace {
const proto::ProtoString* globalKey(proto::ProtoContext* ctx, const proto::ProtoObject* k) {
    const proto::ProtoString* s = k ? k->asString(ctx) : nullptr;
    if (!s) throw NativeError("a global name (Symbol) was expected");
    return s->intern(ctx);
}
} // namespace

const proto::ProtoObject* prim_Object_globalIncludes(STRuntime& rt, proto::ProtoContext* ctx,
                                                     const proto::ProtoObject*,
                                                     const proto::ProtoObject* const* a, int) {
    return rt.globals()->hasOwnAttribute(ctx, globalKey(ctx, a[0])) == PROTO_TRUE
        ? PROTO_TRUE : PROTO_FALSE;
}

const proto::ProtoObject* prim_Object_globalAt(STRuntime& rt, proto::ProtoContext* ctx,
                                               const proto::ProtoObject*,
                                               const proto::ProtoObject* const* a, int) {
    const proto::ProtoString* key = globalKey(ctx, a[0]);
    if (rt.globals()->hasOwnAttribute(ctx, key) != PROTO_TRUE) return PROTO_NONE;
    return rt.globals()->getAttribute(ctx, key);
}

const proto::ProtoObject* prim_Object_globalAtPut(STRuntime& rt, proto::ProtoContext* ctx,
                                                  const proto::ProtoObject*,
                                                  const proto::ProtoObject* const* a, int) {
    const proto::ProtoString* key = globalKey(ctx, a[0]);
    // Smalltalk at: #UnsetConstantError put: x is refused (spec §6.9).
    if (const proto::ProtoObject* refused = refuseReservedGlobalStore(rt, ctx, key, a[1]))
        return refused;
    rt.globals()->setAttribute(ctx, key, a[1]);
    return a[1];
}

// recv class → the receiver's class.
//
// Classes are prototypes that carry their name as an OWN `__class_name__`;
// an instance's class is the nearest such prototype on its chain. Tagged and
// primitive values map to their bootstrap prototypes (protoCore routes each
// kind to one). A class answers its metaclass: one object per class, created
// on first use and kept on the class, that prints as "<Name> class" and
// answers the class as `soleInstance`.
namespace {

// D52: a class's metaclass, or `Metaclass` for a metaclass -- the object it
// owns as `__metaclass__` (created with the class; ensureMetaclass covers an
// object stamped with a class name some other way).
const proto::ProtoObject* metaclassOf(STRuntime& rt, proto::ProtoContext* ctx,
                                      const proto::ProtoObject* cls) {
    const proto::ProtoObject* meta = cls->getOwnAttributeDirect(ctx, rt.bootstrap().sym.metaclass);
    if (meta && meta != PROTO_NONE) return meta;
    return ensureMetaclass(rt.bootstrap(), ctx, cls);
}
} // namespace

const proto::ProtoObject* prim_Object_class(STRuntime& rt, proto::ProtoContext* ctx,
                                            const proto::ProtoObject* r,
                                            const proto::ProtoObject* const*, int) {
    const auto& b = rt.bootstrap();
    if (!r || r == PROTO_NONE) return b.nilProto;
    if (r == PROTO_TRUE || r == PROTO_FALSE) return b.booleanProto;
    if (r->isFloat(ctx)) return b.floatProto;
    if (r->isInteger(ctx)) {
        // The tag decides, as it does for dispatch (Bootstrap methodHolder):
        // a SmallInteger is protoCore's immediate, 54 bits with sign.
        return proto::isSmallInt(r) ? b.smallIntegerProto : b.largeIntegerProto;
    }
    if (isCharacterValue(ctx, r)) return b.characterProto;
    if (r->asString(ctx)) {
        // The symbol tag lives on the value itself; asString may answer a
        // different handle, so the tag is read from the receiver.
        return reinterpret_cast<const proto::ProtoString*>(r)->isSymbol()
            ? b.symbolProto : b.stringProto;
    }
    if (r->isByteBuffer(ctx))
        return b.byteArrayProto;
    const proto::ProtoString* nameKey = b.sym.className;
    const proto::ProtoObject* own = r->getOwnAttributeDirect(ctx, nameKey);
    if (own && own != PROTO_NONE) return metaclassOf(rt, ctx, r);
    for (const proto::ProtoObject* p = r->getFirstParent(ctx); p && p != PROTO_NONE;
         p = p->getFirstParent(ctx)) {
        const proto::ProtoObject* name = p->getOwnAttributeDirect(ctx, nameKey);
        if (name && name != PROTO_NONE) return p;
    }
    return b.objectProto;
}

// aClass name → its name as a String ("Counter", "Counter class").
const proto::ProtoObject* prim_Object_name(STRuntime& rt, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* r,
                                           const proto::ProtoObject* const*, int) {
    const proto::ProtoObject* own =
        r ? r->getOwnAttributeDirect(ctx, rt.bootstrap().sym.className) : nullptr;
    if (!own || own == PROTO_NONE)
        throw NativeError("doesNotUnderstand: name (the receiver is not a class)");
    return own;
}

// anActor __wrappedObject → the object the actor proxy wraps (answered by the
// proxy itself; used to print an actor without messaging it).
const proto::ProtoObject* prim_Actor_wrappedObject(STRuntime& rt, proto::ProtoContext* ctx,
                                                   const proto::ProtoObject* r,
                                                   const proto::ProtoObject* const*, int) {
    const proto::ProtoObject* w = r ? r->getOwnAttributeDirect(ctx, rt.bootstrap().sym.wrapped) : nullptr;
    return (w && w != PROTO_NONE) ? w : r;
}

// aSuperclass __subclassNamed: aName → the class a plain class declaration
// defines. When a class of that name already exists with the same superclass
// it is answered again, so re-declaring a class (a REPL session, a file
// loaded twice) keeps its methods, class variables and instances, as in
// Pharo; otherwise a new child of the superclass.
const proto::ProtoObject* prim_Object_subclassNamed(STRuntime& rt, proto::ProtoContext* ctx,
                                                    const proto::ProtoObject* r,
                                                    const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("__subclassNamed: expects 1 arg");
    if (const proto::ProtoObject* refused = refuseReservedClassName(rt, ctx, a[0]))
        return refused;
    refuseClassCreation(rt, ctx, r, a[0], DeclaredKind::Mutable, nullptr);
    const proto::ProtoString* name = a[0] ? a[0]->asString(ctx) : nullptr;
    if (name) {
        const proto::ProtoObject* g = rt.globals();
        const proto::ProtoObject* existing = g
            ? g->getAttribute(ctx, proto::ProtoString::createSymbol(ctx, name->toStdString(ctx).c_str()))
            : nullptr;
        // Only a class that user code declared is reused: re-declaring a
        // kernel or built-in class name (Point, Date, ...) defines a new
        // class instead of merging into the kernel's.
        const proto::ProtoString* userKey = proto::ProtoString::createSymbol(ctx, "__user_class__");
        if (existing && existing != PROTO_NONE && !existing->isInteger(ctx) && !existing->asString(ctx)
            && existing->getOwnAttributeDirect(ctx, userKey) == PROTO_TRUE
            && existing->getFirstParent(ctx) == r)
            return existing;
    }
    const proto::ProtoObject* cls = const_cast<proto::ProtoObject*>(r)->newChild(ctx, /*isMutable=*/true);
    TransientPin pinCls(ctx, cls);
    const proto::ProtoObject* g = rt.globals();
    if (g && g->getOwnAttributeDirect(ctx, proto::ProtoString::createSymbol(ctx, "__kernel_loaded__")) == PROTO_TRUE) {
        const_cast<proto::ProtoObject*>(cls)->setAttribute(
            ctx, proto::ProtoString::createSymbol(ctx, "__user_class__"), PROTO_TRUE);
    }
    markUserDeclared(rt, ctx, cls);
    // D52: the new object is a class from the start -- named, with its
    // metaclass -- so the class protocol the declaration sends next
    // (__setClassName:, __setInstVarNames:, ...) reaches it.
    if (name) {
        const_cast<proto::ProtoObject*>(cls)->setAttribute(ctx, rt.bootstrap().sym.className,
                                                           name->asObject(ctx));
        ensureMetaclass(rt.bootstrap(), ctx, cls);
    }
    return cls;
}

// ------------------------------------------------------------ value classes
//
// Explicit-state spec §5.1, plan decision D-a. A value class is built by the
// class-creation paths above, with DeclaredKind::Value (so V3 does not refuse
// a value subclass of a value class, and V20 refuses a mutable class of the
// name), then declared by declareValue: the declaration checks (V1, V2, V7,
// V18), the instance-variable names (every field, non-derived first), and the
// value records (ValueClass.h). The class is bound only once it is declared,
// so a refused declaration binds nothing.

namespace {
// The names of a declaration argument: a String (or nil for none).
std::vector<std::string> declaredNames(STRuntime& rt, proto::ProtoContext* ctx,
                                       const proto::ProtoObject* arg, std::string_view selector,
                                       std::string_view clause) {
    if (!arg || arg == PROTO_NONE) return {};
    const proto::ProtoString* str = arg->asString(ctx);
    if (!str)
        throw ClassedErrorSignal("Error", std::string(selector) + " expects a String for "
                                          + std::string(clause) + ", not " + formatValue(rt, ctx, arg));
    return splitNames(str->toStdString(ctx));
}

void declareValue(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                  const proto::ProtoObject* superCls, const proto::ProtoObject* fieldsArg,
                  const proto::ProtoObject* derivedArg, std::string_view selector) {
    const std::vector<std::string> fields =
        declaredNames(rt, ctx, fieldsArg, selector, "instanceVariableNames:");
    const std::vector<std::string> derived = declaredNames(rt, ctx, derivedArg, selector, "derivedNames:");
    checkValueDeclaration(rt, ctx, cls, superCls, fields, derived);
    std::string names;
    for (const std::vector<std::string>* list : {&fields, &derived})
        for (const std::string& n : *list) {
            if (!names.empty()) names += ' ';
            names += n;
        }
    const proto::ProtoObject* namesObj = ctx->fromUTF8String(names.c_str());
    TransientPin pinNames(ctx, namesObj);
    declareInstVarNames(rt, ctx, cls, namesObj, {}, selector, DeclaredKind::Value);
    declareValueClass(rt, ctx, cls, fields, derived);
}

// A class that __valueSubclassNamed: or __valueSubclass:uses: built for a
// textual declaration is pending: it owns the value-class mark as false
// (ValueClass.h), which __declareValueClass:fields:derived: turns to true.
// The declaration may make only such a class, or a class that is already a
// value class (a redeclaration), a value class. An existing mutable class,
// which may have mutable instances, is never converted (final review of
// 0.20.0, A M2), and a pending class makes no instance and is no parent
// before its declaration (S58), so none exists to convert.

// The message forms: `superCls valueSubclass: #Name [instanceVariableNames: f]
// [derivedNames: d] [uses: m]`.
const proto::ProtoObject* makeValueClass(STRuntime& rt, proto::ProtoContext* ctx,
                                         const proto::ProtoObject* superCls,
                                         const proto::ProtoObject* nameArg,
                                         const proto::ProtoObject* fieldsArg,
                                         const proto::ProtoObject* derivedArg,
                                         const proto::ProtoObject* mixinColl, bool withMixins,
                                         std::string_view selector) {
    if (const proto::ProtoObject* refused = refuseReservedClassName(rt, ctx, nameArg))
        return refused;
    const proto::ProtoObject* sub =
        withMixins ? makeSubclassWithMixins(rt, ctx, superCls, nameArg, mixinColl, /*bind=*/false,
                                            DeclaredKind::Value)
                   : makeSubclass(rt, ctx, superCls, nameArg, /*bind=*/false, DeclaredKind::Value);
    TransientPin pinSub(ctx, sub);
    declareValue(rt, ctx, sub, superCls, fieldsArg, derivedArg, selector);
    bindClassGlobal(rt, ctx, sub);
    return sub;
}
} // namespace

// superClass valueSubclass: #Name
const proto::ProtoObject* prim_Behavior_valueSubclass(STRuntime& rt, proto::ProtoContext* ctx,
                                                      const proto::ProtoObject* r,
                                                      const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("valueSubclass: expects 1 arg");
    return makeValueClass(rt, ctx, r, a[0], nullptr, nullptr, nullptr, false, "valueSubclass:");
}

// superClass valueSubclass: #Name instanceVariableNames: 'x y'
const proto::ProtoObject* prim_Behavior_valueSubclassIvars(STRuntime& rt, proto::ProtoContext* ctx,
                                                           const proto::ProtoObject* r,
                                                           const proto::ProtoObject* const* a,
                                                           int argc) {
    if (argc != 2) throw NativeError("valueSubclass:instanceVariableNames: expects 2 args");
    return makeValueClass(rt, ctx, r, a[0], a[1], nullptr, nullptr, false,
                          "valueSubclass:instanceVariableNames:");
}

// superClass valueSubclass: #Name instanceVariableNames: 'w h' derivedNames: 'area'
const proto::ProtoObject* prim_Behavior_valueSubclassIvarsDerived(STRuntime& rt,
                                                                  proto::ProtoContext* ctx,
                                                                  const proto::ProtoObject* r,
                                                                  const proto::ProtoObject* const* a,
                                                                  int argc) {
    if (argc != 3)
        throw NativeError("valueSubclass:instanceVariableNames:derivedNames: expects 3 args");
    return makeValueClass(rt, ctx, r, a[0], a[1], a[2], nullptr, false,
                          "valueSubclass:instanceVariableNames:derivedNames:");
}

// superClass valueSubclass: #Name instanceVariableNames: 'x' uses: { Mixin }
const proto::ProtoObject* prim_Behavior_valueSubclassIvarsUses(STRuntime& rt, proto::ProtoContext* ctx,
                                                               const proto::ProtoObject* r,
                                                               const proto::ProtoObject* const* a,
                                                               int argc) {
    if (argc != 3) throw NativeError("valueSubclass:instanceVariableNames:uses: expects 3 args");
    return makeValueClass(rt, ctx, r, a[0], a[1], nullptr, a[2], true,
                          "valueSubclass:instanceVariableNames:uses:");
}

// aSuperclass __valueSubclassNamed: aName   (compiler-emitted)
//   The class a textual valueSubclass: declaration without uses: builds,
//   unbound: the value class of that name and superclass when one exists (a
//   REPL session, a file loaded twice), as __subclassNamed: reuses a class,
//   else a new child of the superclass. The declaration follows with
//   __declareValueClass:fields:derived:.
const proto::ProtoObject* prim_Behavior_valueSubclassNamed(STRuntime& rt, proto::ProtoContext* ctx,
                                                           const proto::ProtoObject* r,
                                                           const proto::ProtoObject* const* a,
                                                           int argc) {
    if (argc != 1) throw NativeError("__valueSubclassNamed: expects 1 arg");
    if (const proto::ProtoObject* refused = refuseReservedClassName(rt, ctx, a[0]))
        return refused;
    const proto::ProtoString* name = a[0] ? a[0]->asString(ctx) : nullptr;
    if (!name) throw NativeError("__valueSubclassNamed: the class name must be a Symbol or String");
    const proto::ProtoObject* g = rt.globals();
    const proto::ProtoObject* existing =
        g ? g->getAttribute(ctx, proto::ProtoString::createSymbol(ctx, name->toStdString(ctx).c_str()))
          : nullptr;
    const proto::ProtoString* userKey = proto::ProtoString::createSymbol(ctx, "__user_class__");
    if (existing && existing != PROTO_NONE && !existing->isInteger(ctx) && !existing->asString(ctx)
        && existing->getOwnAttributeDirect(ctx, userKey) == PROTO_TRUE
        && existing->getOwnAttributeDirect(ctx, proto::ProtoString::createSymbol(ctx, "__value_class__"))
               == PROTO_TRUE
        && firstParentPastValueProtocol(ctx, existing) == r)
        return existing;
    const proto::ProtoObject* cls = makeSubclass(rt, ctx, r, a[0], /*bind=*/false, DeclaredKind::Value);
    TransientPin pinCls(ctx, cls);
    if (g && g->getOwnAttributeDirect(ctx, proto::ProtoString::createSymbol(ctx, "__kernel_loaded__"))
                 == PROTO_TRUE)
        cls->setAttribute(ctx, userKey, PROTO_TRUE);
    markPendingValueClass(rt, ctx, cls);
    return cls;
}

// aSuperclass __valueSubclass: #Name uses: aCollection   (compiler-emitted)
//   The class a textual valueSubclass: declaration with uses: builds, unbound.
const proto::ProtoObject* prim_Behavior_valueSubclassUses(STRuntime& rt, proto::ProtoContext* ctx,
                                                          const proto::ProtoObject* r,
                                                          const proto::ProtoObject* const* a,
                                                          int argc) {
    if (argc != 2) throw NativeError("__valueSubclass:uses: expects 2 args");
    if (const proto::ProtoObject* refused = refuseReservedClassName(rt, ctx, a[0]))
        return refused;
    const proto::ProtoObject* cls = makeSubclassWithMixins(rt, ctx, r, a[0], a[1], /*bind=*/false, DeclaredKind::Value);
    if (cls && cls != PROTO_NONE && proto::ProtoObject::isCellPointer(cls) && !cls->isInteger(ctx)) {
        TransientPin pinCls(ctx, cls);
        markPendingValueClass(rt, ctx, cls);
    }
    return cls;
}

// aClass __declareValueClass: aSuperclass fields: 'x y' derived: 'area'
//   (compiler-emitted) declares the class a textual valueSubclass: built
//   (plan decision D-a). `aSuperclass` is the superclass of the declaration,
//   a parent of the receiver (the checks of V1 and V2 tell it apart from the
//   mixins). Answers the class.
const proto::ProtoObject* prim_Behavior_declareValueClass(STRuntime& rt, proto::ProtoContext* ctx,
                                                          const proto::ProtoObject* r,
                                                          const proto::ProtoObject* const* a,
                                                          int argc) {
    static const char* const kSelector = "__declareValueClass:fields:derived:";
    if (argc != 3) throw NativeError(std::string(kSelector) + " expects 3 args");
    if (!a[0] || a[0] == PROTO_NONE || a[0]->isInteger(ctx) || a[0]->asString(ctx)
        || r->hasParent(ctx, a[0]) == 0)
        throw NativeError(std::string(kSelector) + ": the superclass is not a parent of the receiver");
    const bool pending = isPendingValueClass(rt, ctx, r);
    const bool redeclared =
        r->getOwnAttributeDirect(ctx, proto::ProtoString::createSymbol(ctx, "__value_class__")) == PROTO_TRUE;
    if (!pending && !redeclared)
        throw NativeError(std::string(kSelector) + ": the receiver was not built by a value-class declaration");
    // declareValueClass sets the mark to true: the class is no longer pending.
    declareValue(rt, ctx, r, a[0], a[1], a[2], kSelector);
    return r;
}

// aClass isValueClass → whether aClass is a value class (addendum A12).
const proto::ProtoObject* prim_Behavior_isValueClass(STRuntime& rt, proto::ProtoContext* ctx,
                                                     const proto::ProtoObject* r,
                                                     const proto::ProtoObject* const*, int) {
    return isValueClass(rt, ctx, r) ? PROTO_TRUE : PROTO_FALSE;
}

// ---------------------------------------------------------------- reflection

namespace {
// An Array whose elements are `data` (the list is pinned by the caller).
const proto::ProtoObject* makeArrayFromList(STRuntime& rt, proto::ProtoContext* ctx,
                                            const proto::ProtoList* data) {
    const proto::ProtoObject* arr = rt.bootstrap().arrayProto->newChild(ctx, /*isMutable=*/true);
    TransientPin pinArr(ctx, arr);
    arr->setAttribute(ctx, rt.bootstrap().sym.data, data->asObject(ctx));
    return arr;
}

bool isMethodValue(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* v) {
    if (!v || v == PROTO_NONE) return false;
    if (v->isMethod(ctx)) return true;   // a primitive, or an exported native method
    if (v->isInteger(ctx) || v->asString(ctx)) return false;
    return blockCodeOf(ctx, v->getOwnAttributeDirect(ctx, rt.bootstrap().sym.bcPtr)) != nullptr;
}

const proto::ProtoString* ivarKey(proto::ProtoContext* ctx, const proto::ProtoObject* name) {
    const proto::ProtoString* s = name ? name->asString(ctx) : nullptr;
    if (!s) throw NativeError("instVarNamed: expects a String or Symbol");
    return proto::ProtoString::createSymbol(ctx, ("_iv_" + s->toStdString(ctx)).c_str());
}
} // namespace

// anObject instVarNamed: aName → the value of that instance variable of the
// receiver (nil when unset); instVarNamed:put: sets it. A constant that is
// unset signals UnsetConstantError (M14) instead, as a compiled read does
// (explicit-state spec §6.2, §11); instVarAt: reaches this check through
// lib/kernel/reflection.st. A class receiver's variables are always plain
// (pre-flight ruling C10).
const proto::ProtoObject* prim_Object_instVarNamed(STRuntime& rt, proto::ProtoContext* ctx,
                                                   const proto::ProtoObject* r,
                                                   const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("instVarNamed: expects 1 arg");
    const proto::ProtoString* key = ivarKey(ctx, a[0]);
    if (!r || r == PROTO_NONE || r->isInteger(ctx) || r->asString(ctx)) return PROTO_NONE;
    const proto::ProtoObject* v = r->hasOwnAttribute(ctx, key) == PROTO_TRUE
        ? r->getAttribute(ctx, key) : nullptr;
    if (v && v != PROTO_NONE) return v;
    const std::string name = a[0]->asString(ctx)->toStdString(ctx);
    if (receiverModifierOf(rt, ctx, r, name, nullptr) == IvarModifier::Constant)
        return signalUnsetConstantError(rt, ctx, r, name);
    return PROTO_NONE;
}

// instVarNamed:put: follows the variable's modifier (explicit-state spec §6.5,
// §11). A plain variable is written. A constant or a write-once variable is
// filled only while it is unset (its own attribute absent or nil, plan
// decision D-c), by a CAS from unset; writing nil while it is unset changes
// nothing. Once set, a constant refuses with M3 and a write-once variable
// with M6, even for an equal value: reflection never replaces a value. An
// atomic variable always refuses with M6. Every refusal, an immutable
// receiver's included, signals ModificationForbidden in place (pre-flight
// ruling C1, as the engine's stores do) and writes nothing. instVarAt:put: reaches
// this through lib/kernel/reflection.st.
const proto::ProtoObject* prim_Object_instVarNamedPut(STRuntime& rt, proto::ProtoContext* ctx,
                                                      const proto::ProtoObject* r,
                                                      const proto::ProtoObject* const* a, int argc) {
    if (argc != 2) throw NativeError("instVarNamed:put: expects 2 args");
    if (!r || r == PROTO_NONE || r->isInteger(ctx) || r->isFloat(ctx) || r->asString(ctx))
        throw NativeError("instVarNamed:put: the receiver has no instance variables");
    const proto::ProtoString* key = ivarKey(ctx, a[0]);
    TransientPin pinKey(ctx, reinterpret_cast<const proto::ProtoObject*>(key));
    const proto::ProtoObject* value = a[1] ? a[1] : PROTO_NONE;
    const std::string name = a[0]->asString(ctx)->toStdString(ctx);
    const IvarModifier mod = receiverModifierOf(rt, ctx, r, name, nullptr);
    auto refuseImmutable = [&] {
        // A value's field gets V13 (spec §11, §12); any other immutable
        // receiver the immutable-receiver text.
        std::string text = valueWriteRefusalText(rt, ctx, r, name);
        if (text.empty())
            text = immutableReceiverText("instVarNamed:put: cannot write", mod, name,
                                         articleAndClassName(rt, ctx, r));
        return signalErrorNamed(rt, ctx, "ModificationForbidden", text);
    };
    if (mod == IvarModifier::Plain) {
        // On an immutable receiver (a block closure, a method) protoCore's
        // setAttribute leaves the receiver unchanged and answers a new
        // object. Dropping that object would lose the write silently;
        // refuse instead.
        const proto::ProtoObject* written = r->setAttribute(ctx, key, value);
        if (written != r) return refuseImmutable();
        return value;
    }
    const std::string owner = articleAndClassName(rt, ctx, r);
    if (mod == IvarModifier::Atomic)
        return signalErrorNamed(rt, ctx, "ModificationForbidden",
                                "instVarNamed:put: cannot write the atomic variable '" + name
                                + "' of " + owner
                                + ": use update:with: or compareAndSet:from:to:");
    const bool constant = mod == IvarModifier::Constant;
    auto isUnset = [&] {
        const proto::ProtoObject* cur = r->getOwnAttributeDirect(ctx, key);
        return !cur || cur == PROTO_NONE;
    };
    auto refuseSet = [&] {
        return signalErrorNamed(rt, ctx, "ModificationForbidden",
            constant
                ? "the constant '" + name + "' of " + owner + " is already set; nothing was written"
                : "instVarNamed:put: cannot replace the write-once variable '" + name + "' of "
                  + owner + "; nothing was written");
    };
    if (value == PROTO_NONE) {
        // nil never sets a constant or a write-once variable.
        if (isUnset()) return PROTO_NONE;
        return refuseSet();
    }
    // Absent first, then an explicit nil (as prim_Atom_cas, S39).
    if (r->setAttributeIfEqual(ctx, key, nullptr, value)
        || r->setAttributeIfEqual(ctx, key, PROTO_NONE, value))
        return value;
    // Neither modifier lets a set variable become unset again, so a CAS that
    // fails on an unset variable met an immutable receiver.
    if (isUnset()) return refuseImmutable();
    return refuseSet();
}

// anObject __rawInstVarNamed: aName   (private; plan decision D-h)
//   The receiver's own attribute for the instance variable aName, or nil when
//   it is unset. Never checks: an unset constant answers nil instead of
//   signalling M14. deepCopy and inspect use it; a program reads with
//   instVarNamed:.
const proto::ProtoObject* prim_Object_rawInstVarNamed(STRuntime&, proto::ProtoContext* ctx,
                                                      const proto::ProtoObject* r,
                                                      const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("__rawInstVarNamed: expects 1 arg");
    const proto::ProtoString* key = ivarKey(ctx, a[0]);
    if (!r || r == PROTO_NONE || r->isInteger(ctx) || r->isFloat(ctx) || r->asString(ctx))
        return PROTO_NONE;
    const proto::ProtoObject* v = r->getOwnAttributeDirect(ctx, key);
    return v ? v : PROTO_NONE;
}

// anObject __copyWithInstVarValues: anArray   (private; plan decision D-h)
//   A shallowCopy of the receiver whose instance variables, in
//   `self class allInstVarNames` order, are replaced by the non-nil elements
//   of anArray in ONE setAttributes, before the copy is visible to anyone
//   (explicit-state spec §11). A nil element leaves the variable as the
//   shallow copy has it, unset included, so no write ever meets a set
//   constant or write-once variable, and an unset constant stays unset.
const proto::ProtoObject* prim_Object_copyWithInstVarValues(STRuntime& rt,
                                                            proto::ProtoContext* ctx,
                                                            const proto::ProtoObject* r,
                                                            const proto::ProtoObject* const* a,
                                                            int argc) {
    if (argc != 1) throw NativeError("__copyWithInstVarValues: expects 1 arg");
    if (!a[0] || !isArrayOrOrdered(rt, ctx, a[0]))
        throw NativeError("__copyWithInstVarValues: expects an Array");
    const proto::ProtoObject* cls = prim_Object_class(rt, ctx, r, nullptr, 0);
    const std::vector<std::string> names = allInstVarNamesOf(rt, ctx, cls);
    const proto::ProtoList* elements = arrayOrOrderedElements(rt, ctx, a[0]);
    const proto::proto_ulong n = elements ? elements->getSize(ctx) : 0;
    if (n != names.size())
        throw NativeError("__copyWithInstVarValues: expects " + std::to_string(names.size())
                          + " values, got " + std::to_string(n));
    // The keys are interned symbols (perennial); the values stay reachable
    // through anArray, which the caller's frame holds.
    std::vector<const proto::ProtoString*> keys;
    std::vector<const proto::ProtoObject*> values;
    for (proto::proto_ulong i = 0; i < n; ++i) {
        const proto::ProtoObject* v = elements->getAt(ctx, listIndex(i));
        if (!v || v == PROTO_NONE) continue;
        keys.push_back(proto::ProtoString::createSymbol(ctx, ("_iv_" + names[i]).c_str()));
        values.push_back(v);
    }
    const proto::ProtoObject* copy = prim_Object_shallowCopy(rt, ctx, r, nullptr, 0);
    // A receiver that is its own copy (an immutable one) is never written
    // after birth: the answer is a new object built through its class's own
    // immutable construction, as the class's deepCopy answers (S56, S59).
    // Reached from Object>>deepCopy by a super send that skips the class's
    // own deepCopy, or sent directly. Only a receiver that is its own copy is
    // asked, so an ordinary copy pays nothing.
    //   - A value (spec §5.8): through its class's constructor.
    //   - The kernel's NumericInterval: as from:to:by: builds it.
    //   - A Fraction, the kernel's or a program subclass's (0.20.2): as
    //     the kernel's arithmetic builds one (__immutableNumerator:denominator:).
    //   - Every other kernel object born immutable (an Association, an
    //     Interval, a value collection) declares no instance variable, so
    //     nothing is replaced and the answer is the receiver itself, below.
    //   - Any other immutable receiver with fields to replace has no such
    //     construction and is refused (ModificationForbidden, below).
    if (copy == r && isValueReceiver(rt, ctx, r)) return copyValueWithFields(rt, ctx, r, keys, values);
    if (copy == r && cls == rt.bootstrap().numericIntervalClass && cls)
        return copyNumericIntervalWithFields(rt, ctx, r, keys, values);
    if (copy == r && isFractionClass(rt, ctx, cls))
        return copyFractionWithFields(rt, ctx, r, keys, values);
    if (keys.empty()) return copy;
    TransientPin pinCopy(ctx, copy);
    if (copy == r || copy->setAttributes(ctx, static_cast<unsigned>(keys.size()), keys.data(),
                                         values.data()) != copy)
        throw ClassedErrorSignal("ModificationForbidden",
                                 "deepCopy cannot write the copy of " + articleAndClassName(rt, ctx, r)
                                 + ": the copy is immutable; nothing was written");
    return copy;
}

// aClass __setInstVarNames: 'a b' records the declared instance-variable
// names on the class (compiler-emitted); __instVarNamesString answers them.
const proto::ProtoObject* prim_Object_setInstVarNames(STRuntime& rt, proto::ProtoContext* ctx,
                                                      const proto::ProtoObject* r,
                                                      const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("__setInstVarNames: expects 1 arg");
    declareInstVarNames(rt, ctx, r, a[0], {}, "__setInstVarNames:");
    return r;
}

namespace {
// Decodes plan decision D-a's `kind:name` words (`kinds`) into the modifiers
// of `declared`, aligned with it; a malformed word, or one naming a variable
// `declared` does not hold, is refused under `selector`.
std::vector<IvarModifier> decodeModifiers(const std::vector<std::string>& declared,
                                          const std::string& kinds, std::string_view selector) {
    std::vector<IvarModifier> modifiers(declared.size(), IvarModifier::Plain);
    for (const std::string& w : splitNames(kinds)) {
        const std::size_t colon = w.find(':');
        IvarModifier m = IvarModifier::Plain;
        if (colon == std::string::npos
            || !parseModifierName(std::string_view(w).substr(0, colon), m))
            throw NativeError(std::string(selector) + ": malformed modifier '" + w + "'");
        const std::string iv = w.substr(colon + 1);
        auto it = std::find(declared.begin(), declared.end(), iv);
        if (it == declared.end())
            throw NativeError(std::string(selector) + ": '" + iv + "' is not among the names");
        modifiers[static_cast<std::size_t>(it - declared.begin())] = m;
    }
    return modifiers;
}
} // namespace

// aClass __setInstVarNames: 'a b c' modifiers: 'constant:b atomic:c' records
// the declared instance variables with their modifiers (compiler-emitted for
// a textual declaration with constantNames:, writeOnceNames: or atomicNames:).
// The second argument is plan decision D-a's encoding: `kind:name` words for
// the non-plain variables, each naming one of the first argument's names.
const proto::ProtoObject* prim_Behavior_setInstVarNamesModifiers(STRuntime& rt, proto::ProtoContext* ctx,
                                                                 const proto::ProtoObject* r,
                                                                 const proto::ProtoObject* const* a,
                                                                 int argc) {
    static const char* const kSelector = "__setInstVarNames:modifiers:";
    if (argc != 2) throw NativeError(std::string(kSelector) + " expects 2 args");
    const proto::ProtoString* names = a[0] ? a[0]->asString(ctx) : nullptr;
    const proto::ProtoString* kinds = a[1] ? a[1]->asString(ctx) : nullptr;
    if (!names || !kinds) throw NativeError(std::string(kSelector) + " expects two Strings");
    const std::vector<IvarModifier> modifiers =
        decodeModifiers(splitNames(names->toStdString(ctx)), kinds->toStdString(ctx), kSelector);
    declareInstVarNames(rt, ctx, r, a[0], modifiers, kSelector);
    return r;
}

// superClass __subclass: #Name instanceVariableNames: 'a b' modifiers: 'atomic:b'
//            uses: aCollection
//   → the textual `uses:` declaration with modifier clauses (compiler-emitted):
//     as subclass:instanceVariableNames:uses:, with the modifiers in D-a's
//     encoding. The variables are declared once, before the class is bound
//     (pre-flight ruling C8; M11 compares them with the class bound under the
//     name).
const proto::ProtoObject* prim_Behavior_subclassModifiersUses(STRuntime& rt, proto::ProtoContext* ctx,
                                                              const proto::ProtoObject* r,
                                                              const proto::ProtoObject* const* a,
                                                              int argc) {
    static const char* const kSelector = "__subclass:instanceVariableNames:modifiers:uses:";
    if (argc != 4) throw NativeError(std::string(kSelector) + " expects 4 args");
    if (const proto::ProtoObject* refused = refuseReservedClassName(rt, ctx, a[0]))
        return refused;
    const proto::ProtoString* names = a[1] ? a[1]->asString(ctx) : nullptr;
    const proto::ProtoString* kinds = a[2] ? a[2]->asString(ctx) : nullptr;
    if (!names || !kinds) throw NativeError(std::string(kSelector) + " expects two Strings");
    const std::vector<IvarModifier> modifiers =
        decodeModifiers(splitNames(names->toStdString(ctx)), kinds->toStdString(ctx), kSelector);
    const proto::ProtoObject* sub = makeSubclassWithMixins(rt, ctx, r, a[0], a[3], /*bind=*/false);
    TransientPin pinSub(ctx, sub);
    declareInstVarNames(rt, ctx, sub, a[1], modifiers, kSelector);
    bindClassGlobal(rt, ctx, sub);
    return sub;
}

// superClass subclass: #Name instanceVariableNames: 'a' constantNames: 'b c'
//            writeOnceNames: 'd' atomicNames: 'e'
//   → the message form of a class declaration with modifiers (explicit-state
//     spec §6.1): as subclass:instanceVariableNames:, with each clause's
//     variables declared with its modifier, in the order of the arguments.
//     Each argument is a String (nil or '' for none); another value signals
//     Error. The class is bound once its variables are declared, so a refused
//     declaration binds nothing.
const proto::ProtoObject* prim_Behavior_subclassModifiers(STRuntime& rt, proto::ProtoContext* ctx,
                                                          const proto::ProtoObject* r,
                                                          const proto::ProtoObject* const* a,
                                                          int argc) {
    static const char* const kSelector =
        "subclass:instanceVariableNames:constantNames:writeOnceNames:atomicNames:";
    static const char* const kClauseNames[4] = {"instanceVariableNames:", "constantNames:",
                                                "writeOnceNames:", "atomicNames:"};
    static const IvarModifier kClauses[4] = {IvarModifier::Plain, IvarModifier::Constant,
                                             IvarModifier::WriteOnce, IvarModifier::Atomic};
    if (argc != 5) throw NativeError(std::string(kSelector) + " expects 5 args");
    if (const proto::ProtoObject* refused = refuseReservedClassName(rt, ctx, a[0]))
        return refused;
    std::string names;
    std::vector<IvarModifier> modifiers;
    for (int k = 0; k < 4; ++k) {
        const proto::ProtoObject* arg = a[1 + k];
        if (!arg || arg == PROTO_NONE) continue;
        const proto::ProtoString* str = arg->asString(ctx);
        if (!str)
            return signalErrorNamed(rt, ctx, "Error",
                std::string(kSelector) + " expects a String for " + kClauseNames[k] + ", not "
                + formatValue(rt, ctx, arg));
        for (const std::string& iv : splitNames(str->toStdString(ctx))) {
            if (!names.empty()) names += ' ';
            names += iv;
            modifiers.push_back(kClauses[k]);
        }
    }
    const proto::ProtoObject* sub = makeSubclass(rt, ctx, r, a[0], /*bind=*/false);
    TransientPin pinSub(ctx, sub);
    const proto::ProtoObject* namesObj = ctx->fromUTF8String(names.c_str());
    TransientPin pinNames(ctx, namesObj);
    declareInstVarNames(rt, ctx, sub, namesObj, modifiers, kSelector);
    bindClassGlobal(rt, ctx, sub);
    return sub;
}

// aClass instVarModifierOf: aName → #plain, #constant, #writeOnce or #atomic:
// the modifier of the instance variable aName of the receiver's instances,
// declared by the class, a superclass or a mixin (explicit-state spec §6.1,
// §11). A name the class does not declare signals Error; the text names the
// receiver as printString's default does, so a class by its bare name
// (pre-flight ruling C7).
const proto::ProtoObject* prim_Behavior_instVarModifierOf(STRuntime& rt, proto::ProtoContext* ctx,
                                                          const proto::ProtoObject* r,
                                                          const proto::ProtoObject* const* a,
                                                          int argc) {
    if (argc != 1) throw NativeError("instVarModifierOf: expects 1 arg");
    const proto::ProtoString* nameStr = a[0] ? a[0]->asString(ctx) : nullptr;
    if (!nameStr)
        throw ClassedErrorSignal("Error",
            "instVarModifierOf: expects a String or Symbol, not " + formatValue(rt, ctx, a[0]));
    const std::string name = nameStr->toStdString(ctx);
    bool declared = false;
    const IvarModifier m = modifierOf(rt, ctx, r, name, &declared);
    if (!declared)
        throw ClassedErrorSignal("Error",
            formatValue(rt, ctx, r) + " has no instance variable '" + name + "'");
    // Spec §11: every field of a value class, non-derived or derived.
    if (isValueClass(rt, ctx, r)) return internName(ctx, "field")->asObject(ctx);
    // A Symbol as `#atomic` reads: an interned name (createSymbol answers a
    // String for a name short enough to be stored inline).
    return internName(ctx, modifierName(m))->asObject(ctx);
}

// aClass __constructConstants: anArray selector: aSymbol   (private)
//   The first step of a generated constructor (explicit-state spec §6.2, plan
//   decision D-d as amended by the Task 6 rulings): the class's constructor
//   method passes its arguments and its own selector, whose keywords name the
//   constants. Answers a new instance with the non-nil arguments written in
//   one write; the method then sends initialize and the check below.
const proto::ProtoObject* prim_Behavior_constructConstants(STRuntime& rt, proto::ProtoContext* ctx,
                                                           const proto::ProtoObject* r,
                                                           const proto::ProtoObject* const* a,
                                                           int argc) {
    if (argc != 2) throw NativeError("__constructConstants:selector: expects 2 args");
    if (!a[1] || !a[1]->asString(ctx))
        throw NativeError("__constructConstants:selector: the selector must be a Symbol");
    return constructWithConstants(rt, ctx, r, a[0], a[1]);
}

// aClass __checkConstantsOf: anInstance after: aSymbol   (private)
//   The end-of-construction check of `new` (plan decision D-e) and of the
//   generated constructor: every constant of the class must be set on
//   anInstance; the first unset one signals M13, an Error, naming aSymbol,
//   and the construction answers nothing (nil). Answers anInstance otherwise.
const proto::ProtoObject* prim_Behavior_checkConstantsOf(STRuntime& rt, proto::ProtoContext* ctx,
                                                         const proto::ProtoObject* r,
                                                         const proto::ProtoObject* const* a,
                                                         int argc) {
    if (argc != 2) throw NativeError("__checkConstantsOf:after: expects 2 args");
    const proto::ProtoString* sel = a[1] ? a[1]->asString(ctx) : nullptr;
    if (!sel) throw NativeError("__checkConstantsOf:after: the selector must be a Symbol");
    return checkConstantsSet(rt, ctx, r, a[0] ? a[0] : PROTO_NONE, sel->toStdString(ctx));
}

// aClass __checkConstructed: anInstance selector: aSymbol   (private)
//   The end-of-construction check of a class-side constructor that builds
//   with basicNew and a setter (SortedCollection sortBlock:, Point x:y:, ...):
//   for a class without constants (`__has_constants__`, read through the
//   chain) it answers anInstance at once, so such constructors
//   pay this one primitive call and no Smalltalk send; otherwise it is
//   __checkConstantsOf:after: (M13, naming aSymbol). It sends no initialize.
const proto::ProtoObject* prim_Behavior_checkConstructed(STRuntime& rt, proto::ProtoContext* ctx,
                                                         const proto::ProtoObject* r,
                                                         const proto::ProtoObject* const* a,
                                                         int argc) {
    if (argc != 2) throw NativeError("__checkConstructed:selector: expects 2 args");
    const proto::ProtoObject* instance = a[0] ? a[0] : PROTO_NONE;
    if (r->getAttribute(ctx, rt.bootstrap().sym.hasConstants) != PROTO_TRUE) return instance;
    const proto::ProtoString* sel = a[1] ? a[1]->asString(ctx) : nullptr;
    if (!sel) throw NativeError("__checkConstructed:selector: the selector must be a Symbol");
    return checkConstantsSet(rt, ctx, r, instance, sel->toStdString(ctx));
}

// aClass __allInstVarNamesString → the names of allInstVarNamesOf (the
// superclass's, each mixin's, the class's own; IvarModifiers.h), separated by
// spaces. Behavior >> allInstVarNames splits it for a class that is not a
// metaclass.
const proto::ProtoObject* prim_Behavior_allInstVarNamesString(STRuntime& rt,
                                                              proto::ProtoContext* ctx,
                                                              const proto::ProtoObject* r,
                                                              const proto::ProtoObject* const*,
                                                              int) {
    std::string joined;
    for (const std::string& name : allInstVarNamesOf(rt, ctx, r)) {
        if (!joined.empty()) joined += ' ';
        joined += name;
    }
    return ctx->fromUTF8String(joined.c_str());
}

const proto::ProtoObject* prim_Object_instVarNamesString(STRuntime&, proto::ProtoContext* ctx,
                                                         const proto::ProtoObject* r,
                                                         const proto::ProtoObject* const*, int) {
    const proto::ProtoString* key = proto::ProtoString::createSymbol(ctx, "__instvar_names__");
    if (!r || r == PROTO_NONE || r->isInteger(ctx) || r->asString(ctx)
        || r->hasOwnAttribute(ctx, key) != PROTO_TRUE)
        return ctx->fromUTF8String("");
    return r->getAttribute(ctx, key);
}

// aClass canUnderstand: aSelector → whether its instances respond to it: the
// receiver's own chain (a metaclass's: the class side and the class protocol,
// D52).
const proto::ProtoObject* prim_Object_canUnderstand(STRuntime& rt, proto::ProtoContext* ctx,
                                                   const proto::ProtoObject* r,
                                                   const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("canUnderstand: expects 1 arg");
    const proto::ProtoString* sel = a[0] ? a[0]->asString(ctx) : nullptr;
    if (!sel || !r || r == PROTO_NONE || isRuntimePrivateSelector(ctx, sel)) return PROTO_FALSE;
    return isMethodValue(rt, ctx, r->getAttribute(ctx, sel)) ? PROTO_TRUE : PROTO_FALSE;
}

// aClass lookupSelector: aSelector → the behavior (a class, or a metaclass
// for the class side) whose method answers aSelector for the receiver's
// instances, or nil: the lookup a send to an instance does, along the
// receiver's resolution order. Pharo answers the CompiledMethod; protoST has
// no method objects, so it answers the method's holder, which is what
// `(C lookupSelector: s) methodClass` gives in Pharo (STATUS D52).
const proto::ProtoObject* prim_Behavior_lookupSelector(STRuntime& rt, proto::ProtoContext* ctx,
                                                       const proto::ProtoObject* r,
                                                       const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("lookupSelector: expects 1 arg");
    const proto::ProtoString* sel = a[0] ? a[0]->asString(ctx) : nullptr;
    if (!sel || !r || r == PROTO_NONE || isRuntimePrivateSelector(ctx, sel)) return PROTO_NONE;
    sel = sel->intern(ctx);
    const proto::ProtoObject* m = r->getAttribute(ctx, sel);
    if (!isMethodValue(rt, ctx, m)) return PROTO_NONE;
    if (r->getOwnAttributeDirect(ctx, sel) == m) return r;
    if (const proto::ProtoList* chain = r->getParents(ctx)) {
        TransientPin pinChain(ctx, reinterpret_cast<const proto::ProtoObject*>(chain));
        const proto::proto_ulong n = chain->getSize(ctx);
        for (proto::proto_ulong i = 0; i < n; ++i) {
            const proto::ProtoObject* p = chain->getAt(ctx, listIndex(i));
            if (p && p != PROTO_NONE && p->getOwnAttributeDirect(ctx, sel) == m)
                // The hidden parents of the generated new and of a value
                // class's protocol are not behaviors of their own: each
                // answers as the metaclass or class it was built for.
                return valueProtocolHolder(ctx, visibleHolder(ctx, p), r);
        }
    }
    return PROTO_NONE;
}

// aBehavior __hasAncestor: aClass → whether aClass is on the receiver's
// parent chain, the primary superclasses and the `uses:` / addBehavior:
// mixins alike (the receiver itself excluded). This is the ancestor set that
// method lookup and `on:do:` handler selection use (HandlerStack.cpp
// matchesGuard), so `isKindOf:` and `inheritsFrom:` answer the same question
// as they do (review round 3, R3-L2).
const proto::ProtoObject* prim_Behavior_hasAncestor(STRuntime&, proto::ProtoContext* ctx,
                                                    const proto::ProtoObject* r,
                                                    const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("__hasAncestor: expects 1 arg");
    const proto::ProtoObject* c = a[0];
    if (!r || !c || r == c || c == PROTO_NONE) return PROTO_FALSE;
    return r->hasParent(ctx, c) != 0 ? PROTO_TRUE : PROTO_FALSE;
}

// anObject isKindOf: aClass → whether the receiver's class is aClass or has
// aClass among its ancestors (superclasses and `uses:` / addBehavior:
// mixins alike, the set __hasAncestor: answers for). Until 0.10.0 this was
// `c := self class. ^ c == aClass or: [c __hasAncestor: aClass]` in
// lib/kernel/object.st: a method activation and two sends for one pointer
// comparison and one walk of the class's parent chain. The class is the
// receiver's real class, as Pharo's `self class`, a special-selector
// bytecode that a `class` method does not override.
const proto::ProtoObject* prim_Object_isKindOf(STRuntime& rt, proto::ProtoContext* ctx,
                                               const proto::ProtoObject* r,
                                               const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("isKindOf: expects 1 arg");
    const proto::ProtoObject* c = prim_Object_class(rt, ctx, r, nullptr, 0);
    if (c == a[0]) return PROTO_TRUE;
    return prim_Behavior_hasAncestor(rt, ctx, c, a, 1);
}

// aMetaclass soleInstance → the class it describes (Pharo's soleInstance,
// also instanceClass).
const proto::ProtoObject* prim_Metaclass_soleInstance(STRuntime& rt, proto::ProtoContext* ctx,
                                                      const proto::ProtoObject* r,
                                                      const proto::ProtoObject* const*, int) {
    const proto::ProtoObject* s =
        r ? r->getOwnAttributeDirect(ctx, rt.bootstrap().sym.soleInstance) : nullptr;
    return (s && s != PROTO_NONE) ? s : PROTO_NONE;
}

// aMetaclass new / basicNew / newChild, Metaclass new: refused. A metaclass
// has exactly one instance, its class, made with it by subclass: (Pharo's
// Metaclass >> new answers "A Metaclass should only have one instance!").
const proto::ProtoObject* prim_Metaclass_refuseNew(STRuntime&, proto::ProtoContext*,
                                                   const proto::ProtoObject*,
                                                   const proto::ProtoObject* const*, int) {
    throw ClassedErrorSignal("Error",
        "A Metaclass should only have one instance: a class and its metaclass are made by subclass:");
}

// Behavior new, Class new (and basicNew, newChild), review round 3 (R3-L1):
// a behavior is a class or a metaclass, and protoST makes both only with
// subclass:, which names the class and gives it its metaclass. Pharo's
// `Class new` builds an anonymous class; protoST has no anonymous classes
// (a class is known by its name), so the message is refused, as for a
// metaclass, instead of answering an object that is neither (STATUS D52).
const proto::ProtoObject* prim_Behavior_refuseNew(STRuntime&, proto::ProtoContext*,
                                                  const proto::ProtoObject*,
                                                  const proto::ProtoObject* const*, int) {
    throw ClassedErrorSignal("Error",
        "A Behavior is a class or a metaclass, made by subclass:; protoST has no anonymous classes");
}

// aClass selectors → the selectors of the methods the class itself defines
// for its instances (a metaclass: the class-side methods), sorted; internal
// selectors, those starting with '__', are left out.
const proto::ProtoObject* prim_Object_selectors(STRuntime& rt, proto::ProtoContext* ctx,
                                                const proto::ProtoObject* r,
                                                const proto::ProtoObject* const*, int) {
    struct Sink { STRuntime* rt; std::vector<std::string> names; };
    Sink sink{&rt, {}};
    if (r && r != PROTO_NONE && !r->isInteger(ctx) && !r->asString(ctx)) {
        r->processOwnAttributes(ctx, &sink,
            [](proto::ProtoContext* c, void* self, const proto::ProtoString* key,
               const proto::ProtoObject* value) {
                auto* k = static_cast<Sink*>(self);
                std::string name = key->toStdString(c);
                if (name.rfind("__", 0) == 0 || name.rfind("_iv_", 0) == 0) return;
                if (!isMethodValue(*k->rt, c, value)) return;
                k->names.push_back(name);
            });
    }
    std::sort(sink.names.begin(), sink.names.end());
    const proto::ProtoList* data = ctx->newList();
    TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    for (const auto& n : sink.names) {
        data = data->appendLast(ctx, reinterpret_cast<const proto::ProtoObject*>(
                                         proto::ProtoString::createSymbol(ctx, n.c_str())));
        pinData.reset(reinterpret_cast<const proto::ProtoObject*>(data));
    }
    return makeArrayFromList(rt, ctx, data);
}

// __allClasses → every class bound as a global, as an Array.
const proto::ProtoObject* prim_Object_allClasses(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject*,
                                                 const proto::ProtoObject* const*, int) {
    struct Sink { STRuntime* rt; std::vector<const proto::ProtoObject*> classes; };
    Sink sink{&rt, {}};
    if (const proto::ProtoObject* g = rt.globals()) {
        g->processOwnAttributes(ctx, &sink,
            [](proto::ProtoContext* c, void* self, const proto::ProtoString*,
               const proto::ProtoObject* value) {
                auto* k = static_cast<Sink*>(self);
                if (!value || value == PROTO_NONE || value->isInteger(c) || value->isFloat(c)
                    || value->asString(c))
                    return;
                const proto::ProtoObject* own =
                    value->getOwnAttributeDirect(c, k->rt->bootstrap().sym.className);
                if (own && own != PROTO_NONE) k->classes.push_back(value);
            });
    }
    const proto::ProtoList* data = ctx->newList();
    TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    for (const auto* c : sink.classes) {
        data = data->appendLast(ctx, c);
        pinData.reset(reinterpret_cast<const proto::ProtoObject*>(data));
    }
    return makeArrayFromList(rt, ctx, data);
}

// ------------------------------------------------------------- clock, entropy

// __clockMilliseconds / __clockMicroseconds → a monotonic clock reading.
const proto::ProtoObject* prim_Object_clockMilliseconds(STRuntime&, proto::ProtoContext* ctx,
                                                        const proto::ProtoObject*,
                                                        const proto::ProtoObject* const*, int) {
    using namespace std::chrono;
    return ctx->fromLong(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

const proto::ProtoObject* prim_Object_clockMicroseconds(STRuntime&, proto::ProtoContext* ctx,
                                                        const proto::ProtoObject*,
                                                        const proto::ProtoObject* const*, int) {
    using namespace std::chrono;
    return ctx->fromLong(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

// __localTimeFields → #(year month day hour minute second dayOfWeek) for the
// local wall-clock time now (dayOfWeek 1 = Sunday, as in Smalltalk-80).
const proto::ProtoObject* prim_Object_localTimeFields(STRuntime& rt, proto::ProtoContext* ctx,
                                                      const proto::ProtoObject*,
                                                      const proto::ProtoObject* const*, int) {
    const std::time_t now = std::time(nullptr);
    std::tm tmv{};
#if defined(_WIN32)
    localtime_s(&tmv, &now);
#else
    localtime_r(&now, &tmv);
#endif
    const long long fields[7] = { tmv.tm_year + 1900LL, tmv.tm_mon + 1LL, tmv.tm_mday,
                                  tmv.tm_hour, tmv.tm_min, tmv.tm_sec, tmv.tm_wday + 1LL };
    const proto::ProtoList* data = ctx->newList();
    TransientPin pinData(ctx, reinterpret_cast<const proto::ProtoObject*>(data));
    for (long long f : fields) {
        data = data->appendLast(ctx, ctx->fromLong(f));
        pinData.reset(reinterpret_cast<const proto::ProtoObject*>(data));
    }
    return makeArrayFromList(rt, ctx, data);
}

// __entropySeed → a seed in [1, 2^31 - 2] from the system's entropy source.
const proto::ProtoObject* prim_Object_entropySeed(STRuntime&, proto::ProtoContext* ctx,
                                                  const proto::ProtoObject*,
                                                  const proto::ProtoObject* const*, int) {
    std::random_device rd;
    const unsigned long long v = (static_cast<unsigned long long>(rd()) << 32) ^ rd();
    return ctx->fromLong(static_cast<long long>(v % 2147483646ULL) + 1);
}

// __versionString → the runtime's version, e.g. 'protoST 0.4.0'.
const proto::ProtoObject* prim_Object_versionString(STRuntime&, proto::ProtoContext* ctx,
                                                    const proto::ProtoObject*,
                                                    const proto::ProtoObject* const*, int) {
    return ctx->fromUTF8String(versionString());
}

// __mutableBirthCount → a counter of mutable births (only differences mean
// anything), and __mutableHandleCount
// → entries in the mutable table, or -1 when the scan was truncated. Private
// diagnostics of tests and benchmarks (docs/debugging.md, Counting mutables).
const proto::ProtoObject* prim_Object_mutableBirthCount(STRuntime&, proto::ProtoContext* ctx,
                                                        const proto::ProtoObject*,
                                                        const proto::ProtoObject* const*, int) {
    return ctx->fromLong(static_cast<long long>(mutableBirthCount(ctx)));
}

const proto::ProtoObject* prim_Object_mutableHandleCount(STRuntime&, proto::ProtoContext* ctx,
                                                         const proto::ProtoObject*,
                                                         const proto::ProtoObject* const*, int) {
    long long count = -1;
    try {
        count = static_cast<long long>(mutableHandleCount(ctx));
    } catch (const NativeError&) {
        // A truncated scan: -1, never a partial count.
    }
    return ctx->fromLong(count);
}

// recv isClassObject → true when the receiver is a class (it owns the
// `__class_name__` stamp) rather than an instance of one; `Object >> isClass`
// answers it. Since D52 a class never runs its instances' methods, so the
// kernel no longer needs it as a guard.
const proto::ProtoObject* prim_Object_isClassObject(STRuntime& rt, proto::ProtoContext* ctx,
                                                    const proto::ProtoObject* r,
                                                    const proto::ProtoObject* const*, int) {
    const proto::ProtoObject* own =
        r ? r->getOwnAttributeDirect(ctx, rt.bootstrap().sym.className) : nullptr;
    return (own && own != PROTO_NONE) ? PROTO_TRUE : PROTO_FALSE;
}

// recv printString → human-readable ProtoString
//
// BL-3: default Object>>printString. Resolves the receiver's class name by
// reading the `__class_name__` attribute (getAttribute walks the prototype
// chain, so an instance finds the name stamped on its class object) and
// returns "a ClassName" — or "an ClassName" when the class name starts with a
// vowel. A user class can override this by defining its own `printString`
// method; ordinary inheritance handles that with no special-casing here.
//
// If the receiver IS a class object (it carries `__class_name__` as an OWN
// attribute), the bare class name is returned ("Counter") rather than
// "a Counter" — nicer for printing the class itself.
const proto::ProtoObject* prim_Object_printString(STRuntime& rt,
                                                   proto::ProtoContext* ctx,
                                                   const proto::ProtoObject* r,
                                                   const proto::ProtoObject* const*,
                                                   int) {
    const proto::ProtoString* nameKey =
        proto::ProtoString::createSymbol(ctx, "__class_name__");

    // An own `__class_name__` means the receiver is itself a class object.
    const proto::ProtoObject* ownName =
        r ? r->getOwnAttributeDirect(ctx, nameKey) : nullptr;
    if (ownName && ownName != PROTO_NONE) {
        auto* s = ownName->asString(ctx);
        if (s) return s->asObject(ctx);
    }

    // Otherwise walk the prototype chain for the class name.
    const proto::ProtoObject* nameObj =
        r ? methodHolder(rt.bootstrap(), ctx, r)->getAttribute(ctx, nameKey) : nullptr;
    std::string name;
    if (nameObj && nameObj != PROTO_NONE) {
        auto* s = nameObj->asString(ctx);
        if (s) name = s->toStdString(ctx);
    }
    if (name.empty()) return ctx->fromUTF8String("an object");
    return ctx->fromUTF8String(articleAndClassName(name).c_str());
}

// Import from: 'foo'
//
// F5 v2-M2: Resolves 'foo' via protoCore's Unified Module Discovery
// (getImportModule) — which consults SharedModuleCache and walks the registered
// provider chain (STModuleProvider, installed in M1). The receiver is the
// Import singleton object itself — only used as a dispatch site.
//
// getImportModule returns a wrapper object whose `exports` attribute points to
// the actual module ProtoObject loaded by STModuleProvider. We unwrap that so
// Smalltalk code sees the module directly (and can do `m Counter newChild`).
const proto::ProtoObject* prim_Import_from(STRuntime& rt, proto::ProtoContext* ctx,
                                            const proto::ProtoObject* /*recv*/,
                                            const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("Import>>from: expects 1 arg (logical path string)");
    auto* arg = a[0];
    if (!arg) throw NativeError("Import>>from: arg is null");
    if (!arg->asString(ctx)) throw NativeError("Import>>from: arg must be a string");
    // The name becomes a file path: one with a NUL would name another module.
    const std::string logical = osStringArg(ctx, arg, "Import from:", "the module name");

    auto* wrapper = rt.space()->getImportModule(ctx, logical.c_str(), "exports");
    if (!wrapper || wrapper == PROTO_NONE) {
        throw NativeError("module not found: " + logical);
    }
    // F6 v3 E5: `wrapper` is a fresh object held across the `exportsKey`
    // interning and the getAttribute walk. Pin it.
    TransientPin pinWrapper(ctx, wrapper);
    // Unwrap: getImportModule returns a wrapper with `exports` attribute
    // pointing to the module.
    //
    // T5-a: resolve `exportsKey` FRESH from the live ctx every call — symbols
    // are interned per-ProtoSpace, so a function-local `static` would bind to
    // the FIRST runtime's space and never match the `exports` attribute key
    // that protoCore's getImportModule stamps on the wrapper in a LATER
    // runtime's space (the multi-runtime unit harness, and any host embedding
    // protoST alongside a foreign runtime). A stale key made the unwrap miss
    // and return the wrapper itself, so `m Widget` saw `doesNotUnderstand`.
    const proto::ProtoString* exportsKey =
        proto::ProtoString::createSymbol(ctx, "exports");
    auto* mod = wrapper->getAttribute(ctx, exportsKey);
    return (mod && mod != PROTO_NONE) ? mod : wrapper;
}

// --- D9: nil-test protocol on Object ---------------------------------------
//
// `nil` is PROTO_NONE; every other object is non-nil. These primitives are
// bound on objectProto so every object — nil included, since nilProto's parent
// is objectProto — answers them.

const proto::ProtoObject* prim_Object_isNil(STRuntime&, proto::ProtoContext*,
                                             const proto::ProtoObject* r,
                                             const proto::ProtoObject* const*, int) {
    return (r == PROTO_NONE) ? PROTO_TRUE : PROTO_FALSE;
}
const proto::ProtoObject* prim_Object_notNil(STRuntime&, proto::ProtoContext*,
                                              const proto::ProtoObject* r,
                                              const proto::ProtoObject* const*, int) {
    return (r == PROTO_NONE) ? PROTO_FALSE : PROTO_TRUE;
}

// `ifNil:` — evaluate the block when the receiver is nil, else answer the
// receiver. `ifNotNil:` — evaluate the block (optionally passed the receiver)
// when the receiver is non-nil, else answer nil.
const proto::ProtoObject* prim_Object_ifNil(STRuntime& rt, proto::ProtoContext* ctx,
                                             const proto::ProtoObject* r,
                                             const proto::ProtoObject* const* a, int) {
    if (r == PROTO_NONE) return invokeBlock(rt, ctx, a[0], nullptr, 0);
    return r;
}
const proto::ProtoObject* prim_Object_ifNotNil(STRuntime& rt, proto::ProtoContext* ctx,
                                                const proto::ProtoObject* r,
                                                const proto::ProtoObject* const* a, int) {
    if (r == PROTO_NONE) return PROTO_NONE;
    return invokeNilTestBlock(rt, ctx, a[0], r);
}
// `ifNil:ifNotNil:` — a[0] is the nil arm (0-arg), a[1] the non-nil arm
// (0-arg or 1-arg). Exactly one arm runs.
const proto::ProtoObject* prim_Object_ifNilIfNotNil(STRuntime& rt, proto::ProtoContext* ctx,
                                                     const proto::ProtoObject* r,
                                                     const proto::ProtoObject* const* a, int) {
    if (r == PROTO_NONE) return invokeBlock(rt, ctx, a[0], nullptr, 0);
    return invokeNilTestBlock(rt, ctx, a[1], r);
}

// `ifNotNil:ifNil:` — the same with the arms in the other order (bound since
// 0.10.0; it was listed as a nil test but had no method).
const proto::ProtoObject* prim_Object_ifNotNilIfNil(STRuntime& rt, proto::ProtoContext* ctx,
                                                     const proto::ProtoObject* r,
                                                     const proto::ProtoObject* const* a, int) {
    if (r == PROTO_NONE) return invokeBlock(rt, ctx, a[1], nullptr, 0);
    return invokeNilTestBlock(rt, ctx, a[0], r);
}

// --- D18: identity and default equality on Object --------------------------
//
// `==` is pointer identity; `~~` its negation. `=` defaults to identity (a
// value-equality override on a subtype — SmallInteger, String, … — shadows
// it); `~=` is `(self = arg) not`, routed through the receiver's own `=` so an
// override is honoured.

const proto::ProtoObject* prim_Object_identEq(STRuntime&, proto::ProtoContext*,
                                               const proto::ProtoObject* r,
                                               const proto::ProtoObject* const* a, int) {
    return (r == a[0]) ? PROTO_TRUE : PROTO_FALSE;
}
const proto::ProtoObject* prim_Object_identNe(STRuntime&, proto::ProtoContext*,
                                               const proto::ProtoObject* r,
                                               const proto::ProtoObject* const* a, int) {
    return (r != a[0]) ? PROTO_TRUE : PROTO_FALSE;
}
// Default `=` — identity. Overridden on value types.
const proto::ProtoObject* prim_Object_eq(STRuntime&, proto::ProtoContext*,
                                          const proto::ProtoObject* r,
                                          const proto::ProtoObject* const* a, int) {
    return (r == a[0]) ? PROTO_TRUE : PROTO_FALSE;
}
// Default `~=` — the negation of identity `=`. Value types that override `=`
// (SmallInteger, String) also bind their own `~=`, so this is reached only by
// objects whose `=` is the default identity comparison.
const proto::ProtoObject* prim_Object_ne(STRuntime&, proto::ProtoContext*,
                                          const proto::ProtoObject* r,
                                          const proto::ProtoObject* const* a, int) {
    return (r != a[0]) ? PROTO_TRUE : PROTO_FALSE;
}

} // anon

void installObjectPrimitives(STRuntime& rt) {
    auto& b   = rt.bootstrap();
    {
        // BL-1: `newChild` and the conventional Smalltalk `new` both
        // allocate a fresh mutable object inheriting from the receiver. Class-side methods
        // such as `Counter class >> startingAt:` call `self new`; bind `new`
        // as an alias so that pattern resolves without forcing user code to
        // spell `newChild`.
        // D52: the class protocol (new, subclass:, selectors, ...) is bound
        // on Behavior, which every class and metaclass reaches and no
        // instance does.
        // `new` and `basicNew` make an instance from the class's template
        // (InstanceTemplate.h); `newChild` a plain child of the receiver.
        const proto::ProtoMethod newChildPrim = primitiveMethod<prim_Object_newChild>;
        const proto::ProtoMethod basicNewPrim = primitiveMethod<prim_Behavior_basicNew>;
        bindPrimitive(rt, b.behaviorProto, "newChild", newChildPrim);
        bindPrimitive(rt, b.behaviorProto, "new", basicNewPrim);
        // basicNew: the raw allocator, kept available when a class overrides new.
        bindPrimitive(rt, b.behaviorProto, "basicNew", basicNewPrim);
    }
    bindPrimitive(rt, b.behaviorProto, "__installMethod:as:",
                  primitiveMethod<prim_Object_installMethod>);
    bindPrimitive(rt, b.behaviorProto, "__installClassMethod:as:",
                  primitiveMethod<prim_Object_installClassMethod>);
    bindPrimitive(rt, b.objectProto, "asActor",
                  primitiveMethod<prim_Object_asActor>);
    bindPrimitive(rt, b.objectProto, "asHighPriorityActor",
                  primitiveMethod<prim_Object_asHighPriorityActor>);
    bindPrimitive(rt, b.objectProto, "asLowPriorityActor",
                  primitiveMethod<prim_Object_asLowPriorityActor>);
    // BL-3: rich printString. `__setClassName:` is emitted by the compiler's
    // ClassDecl path; `printString` is the default inherited by every object.
    bindPrimitive(rt, b.behaviorProto, "__setClassName:",
                  primitiveMethod<prim_Object_setClassName>);
    // D19: `__initClassVars:` is emitted by the compiler's ClassDecl path
    // when the class declares `classVariableNames: '...'`. It installs each
    // name as `_iv_<name>` = nil on the class object so instance-side reads
    // via the shared `_iv_<name>` chain walk pick up the shared storage.
    bindPrimitive(rt, b.behaviorProto, "__initClassVars:",
                  primitiveMethod<prim_Object_initClassVars>);
    // T3-a: `subclass:` as a runtime message so any class object — including
    // one imported from a module — can be subclassed via an expression
    // receiver, not just the compiler's textual `Identifier subclass: …` form.
    bindPrimitive(rt, b.behaviorProto, "subclass:",
                  primitiveMethod<prim_Object_subclass>);
    bindPrimitive(rt, b.behaviorProto, "subclass:instanceVariableNames:",
                  primitiveMethod<prim_Object_subclassIvars>);
    // T3-b: multiple inheritance / mixins. `subclass:uses:` and
    // `subclass:instanceVariableNames:uses:` assemble a class with several
    // parents. The compiler's textual `Object subclass: #Foo uses: { … }`
    // form desugars to a send of these selectors; they also serve the
    // expression-receiver form (e.g. an imported module class).
    bindPrimitive(rt, b.behaviorProto, "subclass:uses:",
                  primitiveMethod<prim_Object_subclassUses>);
    bindPrimitive(rt, b.behaviorProto, "subclass:instanceVariableNames:uses:",
                  primitiveMethod<prim_Object_subclassIvarsUses>);
    // T3-c: on-the-fly behaviour composition. `addBehavior:` composes a mixin
    // into a class at runtime by rebuilding the class with the mixin baked
    // into its base chain; `addParent:` is a lower-level alias. Affects the
    // class and instances created after the call (see docs/LANGUAGE.md §4.12).
    {
        const proto::ProtoMethod addBehaviorPrim = primitiveMethod<prim_Object_addBehavior>;
        bindPrimitive(rt, b.behaviorProto, "addBehavior:", addBehaviorPrim);
        bindPrimitive(rt, b.behaviorProto, "addParent:", addBehaviorPrim);
    }
    bindPrimitive(rt, b.objectProto, "printString",
                  primitiveMethod<prim_Object_printString>);
    bindPrimitive(rt, b.objectProto, "basicPrintString",
                  primitiveMethod<prim_Object_printString>);
    bindPrimitive(rt, b.objectProto, "__printEnter", primitiveMethod<prim_Object_printEnter>);
    bindPrimitive(rt, b.objectProto, "__printExit", primitiveMethod<prim_Object_printExit>);
    bindPrimitive(rt, b.objectProto, "__stdout:", primitiveMethod<prim_Object_stdout>);
    bindPrimitive(rt, b.objectProto, "class", primitiveMethod<prim_Object_class>);
    bindPrimitive(rt, b.objectProto, "__globalIncludes:", primitiveMethod<prim_Object_globalIncludes>);
    bindPrimitive(rt, b.objectProto, "__globalAt:", primitiveMethod<prim_Object_globalAt>);
    bindPrimitive(rt, b.objectProto, "__globalAt:put:", primitiveMethod<prim_Object_globalAtPut>);
    bindPrimitive(rt, b.behaviorProto, "name", primitiveMethod<prim_Object_name>);
    bindPrimitive(rt, b.objectProto, "isClassObject", primitiveMethod<prim_Object_isClassObject>);
    bindPrimitive(rt, b.behaviorProto, "__subclassNamed:", primitiveMethod<prim_Object_subclassNamed>);
    bindPrimitive(rt, b.actorProto, "__wrappedObject", primitiveMethod<prim_Actor_wrappedObject>);
    bindPrimitive(rt, b.objectProto, "instVarNamed:", primitiveMethod<prim_Object_instVarNamed>);
    bindPrimitive(rt, b.objectProto, "instVarNamed:put:", primitiveMethod<prim_Object_instVarNamedPut>);
    bindPrimitive(rt, b.objectProto, "__rawInstVarNamed:", primitiveMethod<prim_Object_rawInstVarNamed>);
    bindPrimitive(rt, b.objectProto, "__copyWithInstVarValues:",
                  primitiveMethod<prim_Object_copyWithInstVarValues>);
    bindPrimitive(rt, b.behaviorProto, "__setInstVarNames:", primitiveMethod<prim_Object_setInstVarNames>);
    bindPrimitive(rt, b.behaviorProto, "__setInstVarNames:modifiers:",
                  primitiveMethod<prim_Behavior_setInstVarNamesModifiers>);
    bindPrimitive(rt, b.behaviorProto,
                  "subclass:instanceVariableNames:constantNames:writeOnceNames:atomicNames:",
                  primitiveMethod<prim_Behavior_subclassModifiers>);
    bindPrimitive(rt, b.behaviorProto, "instVarModifierOf:", primitiveMethod<prim_Behavior_instVarModifierOf>);
    // Value classes (explicit-state spec §5.1, §11).
    bindPrimitive(rt, b.behaviorProto, "valueSubclass:", primitiveMethod<prim_Behavior_valueSubclass>);
    bindPrimitive(rt, b.behaviorProto, "valueSubclass:instanceVariableNames:",
                  primitiveMethod<prim_Behavior_valueSubclassIvars>);
    bindPrimitive(rt, b.behaviorProto, "valueSubclass:instanceVariableNames:derivedNames:",
                  primitiveMethod<prim_Behavior_valueSubclassIvarsDerived>);
    bindPrimitive(rt, b.behaviorProto, "valueSubclass:instanceVariableNames:uses:",
                  primitiveMethod<prim_Behavior_valueSubclassIvarsUses>);
    bindPrimitive(rt, b.behaviorProto, "__valueSubclassNamed:",
                  primitiveMethod<prim_Behavior_valueSubclassNamed>);
    bindPrimitive(rt, b.behaviorProto, "__valueSubclass:uses:",
                  primitiveMethod<prim_Behavior_valueSubclassUses>);
    bindPrimitive(rt, b.behaviorProto, "__declareValueClass:fields:derived:",
                  primitiveMethod<prim_Behavior_declareValueClass>);
    bindPrimitive(rt, b.behaviorProto, "isValueClass", primitiveMethod<prim_Behavior_isValueClass>);
    bindPrimitive(rt, b.behaviorProto, "__constructConstants:selector:",
                  primitiveMethod<prim_Behavior_constructConstants>);
    bindPrimitive(rt, b.behaviorProto, "__checkConstructed:selector:",
                  primitiveMethod<prim_Behavior_checkConstructed>);
    bindPrimitive(rt, b.behaviorProto, "__checkConstantsOf:after:",
                  primitiveMethod<prim_Behavior_checkConstantsOf>);
    bindPrimitive(rt, b.behaviorProto, "__subclass:instanceVariableNames:modifiers:uses:",
                  primitiveMethod<prim_Behavior_subclassModifiersUses>);
    bindPrimitive(rt, b.behaviorProto, "__instVarNamesString", primitiveMethod<prim_Object_instVarNamesString>);
    bindPrimitive(rt, b.behaviorProto, "__allInstVarNamesString",
                  primitiveMethod<prim_Behavior_allInstVarNamesString>);
    bindPrimitive(rt, b.behaviorProto, "canUnderstand:", primitiveMethod<prim_Object_canUnderstand>);
    bindPrimitive(rt, b.behaviorProto, "lookupSelector:", primitiveMethod<prim_Behavior_lookupSelector>);
    bindPrimitive(rt, b.behaviorProto, "__hasAncestor:", primitiveMethod<prim_Behavior_hasAncestor>);
    bindPrimitive(rt, b.objectProto, "isKindOf:", primitiveMethod<prim_Object_isKindOf>);
    {
        const proto::ProtoMethod sole = primitiveMethod<prim_Metaclass_soleInstance>;
        bindPrimitive(rt, b.metaclassProto, "soleInstance", sole);
        bindPrimitive(rt, b.metaclassProto, "instanceClass", sole);
        // A metaclass makes no instances, and Metaclass makes no metaclasses
        // from user code (D52).
        const proto::ProtoMethod refuse = primitiveMethod<prim_Metaclass_refuseNew>;
        // Behavior class, which Class class and Metaclass class inherit: a
        // send to Behavior, Class or a subclass of them (R3-L1).
        const proto::ProtoMethod refuseBehavior = primitiveMethod<prim_Behavior_refuseNew>;
        for (const char* sel : {"new", "basicNew", "newChild"}) {
            bindPrimitive(rt, b.metaclassProto, sel, refuse);
            bindClassPrimitive(rt, b.metaclassProto, sel, refuse);
            bindClassPrimitive(rt, b.behaviorProto, sel, refuseBehavior);
        }
    }
    bindPrimitive(rt, b.behaviorProto, "selectors", primitiveMethod<prim_Object_selectors>);
    bindPrimitive(rt, b.objectProto, "__allClasses", primitiveMethod<prim_Object_allClasses>);
    bindPrimitive(rt, b.objectProto, "__clockMilliseconds", primitiveMethod<prim_Object_clockMilliseconds>);
    bindPrimitive(rt, b.objectProto, "__clockMicroseconds", primitiveMethod<prim_Object_clockMicroseconds>);
    bindPrimitive(rt, b.objectProto, "__localTimeFields", primitiveMethod<prim_Object_localTimeFields>);
    bindPrimitive(rt, b.objectProto, "__entropySeed", primitiveMethod<prim_Object_entropySeed>);
    bindPrimitive(rt, b.objectProto, "__versionString", primitiveMethod<prim_Object_versionString>);
    bindPrimitive(rt, b.objectProto, "__mutableBirthCount",
                  primitiveMethod<prim_Object_mutableBirthCount>);
    bindPrimitive(rt, b.objectProto, "__mutableHandleCount",
                  primitiveMethod<prim_Object_mutableHandleCount>);
    bindPrimitive(rt, b.objectProto, "perform:withArguments:",
                  primitiveMethod<prim_Object_performWithArguments>);
    {
        const proto::ProtoMethod perform = primitiveMethod<prim_Object_performWith>;
        bindPrimitive(rt, b.objectProto, "perform:", perform);
        bindPrimitive(rt, b.objectProto, "perform:with:", perform);
        bindPrimitive(rt, b.objectProto, "perform:with:with:", perform);
        bindPrimitive(rt, b.objectProto, "perform:with:with:with:", perform);
    }
    bindPrimitive(rt, b.objectProto, "respondsTo:", primitiveMethod<prim_Object_respondsTo>);
    bindPrimitive(rt, b.behaviorProto, "superclass", primitiveMethod<prim_Object_superclass>);
    bindPrimitive(rt, b.objectProto, "shallowCopy", primitiveMethod<prim_Object_shallowCopy>);
    bindPrimitive(rt, b.objectProto, "identityHash", primitiveMethod<prim_Object_identityHash>);
    bindPrimitive(rt, b.objectProto, "hash", primitiveMethod<prim_Object_hash>);
    bindPrimitive(rt, b.integerProto, "__hashOver:", primitiveMethod<prim_Integer_hashOver>);
    bindPrimitive(rt, b.objectProto, "__hashMix:", primitiveMethod<prim_Object_hashMix>);
    // F6 v2 T6: sleep primitive — test-only helper for the wall-clock
    // parallelism proof. Bound on objectProto so any object responds to it.
    bindPrimitive(rt, b.objectProto, "sleep:",
                  primitiveMethod<prim_Object_sleepMs>);
    // D9: nil-test protocol — bound on Object so every object (nil included,
    // since nilProto descends from objectProto) answers it.
    bindPrimitive(rt, b.objectProto, "isNil",
                  primitiveMethod<prim_Object_isNil>);
    bindPrimitive(rt, b.objectProto, "notNil",
                  primitiveMethod<prim_Object_notNil>);
    bindPrimitive(rt, b.objectProto, "ifNil:",
                  primitiveMethod<prim_Object_ifNil>);
    bindPrimitive(rt, b.objectProto, "ifNotNil:",
                  primitiveMethod<prim_Object_ifNotNil>);
    bindPrimitive(rt, b.objectProto, "ifNil:ifNotNil:",
                  primitiveMethod<prim_Object_ifNilIfNotNil>);
    bindPrimitive(rt, b.objectProto, "ifNotNil:ifNil:",
                  primitiveMethod<prim_Object_ifNotNilIfNil>);
    // D18: identity comparison and default equality, bound on Object so every
    // object answers them. `=` here is the identity default; value-equality
    // overrides on SmallInteger / String shadow it on those types.
    bindPrimitive(rt, b.objectProto, "==",
                  primitiveMethod<prim_Object_identEq>);
    bindPrimitive(rt, b.objectProto, "~~",
                  primitiveMethod<prim_Object_identNe>);
    bindPrimitive(rt, b.objectProto, "=",
                  primitiveMethod<prim_Object_eq>);
    bindPrimitive(rt, b.objectProto, "~=",
                  primitiveMethod<prim_Object_ne>);
}

// F6 v6 (2026-05-23 night): WorkerPool singleton — exposes the actor
// scheduler's pool-pause API to Smalltalk. Pattern matches Import:
// a mutable child of objectProto, primitives bound on it, registered
// in globals so PUSH_GLOBAL resolves `WorkerPool` directly.
//
// Used by `benchmarks/actors/saturation.st` to isolate pool drain
// capacity from main-thread producer rate: stopProcessing before
// loading mailboxes, startProcessing after, time the drain in
// between. The primitives are zero-arg, return the receiver.
namespace {
const proto::ProtoObject* prim_WorkerPool_stop(STRuntime& rt,
                                                proto::ProtoContext* /*ctx*/,
                                                const proto::ProtoObject* r,
                                                const proto::ProtoObject* const* /*a*/,
                                                int /*argc*/) {
    rt.stopProcessing();
    return r;
}
const proto::ProtoObject* prim_WorkerPool_start(STRuntime& rt,
                                                 proto::ProtoContext* /*ctx*/,
                                                 const proto::ProtoObject* r,
                                                 const proto::ProtoObject* const* /*a*/,
                                                 int /*argc*/) {
    rt.startProcessing();
    return r;
}
const proto::ProtoObject* prim_WorkerPool_paused(STRuntime& rt,
                                                  proto::ProtoContext* /*ctx*/,
                                                  const proto::ProtoObject* /*r*/,
                                                  const proto::ProtoObject* const* /*a*/,
                                                  int /*argc*/) {
    return rt.isProcessingPaused() ? PROTO_TRUE : PROTO_FALSE;
}
} // namespace

void installWorkerPoolGlobal(STRuntime& rt) {
    auto& b   = rt.bootstrap();
    auto* ctx = rt.rootCtx();

    auto* pool = const_cast<proto::ProtoObject*>(b.objectProto)
        ->newChild(ctx, /*isMutable=*/true);

    bindPrimitive(rt, pool, "stopProcessing",
                  primitiveMethod<prim_WorkerPool_stop>);
    bindPrimitive(rt, pool, "startProcessing",
                  primitiveMethod<prim_WorkerPool_start>);
    bindPrimitive(rt, pool, "isPaused",
                  primitiveMethod<prim_WorkerPool_paused>);

    auto* key = proto::ProtoString::createSymbol(ctx, "WorkerPool");
    auto* g = rt.globals();
    g->setAttribute(ctx, key, pool);
}

// F5-M3: Allocate the `Import` singleton (mutable child of objectProto), bind
// `from:` on it, and register it in globals so user code can write
// `m := Import from: 'foo'.`
void installImportGlobal(STRuntime& rt) {
    auto& b   = rt.bootstrap();
    auto* ctx = rt.rootCtx();

    // Create the Import singleton — mutable child of objectProto.
    auto* importObj = const_cast<proto::ProtoObject*>(b.objectProto)
        ->newChild(ctx, /*isMutable=*/true);

    // Bind from: on it.
    const proto::ProtoMethod importFrom = primitiveMethod<prim_Import_from>;
    bindPrimitive(rt, importObj, "from:", importFrom);

    // Register in globals so PUSH_GLOBAL resolves `Import`.
    auto* importKey = proto::ProtoString::createSymbol(ctx, "Import");
    auto* g = rt.globals();
    g->setAttribute(ctx, importKey, importObj);
}

// Exported for the hashed collections (collection_prims.cpp).
long long numericHash(proto::ProtoContext* ctx, const proto::ProtoObject* r) {
    return numericHashImpl(ctx, r);
}

proto::ProtoMethod basicNewPrimitive() { return primitiveMethod<prim_Behavior_basicNew>; }

} // namespace protoST
