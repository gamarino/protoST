// ExecutionEngine — non-recursive Smalltalk bytecode dispatcher.
//
// COOPERATIVE YIELD LIMITATION (F6 v3 v1):
//   Block invocation via direct `value` / `value:` / `value:value:` / ...
//   SEND is non-recursive (F6 v3 A2: handled inline in this engine by
//   pushing a Frame) and therefore yieldable from inside the block body.
//
//   The compiler inlines `ifTrue:`, `ifFalse:`, `ifTrue:ifFalse:`,
//   `whileTrue:`, `whileFalse:` and `to:do:` when their arguments are
//   literal blocks (Compiler::tryEmitInlinedControl), and compiles
//   `doYielding:` to a loop of `value:` sends: those bodies run in this
//   engine's frames and are yieldable. The other forms -- the same
//   selectors with a block in a variable, `do:`, `thenDo:`, `catch:` and
//   every other primitive that takes a block and evaluates it internally --
//   go through block_prims.cpp::invokeBlock, which spins up a fresh
//   recursive ExecutionEngine on the C++ stack. A `Future>>wait` inside
//   such a primitive-evaluated block blocks its worker thread the F6 v2 way
//   and is NOT cooperatively yieldable.
#include "primitives/StringSupport.h"
#include "runtime/NativeError.h"
#include "runtime/ListIndex.h"
#include "runtime/ValueFormat.h"
#include "ExecutionEngine.h"
#include "runtime/BlockCode.h"
#include "runtime/InstanceTemplate.h"
#include "runtime/IvarModifierKinds.h"
#include "runtime/ValueClass.h"

namespace protoST {
const proto::ProtoObject* raiseRejection(STRuntime& rt, proto::ProtoContext* ctx,
                                         const proto::ProtoObject* error);
// Defined in future_prims.cpp. Declared here, at namespace scope, rather than
// as a block-scope extern inside runLoop: MSVC puts a block-scope extern in the
// global namespace instead of protoST, and the link then fails.
bool appendFutureWaiter(STRuntime& rt,
                        proto::ProtoContext* ctx,
                        const proto::ProtoObject* fut,
                        const proto::ProtoObject* waiterActor);
}
#include "BytecodeModule.h"
#include "Bootstrap.h"
#include "FutureYield.h"
#include "NonLocalReturn.h"
#include "SchedDiag.h"
#include "Opcodes.h"
#include "TransientPin.h"
#include "NativeExceptionBridge.h"
#include "Interrupt.h"

#include <cassert>
#include <cstdint>
#include "debugger/DebuggerRuntime.h"
#include "protoST/STRuntime.h"
#include "protoST/primitives.h"
#include "protoCore.h"

#include <algorithm>
#include <atomic>
#include <climits>
#include <exception>
#include <cstdlib>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

// Threaded dispatch uses computed goto (`&&label`, `goto *p`), a GNU extension
// that MSVC does not provide. Clang provides it but refuses this loop: an
// indirect goto may reach every label, and Clang rejects one that would cross
// the initialisation of a local (GCC accepts it), so Clang (macOS) takes the
// switch too. Without it DISPATCH_OP() goes back to the switch: the same
// steps, one shared indirect jump.
#if defined(__GNUC__) && !defined(__clang__)
#define PROTOST_THREADED_DISPATCH 1
#else
#define PROTOST_THREADED_DISPATCH 0
#endif
#if defined(_MSC_VER)
// The L_<op> labels are only jumped to by the threaded dispatch.
#pragma warning(disable : 4102)  // unreferenced label
#endif

namespace {
// A constant PUSH_CONST can push without STRuntime::materialize: a
// SmallInteger (a tagged immediate, the same on every thread and space), or
// nullptr. Every other kind allocates on the running thread (D26) or interns
// per space.
inline const proto::ProtoObject* constImmediate(const protoST::BytecodeModule& m, std::size_t i) {
    if (m.constKind(i) != protoST::BytecodeModule::ConstKind::Integer) return nullptr;
    const long long v = m.constInteger(i);
    return proto::smallIntInRange(v) ? proto::makeSmallInt(v) : nullptr;
}
// Overflow-checked 64-bit add/subtract: the GCC/Clang builtins, and the same
// result computed by hand elsewhere.
inline bool addOverflows(long long a, long long b, long long* r) {
#if defined(__GNUC__)
    return __builtin_add_overflow(a, b, r);
#else
    if ((b > 0 && a > LLONG_MAX - b) || (b < 0 && a < LLONG_MIN - b)) return true;
    *r = a + b;
    return false;
#endif
}
inline bool mulOverflows(long long a, long long b, long long* r) {
#if defined(__GNUC__)
    return __builtin_mul_overflow(a, b, r);
#else
    // Operands are SmallIntegers (54 bits): the product of the magnitudes is
    // checked in floating point first, which is exact enough to decide.
    const double p = static_cast<double>(a) * static_cast<double>(b);
    if (p > 9.0e18 || p < -9.0e18) return true;
    *r = a * b;
    return false;
#endif
}
inline bool subOverflows(long long a, long long b, long long* r) {
#if defined(__GNUC__)
    return __builtin_sub_overflow(a, b, r);
#else
    if ((b < 0 && a > LLONG_MAX + b) || (b > 0 && a < LLONG_MIN + b)) return true;
    *r = a - b;
    return false;
#endif
}
} // namespace

namespace {
// Messages about the actor REFERENCE, answered by the proxy itself instead of
// being queued to the actor: identity and equality (so an actor can be found
// in a collection), nil tests, and printing (as "a Thing (actor)", without
// running the object's own printOn: on another thread). Everything else is
// an asynchronous message answering a Future.
bool isActorLocalSelector(const std::string& sel) {
    static const char* const kLocal[] = {
        "==", "~~", "=", "~=", "hash", "identityHash", "yourself",
        "isNil", "notNil", "ifNil:", "ifNotNil:", "ifNil:ifNotNil:", "ifNotNil:ifNil:",
        "printString", "printOn:", "displayString", "printNl", "displayNl",
        "isActor", "__wrappedObject",
    };
    for (const char* l : kLocal) if (sel == l) return true;
    return false;
}
} // namespace


namespace {
// A user-facing runtime error raised inside the dispatch loop: signalled as a
// protoST Error (catchable by on: Error do:, reported with a trace when not),
// like errors raised inside primitives.
[[noreturn]] void signalCatchable(protoST::STRuntime& rt, proto::ProtoContext* ctx,
                                  const std::string& message) {
    protoST::signalNativeError(rt, ctx, message);
    throw protoST::NativeError(message);   // not reached: Error is not resumable
}
// Kept out of line so that `push`, on every instruction's path, stays small.
#if defined(_MSC_VER)
[[noreturn]] __declspec(noinline) void signalStackOverflow(
#else
[[noreturn]] __attribute__((noinline, cold)) void signalStackOverflow(
#endif
        protoST::STRuntime& rt, proto::ProtoContext* ctx, unsigned int slots) {
    signalCatchable(rt, ctx, "operand stack overflow (" + std::to_string(slots) + " slots)");
}
} // namespace


namespace protoST {

// Defined in object_prims.cpp: run a method by name, as a send does.
const proto::ProtoObject* sendDynamic(STRuntime& rt, proto::ProtoContext* ctx,
                                      const proto::ProtoObject* recv,
                                      const proto::ProtoString* selector,
                                      const proto::ProtoObject* const* args, int argc,
                                      bool* understood);

// COL-a: build a fresh Array instance wrapping the given protoCore ProtoList.
// Defined in collection_prims.cpp; used here by the MAKE_ARRAY opcode handler.
const proto::ProtoObject* makeArrayInstance(STRuntime& rt,
                                            proto::ProtoContext* ctx,
                                            const proto::ProtoList* data);
// Explicit state II (addendum §5.3, C2): the read-only Array of a literal
// `#(...)`, used by the MAKE_LITERAL_ARRAY handler (CollectionSupport.h).
const proto::ProtoObject* makeImmutableArrayInstance(STRuntime& rt,
                                                     proto::ProtoContext* ctx,
                                                     const proto::ProtoList* data);
// Explicit state II (addendum §5.6, C5): the ValueSequence of a value literal
// `#{...}`, used by the MAKE_VALUE_SEQUENCE handler (CollectionSupport.h).
const proto::ProtoObject* makeValueSequence(STRuntime& rt, proto::ProtoContext* ctx,
                                            const proto::ProtoList* data);

namespace {

// Track 1 slice 1: process-global frame-id allocator. Every frame pushed by
// ANY ExecutionEngine on ANY thread takes the next id. 0 is the reserved
// "none" sentinel (a default-constructed Frame, or "no home recorded"), so
// the counter starts at 1. Global ids let a block's homeFrameId identify its
// home method unambiguously across engine boundaries and across the
// snapshot/restore that backs cooperative yield.
std::atomic<proto::proto_ulong> g_nextFrameId{1};

// Each thread takes ids from the global counter a block at a time, so a call
// pays a thread-local increment instead of a read-modify-write on a cache
// line shared by every worker thread. Ids stay process-globally unique; only
// their order across threads changes, and nothing compares ids by order.
constexpr proto::proto_ulong kFrameIdBlock = 4096;
thread_local proto::proto_ulong t_nextFrameId  = 0;
thread_local proto::proto_ulong t_frameIdLimit = 0;

inline proto::proto_ulong nextFrameId() {
    if (t_nextFrameId == t_frameIdLimit) {
        t_nextFrameId  = g_nextFrameId.fetch_add(kFrameIdBlock, std::memory_order_relaxed);
        t_frameIdLimit = t_nextFrameId + kFrameIdBlock;
    }
    return t_nextFrameId++;
}

// F6 v3 E3: per-frame slot geometry.
//
// The frame stack is backed by the engine context's automaticLocals (a flat,
// GC-traced array). Each frame needs a FIXED region size decided at push
// time; the region must fit in automaticLocals, which grows on demand
// (ensureEngineSlots, TransientPin.h).
//
// localCount: scan the module's bytecode for the highest local-slot index
//   referenced by PUSH_LOCAL / STORE_LOCAL, take +1, and floor it at the
//   module's declared argCount and a small minimum. The legacy engine grew
//   `locals` lazily via ensureLocal; this pre-computes the same ceiling.
// maxStack: the deepest point of the module's code, from the stack effect of
//   each instruction, floored at 48 slots
//   (BytecodeModule::operandStackCapacity).
constexpr unsigned int kMinLocals    = 4;

// F6 v3 E3: thread-local high-water mark into the engine context's
// automaticLocals. A ProtoContext is per-thread, but several ExecutionEngines
// can nest on the SAME thread's C++ stack on the SAME context — e.g. a
// primitive (`ifTrue:`, `thenDo:`, `whileTrue:`, `value`) called from inside
// an opcode handler spins up a fresh ExecutionEngine via invokeBlock(). Each
// engine therefore cannot assume slot 0 is free: it must pack its frame
// regions ABOVE whatever the outer engines already occupy.
//
// g_slotCursor is the next free slot on the current thread. pushFrame
// allocates [cursor, cursor+regionSize) and advances it; popping a frame
// rewinds it. Because engines nest strictly (LIFO) on the C++ stack, the
// cursor is a correct shared allocator: a nested engine sees the cursor
// already advanced past the outer engine's live frames, and on return the
// outer engine's cursor is exactly where it left it.
//
// Cooperative yield clears frames_ and rewinds the cursor by the engine's
// own consumed span (cursor - slotBase_); a resumed engine re-allocates from
// the cursor as restoreFrames rebuilds the stack.
thread_local unsigned int g_slotCursor = kFrameRegionBase;

// 2026-05-24 ergonomics: build a short receiver descriptor for inclusion in
// doesNotUnderstand error messages. Without it the user sees only the
// selector ("doesNotUnderstand: foo") with no hint about WHAT failed; with
// it the user sees the receiver's class name ("doesNotUnderstand: foo
// (receiver class: Counter)"). For SmallInteger / String / Boolean / Float
// / nil — protoCore tagged primitives without an attribute-backed class —
// fall back to a builtin name; for everything else walk the prototype chain
// to the entry that owns `__class_name__` (every user class stamps this).
// Returns an empty string when the receiver is null/PROTO_NONE/unclassifiable
// — the caller composes the bare "doesNotUnderstand: <sel>" form in that case.
inline std::string describeReceiverForDNU(proto::ProtoContext* ctx,
                                          const proto::ProtoObject* recv,
                                          const proto::ProtoString* classNameSym) {
    if (!recv || recv == PROTO_NONE) return " (receiver: nil)";
    if (recv->isInteger(ctx)) {
        return proto::isSmallInt(recv) ? " (receiver class: SmallInteger)" : " (receiver class: LargeInteger)";
    }
    if (recv->isString(ctx)) {
        const proto::ProtoString* s = recv->asString(ctx);
        return (s && reinterpret_cast<const proto::ProtoString*>(recv)->isSymbol())
            ? " (receiver class: Symbol)" : " (receiver class: String)";
    }
    if (recv->isBoolean(ctx))  return " (receiver class: Boolean)";
    if (recv->isByteBuffer(ctx)) return " (receiver class: ByteArray)";
    if (recv->isFloat(ctx))    return " (receiver class: Float)";
    if (classNameSym) {
        // The receiver is a class object: the message went to the class side.
        const proto::ProtoObject* own = recv->getOwnAttributeDirect(ctx, classNameSym);
        if (own && own != PROTO_NONE) {
            if (const proto::ProtoString* s = own->asString(ctx))
                return " (receiver class: " + s->toStdString(ctx) + " class)";
        }
        const proto::ProtoObject* cname = recv->getAttribute(ctx, classNameSym);
        if (cname && cname != PROTO_NONE) {
            const proto::ProtoString* s = cname->asString(ctx);
            if (s) {
                std::string out = " (receiver class: ";
                out += s->toStdString(ctx);
                out += ")";
                return out;
            }
        }
    }
    return " (receiver class: unknown)";
}

// 2026-05-24 perf: the per-call bytecode rescan moved to
// `BytecodeModule::cachedLocalCount` (lazy memoised on the module).
// The engine still owns the `kMinLocals` floor, so the wrapper here
// adds it on top of the cached scan result.
inline unsigned int computeLocalCount(const BytecodeModule& m, unsigned int argc) {
    return std::max(m.cachedLocalCount(argc), kMinLocals);
}

// Operand-stack capacity of a frame: the module's deepest point, floored at
// 48 slots. A brace array of 49+ elements and an expression nested 49+ levels
// deep both overflowed the fixed 48 slots frames had before.
inline unsigned int computeMaxStack(const BytecodeModule& m) {
    return m.operandStackCapacity();
}

} // namespace

// F6 v3 E5: definition of the thread-local transient-pin scratch cursor
// declared `extern` in TransientPin.h. Counts CONSUMED scratch slots; the
// scratch region is the bottom kScratchSlots slots of automaticLocals,
// filled from its top downward, and frame regions start above it at
// kFrameRegionBase (0.6.2; before, the scratch region was the top of a
// pre-sized 1 M-slot array).
thread_local unsigned int g_scratchCursor = 0;

// Compile-time consistency: the scratch geometry in TransientPin.h must match
// this engine's slot capacity, or a primitive would pin into slots the
// engine believes are free frame storage. ExecutionEngine::kSlotCapacity is
// asserted equal to kEngineSlotCapacity inside pushFrame (a member function
// with access to the private constant).
static_assert(kEngineSlotCapacity == (1u << 20),
              "TransientPin scratch geometry assumes a 2^20-slot engine context");

// D8 (MNT-b2): per-thread registry of live ExecutionEngine instances.
//
// Engines nest strictly LIFO on the C++ stack — invokeBlock and user-method
// dispatch each spin a fresh nested engine, run it to completion, and destroy
// it before their own caller continues. Every engine registers itself here for
// its whole lifetime (ctor → push_back, dtor → erase). `homeFrameAlive` scans
// the registry to answer "is the method activation with this frameId still on
// the call chain anywhere on this thread?" — a `^` whose home is NOT found is a
// dead-home non-local return and must signal a catchable `BlockCannotReturn`
// rather than throw an uncatchable C++ exception that would unwind past
// `on:do:` handlers before anyone could convert it.
static thread_local std::vector<ExecutionEngine*> g_liveEngines;

// ---------------------------------------------------------------------------
// F6 v3 E3: slot accessors. Every ProtoObject* a frame touches is read/written
// through the engine context's automaticLocals so the GC sees it.
// ---------------------------------------------------------------------------

// A frame's region lies inside the array: pushFrame grew it to the region's
// end (ensureEngineSlots) and it never shrinks while the frame lives. The
// accessors index it directly (0.10.0; protoCore's checked accessors tested
// the bounds on every access); a debug build asserts.
const proto::ProtoObject*
ExecutionEngine::getLocal(const Frame& f, unsigned int i) const {
    assert(localsBase(f) + i < ctx_->getAutomaticLocalsCount());
    return ctx_->getAutomaticLocals()[localsBase(f) + i];
}
void
ExecutionEngine::setLocal(const Frame& f, unsigned int i,
                          const proto::ProtoObject* v) {
    assert(localsBase(f) + i < ctx_->getAutomaticLocalsCount());
    ctx_->getAutomaticLocals()[localsBase(f) + i] = v;
}
const proto::ProtoObject*
ExecutionEngine::getSelf(const Frame& f) const {
    assert(f.baseSlot + 1 < ctx_->getAutomaticLocalsCount());
    return ctx_->getAutomaticLocals()[f.baseSlot + 1];
}
void
ExecutionEngine::setSelf(const Frame& f, const proto::ProtoObject* v) {
    ctx_->setAutomaticLocal(f.baseSlot + 1, v);
}
const proto::ProtoObject*
ExecutionEngine::getCaptured(const Frame& f) const {
    const proto::ProtoObject* v = ctx_->getAutomaticLocal(f.baseSlot + 0);
    if (!f.capturedPending) return v;
    const proto::ProtoObject* captured = v->getOwnAttributeDirect(ctx_, bs_.sym.captured);
    if (!captured) captured = PROTO_NONE;
    ctx_->setAutomaticLocal(f.baseSlot + 0, captured);
    f.capturedPending = false;
    return captured;
}
void
ExecutionEngine::setCaptured(const Frame& f, const proto::ProtoObject* v) {
    ctx_->setAutomaticLocal(f.baseSlot + 0, v);
    f.capturedPending = false;
}
// The failures of the inline push / pop / peek (ExecutionEngine.h).
void
ExecutionEngine::operandStackOverflow(const Frame& f) {
    signalStackOverflow(rt_, ctx_, f.maxStack);
}
void
ExecutionEngine::operandStackUnderflow(const char* what) {
    throw NativeError(what);
}
const proto::ProtoObject*
ExecutionEngine::opAt(const Frame& f, unsigned int depth) const {
    // depth 0 == top of stack.
    return ctx_->getAutomaticLocal(opStackBase(f) + f.sp - 1 - depth);
}
// The element gather of MAKE_LITERAL_ARRAY and MAKE_VALUE_SEQUENCE, the same
// as MAKE_ARRAY's (which keeps its own copy, so its instruction sequence does
// not change). Rooting: the n values stay in their operand slots, reachable,
// until the list holding them exists; the list is held by `pin` from its
// birth and re-pinned after each append (appendLast allocates, and the GC
// may run there); only then are the operands popped. The caller keeps `pin`
// alive across the birth that consumes the list, and its handler ends with
// DISPATCH_SCOPED() (S25). Out of line on purpose (ExecutionEngine.h).
const proto::ProtoList*
ExecutionEngine::gatherOperandList(proto::ProtoContext* ctx, Frame& f, unsigned int n,
                                   TransientPin& pin, const char* insufficient) {
    if (f.sp < n) throw NativeError(insufficient);
    const proto::ProtoList* data = ctx->newList();
    pin.reset(reinterpret_cast<const proto::ProtoObject*>(data));
    for (unsigned int i = 0; i < n; ++i) {
        const proto::ProtoObject* v = opAt(f, n - 1 - i);
        data = data->appendLast(ctx, v ? v : PROTO_NONE);
        pin.reset(reinterpret_cast<const proto::ProtoObject*>(data));
    }
    for (unsigned int i = 0; i < n; ++i) pop(f);
    return data;
}

// ---------------------------------------------------------------------------
// Instance-variable write groups
//
// The compiler turns a run `v1 := e1. ... vn := en.` of instance-variable
// assignments, whose values after the first can neither run code nor observe
// `self`, into IVAR_GROUP ... IVAR_GROUP_END (Compiler::tryEmitInstVarGroup).
// At the first write the engine decides, once, whether to group: it declines
// when a debugger is attached (a step or a breakpoint inside the run could
// show `self` between the writes). When it groups, each IVAR_GROUP leaves its
// value on the operand stack (rooted there) without writing it, and
// IVAR_GROUP_END publishes the whole run as one new version of `self`
// (ProtoObject::setAttributes): one snapshot and one publication instead of
// one per variable, atomic to other threads. When it declines, every write
// is STORE_INSTVAR's write at its own position. Both ways the run leaves the
// same operand stack: its values until IVAR_GROUP_END, then the last one.
//
// The only instruction inside a run that can run code is a SmallInteger
// fast-path operator (BIN_INT_*) that misses and sends its message; before
// that send the pending writes are written one by one (flushInstVarGroup) and
// the rest of the run continues per write, so the message sees what the
// per-write path shows. A write by another thread between the first write of
// a run and its publication is ordered before or after the whole run, as it
// could be ordered around a single write. If the thread is terminated in the
// middle of a run, which of its writes survive is indeterminate (none or all
// of the pending ones).
// ---------------------------------------------------------------------------

void
ExecutionEngine::storeInstVar(proto::ProtoContext* ctx, const Frame& f, uint32_t nameConst,
                              const proto::ProtoObject* val) {
    // STORE_INSTVAR's write. The interned name is perennial; `val` is rooted
    // on the operand stack.
    auto* sym = f.m->ivSymbol(ctx, nameConst);
    const proto::ProtoObject* self = getSelf(f);
    if (!self || self == PROTO_NONE)
        throw NativeError("STORE_INSTVAR self is null");
    // A mutable receiver is updated in place and answered. Any other answer
    // means the receiver is immutable and the write did not happen; refuse
    // it rather than lose it (the compiler already rejects instance-variable
    // assignment in BlockClosure methods; a method installed on BlockClosure
    // from a block made elsewhere still reaches it).
    if (self->setAttribute(ctx, sym, val) != self)
        refuseImmutableStore(ctx, *f.m, nameConst, self);
}

void
ExecutionEngine::refuseImmutableStore(proto::ProtoContext* ctx, const BytecodeModule& m,
                                      uint32_t nameConst, const proto::ProtoObject* self) {
    // Cold: reached only after the write was refused. A value's field gets
    // V13 (spec §5.6, §12); any other immutable receiver the
    // immutable-receiver text.
    const std::string name = m.constSymbol(nameConst);
    std::string text = valueWriteRefusalText(rt_, ctx, self, name);
    if (text.empty())
        text = immutableReceiverText("cannot assign to", IvarModifier::Plain, name,
                                     ivarOwnerDescription(ctx, self));
    signalErrorNamed(rt_, ctx, "ModificationForbidden", text);
}

void
ExecutionEngine::storeConstInstVar(proto::ProtoContext* ctx, const Frame& f, uint32_t nameConst,
                                   const proto::ProtoObject* val) {
    // STORE_CONST_INSTVAR's write (explicit-state spec §6.2, plan D-c). A
    // constant is unset while its own attribute is absent or holds nil; the
    // store is a CAS from unset, so a constant is set at most once, by one
    // writer, whatever the threads. Errors are signalled in place, so an
    // on:do: in the method's caller catches them by class (pre-flight ruling
    // C1); nothing is written when the signal returns.
    auto* sym = f.m->ivSymbol(ctx, nameConst);
    const proto::ProtoObject* self = getSelf(f);
    if (!self || self == PROTO_NONE)
        throw NativeError("STORE_CONST_INSTVAR self is null");
    if (!val) val = PROTO_NONE;
    // `val` and `self` stay rooted in their frame slots; the pin covers the
    // value across the signal, whose handler runs on top of this frame.
    TransientPin pinVal(ctx, val);
    auto isUnset = [&] {
        const proto::ProtoObject* cur = self->getOwnAttributeDirect(ctx, sym);
        return !cur || cur == PROTO_NONE;
    };
    auto owner = [&] { return ivarOwnerDescription(ctx, self); };
    if (val == PROTO_NONE) {
        // Storing nil into an unset constant changes nothing.
        if (isUnset()) return;
    } else {
        // Absent first, then an explicit nil (as prim_Atom_cas): a constant
        // never becomes unset again, so when both fail it was set.
        if (self->setAttributeIfEqual(ctx, sym, nullptr, val)
            || self->setAttributeIfEqual(ctx, sym, PROTO_NONE, val))
            return;
        if (isUnset()) {
            // The CAS cannot write an immutable receiver.
            signalErrorNamed(rt_, ctx, "ModificationForbidden",
                             immutableReceiverText("cannot assign to", IvarModifier::Constant,
                                                   f.m->constSymbol(nameConst), owner()));
            return;
        }
    }
    signalErrorNamed(rt_, ctx, "ModificationForbidden",
                     "the constant '" + f.m->constSymbol(nameConst) + "' of " + owner()
                     + " is already set; nothing was written");
}

std::string
ExecutionEngine::ivarOwnerDescription(proto::ProtoContext* ctx,
                                      const proto::ProtoObject* self) const {
    // `an Account`: the class-name form of printString's default.
    return articleAndClassName(rt_, ctx, self);
}

const proto::ProtoObject*
ExecutionEngine::unsetConstantRead(proto::ProtoContext* ctx, const Frame& f, uint32_t nameConst) {
    // PUSH_CONST_INSTVAR's slow path (explicit-state spec §6.2): the constant
    // is unset. Signal M14 in place (pre-flight ruling C1). The name is
    // copied and `self` read before the signal, whose handler runs on top of
    // this frame; the signal helper pins the receiver.
    const proto::ProtoObject* self = getSelf(f);
    const std::string name = f.m->constSymbol(nameConst);
    return signalUnsetConstantError(rt_, ctx, self, name);
}

const proto::ProtoObject*
ExecutionEngine::storeOnceInstVar(proto::ProtoContext* ctx, const Frame& f, uint32_t nameConst,
                                  const proto::ProtoObject* val) {
    // STORE_ONCE_INSTVAR's write (explicit-state spec §6.3, plan D-c). A
    // write-once variable is unset while its own attribute is absent or
    // holds nil; the store is a CAS from unset, so the variable is set at
    // most once, by one writer, whatever the threads. A write that finds it
    // set is judged by the installed value's `=`, on this thread, with no
    // lock held. Errors are signalled in place (pre-flight ruling C1).
    //
    // Everything read from `f` is read before the first send: the `=` send
    // and a signal's handler run Smalltalk code, which may grow `frames_`.
    //
    // The `=` send runs in a nested engine (sendDynamic), and `wait` never
    // yields (FutureYield) while more than one engine is live on the thread
    // (future_prims.cpp, prim_Future_wait: it helps instead). That is what
    // keeps an actor from suspending in the middle of this store, between
    // the popped `v` and the `x -> w` replacement, which a frame snapshot
    // could not resume. A change to that yield policy must keep it so.
    auto* sym = f.m->ivSymbol(ctx, nameConst);
    const proto::ProtoObject* self = getSelf(f);
    if (!self || self == PROTO_NONE)
        throw NativeError("STORE_ONCE_INSTVAR self is null");
    const std::string name = f.m->constSymbol(nameConst);
    if (!val) val = PROTO_NONE;
    // `self` stays rooted in its frame slot; the pins cover the written
    // and the installed values across the `=` send and the signal.
    TransientPin pinVal(ctx, val);
    auto current = [&]() -> const proto::ProtoObject* {
        const proto::ProtoObject* cur = self->getOwnAttributeDirect(ctx, sym);
        return cur ? cur : PROTO_NONE;
    };
    // nil never replaces a value: the assignment answers what is there.
    if (val == PROTO_NONE) return current();
    // Absent first, then an explicit nil (as prim_Atom_cas).
    if (self->setAttributeIfEqual(ctx, sym, nullptr, val)
        || self->setAttributeIfEqual(ctx, sym, PROTO_NONE, val))
        return val;
    const proto::ProtoObject* w = current();
    if (w == PROTO_NONE) {
        // A write-once variable never becomes unset again once set, so a
        // CAS that fails on an unset variable met an immutable receiver.
        signalErrorNamed(rt_, ctx, "ModificationForbidden",
                         immutableReceiverText("cannot assign to", IvarModifier::WriteOnce, name,
                                               ivarOwnerDescription(ctx, self)));
        return PROTO_NONE;   // defensive: the signal is not resumable
    }
    if (w == val) return w;
    TransientPin pinW(ctx, w);
    // `w = val`, late-bound on the installed value, as a send would be: a
    // receiver that does not understand `=` goes through
    // doesNotUnderstand:, whose answer is then the comparison's.
    const proto::ProtoObject* args[1] = { val };
    bool understood = false;
    const proto::ProtoObject* answer =
        sendDynamic(rt_, ctx, w, bs_.sym.equal, args, 1, &understood);
    if (!understood)
        answer = sendDoesNotUnderstand(rt_, ctx, w, "=", args, 1);
    // A non-Boolean signals NonBooleanReceiver; a handler's resumption
    // value decides, as for any condition.
    if (loopConditionIsTrue(rt_, ctx, answer ? answer : PROTO_NONE, "="))
        return w;
    signalErrorNamed(rt_, ctx, "ModificationForbidden",
                     "the write-once variable '" + name + "' of "
                     + ivarOwnerDescription(ctx, self)
                     + " already holds a different value; nothing was written");
    // Not reached by a resumption: ModificationForbidden is not resumable
    // (`e resume:` raises IllegalResumeAttempt; once-unequal-not-resumable.st),
    // and retry, return: and an unhandled error all unwind past this frame.
    // A defensive fallthrough only, answering the variable's value.
    return w;
}

const proto::ProtoObject*
ExecutionEngine::newClosure(proto::ProtoContext* ctx, const Frame& f, unsigned int blockIdx,
                           const proto::ProtoObject* capD) {
    const proto::ProtoObject* bcPtrObj = blockCodeRefFor(rt_, ctx, f.m->block(blockIdx));
    TransientPin pinBcPtr(ctx, bcPtrObj);
    const proto::ProtoObject* homeObj =
        ctx->fromLong(static_cast<long long>(f.homeFrameId));
    TransientPin pinHome(ctx, homeObj);
    // A clone of the closure template (Bootstrap.h): the four writes
    // replace its slots, so every closure shares one parent link and shape.
    const proto::ProtoObject* bare = bs_.closureTemplate;
    const proto::ProtoObject* creatorSelf = getSelf(f);
    const proto::ProtoString* names[4] = {
        bs_.sym.bcPtr, bs_.sym.captured, bs_.sym.homeFrame, bs_.sym.blockSelf };
    const proto::ProtoObject* values[4] = {
        bcPtrObj,
        (capD && capD != PROTO_NONE) ? capD : PROTO_NONE,
        homeObj,
        creatorSelf ? creatorSelf : PROTO_NONE };
    return bare->setAttributes(ctx, 4, names, values);
}

// ---------------------------------------------------------------------------
// De-optimisation of inlined value conditionals (Opcodes.h, DEOPT_ENTER).
//
// `r ifTrue: [...]`, `r and: [...]` and the rest of the family are compiled
// inline; when `r` is not a Boolean the expression is sent for real, with
// closures compiled from the block literals, so the receiver's own method or
// its doesNotUnderstand: gets the message the source wrote. Those closures
// use variables that, inlined, are plain slots of this frame, and the
// receiver may keep a closure and evaluate it at any later time, on any
// thread. So the closures must share those variables with the frame, as real
// closures would, for as long as either lives.
//
// DEOPT_ENTER does that by moving each temporary a closure uses into a
// dictionary of the scope that declares it, the binding real closures would
// have had: the frame's own temporaries go into one dictionary per
// activation, the temporaries of an inlined block with temporaries into one
// per entry of that block (the block's entry code resets its slots with
// RESET_LOCAL, so the next entry starts fresh variables while a closure keeps
// the previous ones). The dictionaries are chained in the lexical order of
// their scopes, outermost nearest the frame's captured dict, so a closure
// resolves every name to the innermost declaration, as the compiler did. The
// slot then holds a forward naming the dictionary and the variable;
// PUSH_SHARED_LOCAL and STORE_SHARED_LOCAL follow it once the frame is marked
// (Frame::deoptForwarded), so the frame and the closures read and write the
// same variable from then on. Arguments cannot be assigned, so the box, a
// child of the innermost dictionary that the closures receive as their
// captured dict, holds copies of the ones they read.
//
// A scope's dictionary is created the first time a conditional in it
// de-optimises, together with those of the scopes enclosing it, so a
// dictionary's parent is always the dictionary of the enclosing scope's
// current activation. Programs whose conditionals always see Booleans never
// reach this code. The test of the frame mark is made only by the accesses
// of slots some conditional may forward (PUSH_SHARED_LOCAL,
// STORE_SHARED_LOCAL); every other PUSH_LOCAL / STORE_LOCAL tests nothing.
// ---------------------------------------------------------------------------

const proto::ProtoObject*
ExecutionEngine::deoptForwardOf(proto::ProtoContext* ctx, const proto::ProtoObject* v) const {
    // getFirstParent answers PROTO_NONE for anything that is not an object
    // cell (an embedded value, a string, a list), so any slot value is safe.
    if (!v) return nullptr;
    return v->getFirstParent(ctx) == bs_.deoptForwardProto ? v : nullptr;
}

const proto::ProtoObject*
ExecutionEngine::readForwardedLocal(proto::ProtoContext* ctx, const Frame& f,
                                    unsigned int slot) const {
    const proto::ProtoObject* v = getLocal(f, slot);
    const proto::ProtoObject* fwd = deoptForwardOf(ctx, v);
    if (!fwd) return v;
    const proto::ProtoObject* dict = fwd->getOwnAttributeDirect(ctx, bs_.sym.deoptDict);
    const auto* name = reinterpret_cast<const proto::ProtoString*>(
        fwd->getOwnAttributeDirect(ctx, bs_.sym.deoptName));
    const proto::ProtoObject* r = dict->getOwnAttributeDirect(ctx, name);
    return r ? r : PROTO_NONE;
}

void
ExecutionEngine::writeForwardedLocal(proto::ProtoContext* ctx, const Frame& f,
                                     unsigned int slot, const proto::ProtoObject* v) {
    const proto::ProtoObject* fwd = deoptForwardOf(ctx, getLocal(f, slot));
    if (!fwd) { setLocal(f, slot, v); return; }
    const proto::ProtoObject* dict = fwd->getOwnAttributeDirect(ctx, bs_.sym.deoptDict);
    const auto* name = reinterpret_cast<const proto::ProtoString*>(
        fwd->getOwnAttributeDirect(ctx, bs_.sym.deoptName));
    const_cast<proto::ProtoObject*>(dict)->setAttribute(ctx, name, v);
}

void
ExecutionEngine::deoptEnter(proto::ProtoContext* ctx, Frame& f, unsigned int entry) {
    const BytecodeModule::DeoptEntry& e = f.m->deoptEntry(entry);
    const proto::ProtoObject* capD = getCaptured(f);
    const proto::ProtoObject* parent =
        (capD && capD != PROTO_NONE) ? capD : bs_.objectProto;
    // The scope dictionaries, outermost first. Each lives in its frame slot
    // (a frame value, so rooted) as soon as it is made.
    for (uint32_t dictSlot : e.scopeDictSlots) {
        const proto::ProtoObject* d = getLocal(f, dictSlot);
        if (!d || d == PROTO_NONE) {
            d = parent->newChild(ctx, /*isMutable=*/true);
            setLocal(f, dictSlot, d);
        }
        parent = d;
    }
    // Move each shared temporary into its scope's dictionary, unless an
    // earlier conditional of this activation of that scope already did.
    for (const auto& l : e.locals) {
        if (l.scope == BytecodeModule::DeoptLocal::kReadOnly) continue;
        const proto::ProtoObject* v = getLocal(f, l.slot);
        if (f.deoptForwarded && deoptForwardOf(ctx, v)) continue;
        const proto::ProtoObject* dict = getLocal(f, e.scopeDictSlots.at(static_cast<size_t>(l.scope)));
        const proto::ProtoString* name = f.m->constSym(ctx, l.nameConst);
        const_cast<proto::ProtoObject*>(dict)->setAttribute(ctx, name, v ? v : PROTO_NONE);
        // The forward: an immutable object naming the dictionary and the
        // variable. It replaces the value in the slot, which the dictionary
        // now holds.
        const proto::ProtoObject* bare = bs_.deoptForwardProto->newChild(ctx, /*isMutable=*/false);
        TransientPin pinBare(ctx, bare);
        const proto::ProtoString* keys[2] = { bs_.sym.deoptDict, bs_.sym.deoptName };
        const proto::ProtoObject* vals[2] = {
            dict, reinterpret_cast<const proto::ProtoObject*>(name) };
        setLocal(f, l.slot, bare->setAttributes(ctx, 2, keys, vals));
        f.deoptForwarded = true;
    }
    // The box: copies of the arguments the closures read.
    const proto::ProtoObject* box = parent->newChild(ctx, /*isMutable=*/true);
    TransientPin pinBox(ctx, box);
    std::vector<const proto::ProtoString*> names;
    std::vector<const proto::ProtoObject*> values;
    for (const auto& l : e.locals) {
        if (l.scope != BytecodeModule::DeoptLocal::kReadOnly) continue;
        names.push_back(f.m->constSym(ctx, l.nameConst));
        const proto::ProtoObject* v = getLocal(f, l.slot);
        values.push_back(v ? v : PROTO_NONE);   // frame values: rooted
    }
    if (!names.empty())
        box->setAttributes(ctx, static_cast<unsigned>(names.size()), names.data(), values.data());
    setLocal(f, e.boxSlot, box);
}

void
ExecutionEngine::flushInstVarGroup(proto::ProtoContext* ctx, Frame& f) {
    const uint16_t pending = f.ivGroupPending;
    f.ivGroupActive = false;
    f.ivGroupPending = 0;
    for (uint16_t k = 0; k < pending; ++k) {
        const auto& e = f.m->instVarGroupEntry(f.ivGroupFirst + k);
        storeInstVar(ctx, f, e.nameConst,
                     ctx_->getAutomaticLocal(opStackBase(f) + f.ivGroupBase + k));
    }
}

// D8 (MNT-b2): registry-managed lifetime. Each engine joins g_liveEngines on
// construction and leaves on destruction. The vector grows/shrinks LIFO with
// the C++ engine nesting, so an erase is always of the back element in the
// common case; a defensive search-and-erase handles any non-LIFO surprise.
// Per-thread frame-stack buffer pool (see ExecutionEngine.h — framePool_).
thread_local std::vector<std::vector<ExecutionEngine::Frame>>
    ExecutionEngine::framePool_;

// K18: see EntryContext in ExecutionEngine.h. The child contexts live
// EntryContexts opened on this thread, with their runtime: protoST's own too,
// so an entry nested in another (importModuleFile -> loadModuleFromFile, a
// send that imports) runs on the same child instead of opening another.
namespace {
struct EntryChild { const STRuntime* rt; const proto::ProtoContext* ctx; };
thread_local std::vector<EntryChild> t_entryChildren;
}  // namespace

bool EntryContext::isProtoSTContext(const STRuntime& rt, const proto::ProtoContext* ctx) {
    if (ctx == rt.rootCtx()) return true;
    for (const ExecutionEngine* e : g_liveEngines)
        if (&e->rt_ == &rt && e->ctx_ == ctx) return true;
    for (const EntryChild& c : t_entryChildren)
        if (c.rt == &rt && c.ctx == ctx) return true;
    return false;
}

EntryContext::EntryContext(STRuntime& rt, proto::ProtoContext* ctx) : ctx_(ctx) {
    if (isProtoSTContext(rt, ctx)) return;
    // The child's array is its own: frames start at the region base and pins
    // at the top of its scratch region, whatever the thread's cursors stand at
    // in the contexts below. No pin or frame of those contexts is released
    // while this entry runs (they are below it on the C++ stack), so the
    // cursors are simply saved here and put back in the destructor.
    t_entryChildren.reserve(t_entryChildren.size() + 1);   // may throw: nothing opened yet
    own_.emplace(ctx->space, ctx);
    ctx_ = &*own_;
    t_entryChildren.push_back(EntryChild{ &rt, ctx_ });
    savedSlotCursor_    = g_slotCursor;
    savedScratchCursor_ = g_scratchCursor;
    g_slotCursor    = kFrameRegionBase;
    g_scratchCursor = 0;
}

EntryContext::~EntryContext() {
    if (!own_) return;
    t_entryChildren.pop_back();   // entries nest strictly with the C++ stack
    g_slotCursor    = savedSlotCursor_;
    g_scratchCursor = savedScratchCursor_;
    // own_ is destroyed next and anchors the return value in the caller's
    // context (~ProtoContext).
}

const proto::ProtoObject* EntryContext::leave(const proto::ProtoObject* result) {
    if (own_) own_->returnValue = result;
    return result;
}

ExecutionEngine::ExecutionEngine(STRuntime& rt)
    : rt_(rt), bs_(rt.bootstrap()), dbg_(rt.debugger()) {
    g_liveEngines.push_back(this);
    // Borrow a frame-stack buffer from the per-thread pool. The borrowed
    // vector keeps the capacity a previous engine grew it to, so
    // runWithArgs's reserve() does not malloc. clear() empties it without
    // releasing that capacity.
    if (!framePool_.empty()) {
        frames_ = std::move(framePool_.back());
        framePool_.pop_back();
        frames_.clear();
    }
}

ExecutionEngine::~ExecutionEngine() {
    // Return the frame-stack buffer to the per-thread pool, capacity intact,
    // for the next engine on this thread to reuse.
    frames_.clear();
    framePool_.push_back(std::move(frames_));
    for (std::size_t i = g_liveEngines.size(); i-- > 0; ) {
        if (g_liveEngines[i] == this) {
            g_liveEngines.erase(g_liveEngines.begin() +
                                static_cast<std::ptrdiff_t>(i));
            return;
        }
    }
}

std::size_t
ExecutionEngine::liveEnginesOnThisThread() {
    return g_liveEngines.size();
}

bool
ExecutionEngine::homeFrameAlive(proto::proto_ulong frameId) {
    if (frameId == 0) return false;
    for (ExecutionEngine* e : g_liveEngines) {
        for (const Frame& f : e->frames_) {
            if (f.frameId == frameId) return true;
        }
    }
    return false;
}

void
ExecutionEngine::pushFrame(const BytecodeModule* m,
                           const proto::ProtoObject* self,
                           const proto::ProtoObject* captured,
                           const proto::ProtoObject* const* args,
                           unsigned int argc,
                           proto::proto_ulong homeFrameId) {
    // Allocate this frame's region from the shared thread-local cursor so it
    // never overlaps an outer (nested-engine) frame's region.
    const unsigned int baseSlot   = g_slotCursor;
    const unsigned int localCount = computeLocalCount(*m, argc);
    const unsigned int maxStack   = computeMaxStack(*m);
    const unsigned int regionEnd  = baseSlot + kHeaderSlots + localCount + maxStack;
    // Frame regions start at kFrameRegionBase, above the transient-pin
    // scratch region, and end at kFrameRegionLimit, the array's maximum.
    if (regionEnd > kFrameRegionLimit)
        throw NativeError("engine slot region exhausted");
    // Grow the array if this region does not fit yet (one compare on the
    // common path). Growing reallocates it, so the raw pointer is read after.
    ensureEngineSlots(ctx_, regionEnd);

    // Nothing below throws once the frame is on the stack (built in place).
    Frame& fr     = frames_.emplace_back();
    fr.m          = m;
    fr.baseSlot   = baseSlot;
    fr.localCount = localCount;
    fr.maxStack   = maxStack;
    // Track 1 slice 1: assign frame identity. homeFrameId == 0 means "I am my
    // own home" — a method or top-level frame returns from itself. A non-zero
    // homeFrameId is a block frame inheriting its creating method's home, so
    // an `^` inside it returns from that method.
    fr.frameId     = nextFrameId();
    fr.homeFrameId = (homeFrameId == 0) ? fr.frameId : homeFrameId;
    // F6 v3 E5: the engine's slot capacity and the TransientPin scratch
    // geometry must agree — pushFrame is a member function so it can see the
    // private constant. Transient pins occupy the bottom kScratchSlots slots
    // (slots 0 and 1 hold their overflow chain, TransientPin.h); frame regions
    // occupy [kFrameRegionBase, kFrameRegionLimit).
    static_assert(kSlotCapacity == kEngineSlotCapacity,
                  "engine kSlotCapacity must equal TransientPin kEngineSlotCapacity");

    // 2026-05-24 perf: tight-loop init via the raw automaticLocals array.
    // The previous version called `ctx_->setAutomaticLocal(s, PROTO_NONE)`
    // per slot, paying its bounds check on every iteration even though
    // the region was already validated above. For fib's ~10-slot region
    // × 75K calls this was visible per-call overhead. The array holds at
    // least regionEnd slots (ensured just above), so the direct write is
    // safe.
    //
    // Only the header and the locals are written (locals start nil). The
    // operand stack is not (0.10.0; it was most of the fill, 48 slots or
    // more per call): every read of it stops at `sp` (pop, peek, opAt, the
    // debugger's and the yield's copies), and a value left in it by an
    // earlier frame cannot dangle, because protoCore scans the whole
    // automaticLocals array as roots, so that value is still alive. The
    // cost is memory: such a value is over-retained until overwritten.
    // Before 0.10.0 the next call cleared it; now a dead object left by a
    // popped deep frame stays reachable for the whole life of a later
    // frame whose region covers its slot and whose `sp` never reaches it
    // (a large temporary built before a long-running loop lives as long as
    // the loop). protoST has no weak references or finalizers, so no
    // program can observe it. If it ever matters: clear on pop, up to a
    // high-water mark recorded by `push`.
    const proto::ProtoObject** slots = ctx_->getAutomaticLocals();
    slots += baseSlot;
    slots[0] = captured ? captured : PROTO_NONE;
    slots[1] = self ? self : PROTO_NONE;
    static_assert(kHeaderSlots == 2);
    slots += kHeaderSlots;
    // The arguments are locals 0..argc-1.
    unsigned int i = 0;
    for (; i < argc; ++i) slots[i] = args[i] ? args[i] : PROTO_NONE;
    for (; i < localCount; ++i) slots[i] = PROTO_NONE;

    g_slotCursor = regionEnd;
}

// F6 v3 E3: pop the top frame and rewind the shared slot cursor by exactly
// its region size. Frames are pushed/popped strictly LIFO, so the cursor
// always rewinds to the popped frame's baseSlot.
void
ExecutionEngine::popFrame() {
    if (frames_.empty()) return;
    const Frame& top = frames_.back();
    g_slotCursor = top.baseSlot;   // == g_slotCursor - frameRegionSize(top)
    frames_.pop_back();
}

const proto::ProtoObject*
ExecutionEngine::quickNew(proto::ProtoContext* ctx, const BytecodeModule* sub,
                          const proto::ProtoObject* holder,
                          const proto::ProtoObject* recv,
                          const proto::ProtoObject** initPending) {
    // Both messages are looked up, as the two sends would: a class that
    // redefines either one is honoured on the next `new`.
    const auto& code = sub->bytes();
    const proto::ProtoObject* alloc = holder->getAttribute(
        ctx, sub->constSym(ctx, code[BytecodeModule::kNewBasicNewConst]));
    if (!alloc || alloc == PROTO_NONE || alloc->asMethod(ctx) != basicNewPrimitive())
        return nullptr;
    const proto::ProtoObject* instance = translateNativeException(
        rt_, ctx, [&] { return newInstance(rt_, ctx, recv); });
    if (!instance) instance = PROTO_NONE;   // as the send would push
    const proto::ProtoObject* init = instance->getAttribute(
        ctx, sub->constSym(ctx, code[BytecodeModule::kNewInitializeConst]));
    if (init && init != PROTO_NONE)
        if (const proto::ProtoObject* ref = init->getOwnAttributeDirect(ctx, bs_.sym.bcPtr))
            if (const BytecodeModule* body = blockCodeOfCached(rt_, ctx, ref);
                body && body->argCount() == 1
                && body->quickBody().kind == BytecodeModule::Quick::Self)
                return instance;
    *initPending = instance;
    return nullptr;
}

const proto::ProtoObject*
ExecutionEngine::floatOperator(proto::ProtoContext* ctx, Op op,
                               const proto::ProtoObject* lhs,
                               const proto::ProtoObject* rhs,
                               const proto::ProtoString* selector) {
    const bool lf = lhs->isDouble(ctx);
    const bool rf = rhs->isDouble(ctx);
    if (!lf && !rf) return nullptr;
    const bool arithmetic =
        op == Op::BIN_INT_ADD || op == Op::BIN_INT_SUB || op == Op::BIN_INT_MUL;
    // A SmallInteger is converted, as protoCore's arithmetic does. An ordering
    // against an integer is exact by value there, not a conversion: send it.
    if (!(lf && rf) && !(arithmetic && proto::isSmallInt(lf ? rhs : lhs))) return nullptr;
    // Late binding is kept: the operator is computed here only while the
    // receiver's class still answers the selector with the primitive.
    const proto::ProtoObject* holder = lf ? bs_.floatProto : bs_.smallIntegerProto;
    const proto::ProtoObject* method = holder->getAttribute(ctx, selector);
    if (!method || method == PROTO_NONE
        || method->asMethod(ctx) != numberOperatorPrimitive(op)) return nullptr;
    const double a = lf ? lhs->asDouble(ctx) : static_cast<double>(proto::asSmallInt(lhs));
    const double b = rf ? rhs->asDouble(ctx) : static_cast<double>(proto::asSmallInt(rhs));
    switch (op) {
        case Op::BIN_INT_ADD: return ctx->fromDouble(a + b);
        case Op::BIN_INT_SUB: return ctx->fromDouble(a - b);
        case Op::BIN_INT_MUL: return ctx->fromDouble(a * b);
        // IEEE 754, as the primitives: a NaN is unordered with everything.
        case Op::BIN_INT_LT:  return a <  b ? PROTO_TRUE : PROTO_FALSE;
        case Op::BIN_INT_LE:  return a <= b ? PROTO_TRUE : PROTO_FALSE;
        case Op::BIN_INT_GT:  return a >  b ? PROTO_TRUE : PROTO_FALSE;
        case Op::BIN_INT_GE:  return a >= b ? PROTO_TRUE : PROTO_FALSE;
        case Op::BIN_INT_EQ:  return a == b ? PROTO_TRUE : PROTO_FALSE;
        default:              return nullptr;
    }
}

// Nesting guard for engines. Primitives such as do: run their block through a
// nested engine on the native stack (about 4.6 KB per level), so recursion
// through blocks would exhaust the thread's stack long before the slot region.
// Like protoPython's RecursionScope, the limit is a depth count, not a query of
// the native thread: g_liveEngines already holds this thread's nested engines.
// 1,000 levels use about 4.6 MB, within the 8 MB default stack of a ProtoThread.
// That figure is for optimised code. An unoptimised (-O0) build takes 8 to
// 12 KB a level (measured in 0.10.0), so there 1,000 levels need a 12 MB
// stack (`ulimit -s 16384` for the main thread): with 8 MB a recursion to
// the limit overflows the stack instead of raising the Error. CI therefore
// runs its assertions-on job at -O2 (ci.yml, `assertions`).
namespace {
constexpr std::size_t kMaxNestedEngines = 1000;
} // namespace

const char* const ExecutionEngine::kNestingLimitMessage =
    "stack depth exceeded (nested block evaluation)";

// A new engine registers itself before runWithArgs checks the limit, so it
// starts when fewer than kMaxNestedEngines engines are live now.
bool
ExecutionEngine::canStartNestedEngine() {
    return g_liveEngines.size() < kMaxNestedEngines;
}

// A send the receiver does not understand. If the receiver's class defines
// doesNotUnderstand: in Smalltalk (a proxy, a forwarder), that method runs
// with a Message and answers for the send; otherwise a resumable
// MessageNotUnderstood carrying the receiver and the Message is signalled.
const proto::ProtoObject* ExecutionEngine::doesNotUnderstand(
        proto::ProtoContext* ctx, const proto::ProtoObject* recv,
        const std::string& selector, const proto::ProtoObject* const* args, int argc) {
    return sendDoesNotUnderstand(rt_, ctx, recv, selector, args, argc);
}

// The body of ExecutionEngine::doesNotUnderstand, shared with perform: (a
// reflective send of a selector the receiver does not understand goes
// through doesNotUnderstand: as a direct send does, as in Pharo).
const proto::ProtoObject* sendDoesNotUnderstand(
        STRuntime& rt_, proto::ProtoContext* ctx, const proto::ProtoObject* recv,
        const std::string& selector, const proto::ProtoObject* const* args, int argc) {
    const Bootstrap& bs_ = rt_.bootstrap();
    // A foreign exception (a module's error, another language's exception)
    // understands the Exception protocol while its handler runs: Error's
    // method runs with the foreign value as the receiver. It is a native
    // boundary like a primitive send, so an error it raises (resume: on a
    // non-resumable exception) is signalled here, inside the handler.
    {
        const proto::ProtoString* selSym =
            internName(ctx, selector);
        if (canSendToForeignException(rt_, ctx, recv, selSym))
            return translateNativeException(rt_, ctx, [&] {
                return sendToForeignException(rt_, ctx, recv, selSym, args, argc);
            });
    }
    const proto::ProtoObject* message = makeMessage(rt_, ctx, selector, args, argc);
    TransientPin pinMessage(ctx, message);
    const proto::ProtoString* dnuKey =
        proto::ProtoString::createSymbol(ctx, "doesNotUnderstand:");
    const proto::ProtoObject* holder = methodHolder(bs_, ctx, recv);
    const proto::ProtoObject* handler = holder->getAttribute(ctx, dnuKey);
    if (handler && handler != PROTO_NONE) {
        if (blockCodeOf(ctx, handler->getOwnAttributeDirect(ctx, bs_.sym.bcPtr))) {
            bool understood = false;
            const proto::ProtoObject* a1[1] = { message };
            return sendDynamic(rt_, ctx, recv, dnuKey, a1, 1, &understood);
        }
    }
    const std::string text = "doesNotUnderstand: " + selector
        + describeReceiverForDNU(ctx, recv, bs_.sym.className);
    return signalMessageNotUnderstood(rt_, ctx, recv, message, text);
}

std::string ExecutionEngine::describeActiveStack(std::size_t maxFrames) {
    std::string out;
    std::size_t shown = 0, total = 0;
    for (std::size_t e = g_liveEngines.size(); e-- > 0; ) {
        const auto& frames = g_liveEngines[e]->frames_;
        for (std::size_t i = frames.size(); i-- > 0; ) {
            ++total;
            if (shown >= maxFrames) continue;
            const Frame& f = frames[i];
            if (!f.m) continue;
            std::string name = f.m->debugName().empty() ? "<unknown>" : f.m->debugName();
            const int line = f.m->lineForPc(f.pc > 0 ? f.pc - kInstrSize : 0);
            out += "  at " + name + " (" + (f.m->sourceName().empty() ? "?" : f.m->sourceName())
                 + ":" + std::to_string(line) + ")\n";
            ++shown;
        }
    }
    if (total > shown) out += "  ... " + std::to_string(total - shown) + " more\n";
    if (!out.empty()) out.pop_back();
    return out;
}

// Stack-depth guard, checked before every frame push of a send. Frame regions
// stop kOverflowReserve slots short of kFrameRegionLimit, so the handler that
// catches the overflow (and any ensure: block it unwinds) still has room to
// run. The overflow is an ordinary Error, catchable by on:do: at any level.
inline bool ExecutionEngine::frameTooDeep(const BytecodeModule* m, unsigned int argc) const {
    return g_slotCursor + kHeaderSlots + computeLocalCount(*m, argc) + computeMaxStack(*m)
           > kFrameRegionLimit - kOverflowReserve;
}

void ExecutionEngine::signalTooDeep(proto::ProtoContext* ctx, Frame& f) {
    const std::string msg = "stack depth exceeded (" + std::to_string(frames_.size())
        + " frames in this activation chain)";
    auto* r = signalErrorOfClass(rt_, ctx, bs_.errorProto, msg);
    push(f, r ? r : PROTO_NONE);
}

const proto::ProtoObject*
ExecutionEngine::run(proto::ProtoContext* ctx,
                     const BytecodeModule& m,
                     const proto::ProtoObject* self) {
    return runWithArgs(ctx, m, self, nullptr, 0);
}

const proto::ProtoObject*
ExecutionEngine::runWithArgs(proto::ProtoContext* ctx,
                             const BytecodeModule& m,
                             const proto::ProtoObject* selfObj,
                             const proto::ProtoObject* const* args,
                             int argc,
                             const proto::ProtoObject* capturedDict,
                             proto::proto_ulong homeFrameId) {
    // F6 v3 A: build the initial Frame and enter the single dispatch loop.
    // F6 v3 E3: the frame stack is backed by the engine context's
    // automaticLocals — a flat, GC-traced slot array. Make sure it has its
    // initial size here, before any opcode runs; pushFrame grows it further
    // when a frame region needs more (ensureEngineSlots, TransientPin.h).
    // Growing is grow-only, so a worker context reused across many drainOne
    // ticks pays each doubling at most once. Crucially, this thread is
    // actively running (not parked at a safepoint) during a resize, so a
    // concurrent stop-the-world GC cannot proceed mid-realloc — it needs
    // every thread parked first. No new ProtoContext is ever created.
    // Nesting guard (see kMaxNestedEngines): reported as the same catchable
    // "stack depth exceeded" Error -- the primitive boundary translates it --
    // never a crash. This engine is already registered, hence ">".
    if (g_liveEngines.size() > kMaxNestedEngines)
        throw NativeError(kNestingLimitMessage);
    ctx_ = ctx;
    ensureEngineSlots(ctx_, kInitialEngineSlots);

    frames_.clear();
    frames_.reserve(64);

    // Capture where this engine's frame regions begin — the current
    // thread-local cursor, already advanced past any outer (nested) engine.
    slotBase_ = g_slotCursor;

    pushFrame(&m, selfObj, capturedDict, args,
              static_cast<unsigned int>(argc < 0 ? 0 : argc),
              homeFrameId);

    return runLoop(ctx);
}

// F6 v3 E3: build a DebugFrame snapshot from a frame's slot region. The
// operand stack is the live [0, sp) portion; locals are all localCount slots.
DebugFrame
ExecutionEngine::makeDebugFrame(const Frame& f) const {
    DebugFrame d;
    d.module = f.m;
    d.pc     = f.pc;
    d.line   = f.m ? f.m->lineForPc(f.pc) : 0;
    d.self   = getSelf(f);
    d.captured = getCaptured(f);
    d.stack.reserve(f.sp);
    for (unsigned int i = 0; i < f.sp; ++i)
        d.stack.push_back(ctx_->getAutomaticLocal(opStackBase(f) + i));
    d.locals.reserve(f.localCount);
    for (unsigned int i = 0; i < f.localCount; ++i)
        d.locals.push_back(f.deoptForwarded ? readForwardedLocal(ctx_, f, i) : getLocal(f, i));
    return d;
}

// F8-4: the stack at a halt. The debugger's stops all use
// snapshotThreadStack, which also sees the engines a block runs in.
DebugFrame
ExecutionEngine::makeDebugStack() const {
    return snapshotThreadStack(rt_, /*innermostAtInstruction=*/false);
}

DebugFrame
ExecutionEngine::snapshotThreadStack(const STRuntime& rt, bool innermostAtInstruction) {
    std::vector<DebugFrame> all;
    for (ExecutionEngine* e : g_liveEngines) {
        if (&e->rt_ != &rt) continue;
        for (const Frame& f : e->frames_) {
            DebugFrame d = e->makeDebugFrame(f);
            // A frame below the innermost is past the send it is in.
            if (f.m && f.pc >= kInstrSize) d.line = f.m->lineForPc(f.pc - kInstrSize);
            d.frameDepth = static_cast<int>(all.size());
            all.push_back(std::move(d));
        }
    }
    if (all.empty())
        return DebugFrame{};
    DebugFrame& inner = all.back();
    if (innermostAtInstruction && inner.module)
        inner.line = inner.module->lineForPc(inner.pc);
    DebugFrame top = inner;           // the top-level fields mirror the innermost
    top.callStack = std::move(all);
    return top;
}

int
ExecutionEngine::threadFrameDepth(const STRuntime& rt) {
    int n = 0;
    for (ExecutionEngine* e : g_liveEngines)
        if (&e->rt_ == &rt) n += static_cast<int>(e->frames_.size());
    return n;
}

// S15: see the contract on the declaration in ExecutionEngine.h.
const bool ExecutionEngine::gcSafepointEnabled_ =
    (std::getenv("PROTOST_NO_GC_SAFEPOINT") == nullptr);

void ExecutionEngine::gcSafepoint(proto::ProtoContext* ctx) const {
    if (gcSafepointEnabled_ && ctx) ctx->safepoint();
    pollInterrupt(ctx);
}

const proto::ProtoObject*
ExecutionEngine::runLoop(proto::ProtoContext* ctx) {
    // S15: engine entry is the second safepoint. It covers the iteration that
    // never reaches a back-edge — a `do:` / `inject:into:` / `detect:`
    // primitive loops in C++ and invokes the block through a fresh engine per
    // element, so without this a million-element `do:` would submit nothing.
    // The frame this engine will run is already built and its arguments are
    // already in traced slots, so nothing of this engine's is in flight.
    gcSafepoint(ctx);

    // F6 v3 E3: locals are no longer grown lazily — every frame's region is
    // pre-sized at pushFrame time (computeLocalCount scans the module for the
    // highest slot referenced). A slot index past localCount is a compiler /
    // sizing bug; reject it rather than silently aliasing another frame's
    // region.
    // The count comes from scanning the module itself (computeLocalCount), so
    // no module, compiled or hand-built, can reach past it: a debug-build
    // assertion (0.10.0; it was a check on every local access).
    auto checkLocal = [](const Frame& f, unsigned int slot) {
        (void)f; (void)slot;
        assert(slot < f.localCount && "engine local slot out of range");
    };

    // F6 v3 E3: whatever happens (normal return, cooperative yield rethrow,
    // or a std::exception propagating out to drainOne), the shared slot
    // cursor MUST rewind to where this engine started — otherwise a later
    // engine on the same thread would leak slots and eventually hit the
    // "engine slot region exhausted" cap. On a clean RETURN popFrame() has
    // already rewound it to slotBase_; this guard makes the exceptional
    // exits equally safe and is a harmless no-op on the clean path.
    struct SlotCursorGuard {
        unsigned int restoreTo;
        ~SlotCursorGuard() { g_slotCursor = restoreTo; }
    } cursorGuard{slotBase_};

    // --- threaded-goto dispatch (Stage 1 of the perf spec) ---------------
    //
    // Each `case Op::X:` carries an `L_X:` label and a shadow
    // `Frame& f = frames_.back();` at the top. After running its body, the
    // case ends with DISPATCH_DIRECT() — read the next opcode and goto its
    // L_X label, bypassing the outer-while + switch indirect jump. Each
    // case has its OWN indirect jump → the CPU's branch predictor sees
    // per-transition history rather than one centralised hop, which is the
    // threaded-goto win for a hot bytecode loop.
    //
    // The FIRST instruction of every runWithArgs call still enters via the
    // existing switch (the outer-while's prelude runs once); from there
    // onward the threaded gotos take over. The outer while only iterates
    // again on a DebuggerHalt exception.
    //
    // `op` / `arg` move to function scope so a goto'd-into case can read
    // them on either entry path (the initial switch or DISPATCH_DIRECT).
    //
    // Forward references to L_X are legal in GCC: the computed-goto address
    // expression `&&L_X` resolves within the same function regardless of
    // textual order. `&&L_BAD_OP` covers any opcode byte we do not
    // recognise. EXTEND never reaches dispatch because DISPATCH_DIRECT's
    // inner loop swallows EXTEND prefix words and accumulates `arg`.
#if PROTOST_THREADED_DISPATCH
    // The jump table, indexed by opcode value, built at compile time; the
    // positions are the Op values of Opcodes.h, and a build with assertions
    // checks them against the per-opcode map below. It was a local array
    // filled on every runLoop entry until 0.10.0: 256 stores per entry, and
    // an engine is entered for every block a primitive evaluates (about 40 %
    // of runLoop's cycles in an inject:into: loop, review R3-4). A static
    // table needs GCC's max-goto-duplication-insns raised for this file
    // (CMakeLists.txt): without it GCC merged the handlers' indirect jumps
    // into 2 or 3 shared ones.
    static void* const kLabels[256] = {
        &&L_BAD_OP, &&L_PUSH_CONST, &&L_PUSH_LOCAL, &&L_STORE_LOCAL,   // 0-3
        &&L_DUP, &&L_POP, &&L_PUSH_SELF, &&L_BAD_OP,   // 4-7
        &&L_PUSH_NIL, &&L_PUSH_TRUE, &&L_PUSH_FALSE, &&L_SEND_UNARY,   // 8-11
        &&L_SEND_BINARY, &&L_SEND_KEYWORD, &&L_SEND_SUPER, &&L_JUMP,   // 12-15
        &&L_JUMP_IF_TRUE, &&L_JUMP_IF_FALSE, &&L_RETURN, &&L_RETURN_TOP,   // 16-19
        &&L_PUSH_BLOCK, &&L_BAD_OP, &&L_PUSH_CAPTURED, &&L_STORE_CAPTURED,   // 20-23
        &&L_PUSH_GLOBAL, &&L_STORE_GLOBAL, &&L_PUSH_INSTVAR, &&L_STORE_INSTVAR,   // 24-27
        &&L_MAKE_CAPTURED, &&L_MAKE_ARRAY, &&L_JUMP_BACK, &&L_BIN_INT_ADD,   // 28-31
        &&L_BIN_INT_SUB, &&L_BIN_INT_LE, &&L_BIN_INT_LT, &&L_BIN_INT_GE,   // 32-35
        &&L_BIN_INT_GT, &&L_BIN_INT_EQ, &&L_ASSERT_LOOP_BOOL, &&L_SEND_CALL,   // 36-39
        &&L_DEFINE_CAPTURED, &&L_STORE_CLASSVAR, &&L_PUSH_OWN_INSTVAR, &&L_IVAR_GROUP,   // 40-43
        &&L_IVAR_GROUP_END, &&L_JUMP_IF_NOT_BOOL, &&L_DEOPT_ENTER, &&L_PUSH_DEOPT_BLOCK,   // 44-47
        &&L_DEOPT_EXIT, &&L_RESET_LOCAL, &&L_JUMP_IF_NIL, &&L_JUMP_IF_NOT_NIL,   // 48-51
        &&L_IDENTICAL, &&L_BIN_INT_MUL, &&L_BIN_INT_MOD, &&L_BIN_INT_QUO,   // 52-55
        &&L_BAD_OP, &&L_BIN_INT_AND, &&L_BIN_INT_OR, &&L_PUSH_SHARED_LOCAL,   // 56-59
        &&L_STORE_SHARED_LOCAL, &&L_BAD_OP, &&L_BAD_OP, &&L_STORE_CONST_INSTVAR,   // 60-63
        &&L_STORE_ONCE_INSTVAR, &&L_PUSH_CONST_INSTVAR, &&L_RETURN_FIELDS, &&L_SEAL_CAPTURED,   // 64-67
        &&L_MAKE_LITERAL_ARRAY, &&L_MAKE_VALUE_SEQUENCE, &&L_BAD_OP, &&L_BAD_OP,   // 68-71
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 72-75
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 76-79
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 80-83
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 84-87
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 88-91
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 92-95
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 96-99
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 100-103
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 104-107
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 108-111
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 112-115
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 116-119
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 120-123
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 124-127
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 128-131
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 132-135
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 136-139
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 140-143
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 144-147
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 148-151
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 152-155
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 156-159
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 160-163
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 164-167
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 168-171
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 172-175
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 176-179
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 180-183
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 184-187
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 188-191
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 192-195
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 196-199
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 200-203
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 204-207
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 208-211
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 212-215
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 216-219
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 220-223
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 224-227
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 228-231
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 232-235
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 236-239
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 240-243
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 244-247
        &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP, &&L_BAD_OP,   // 248-251
        &&L_BAD_OP, &&L_BAD_OP, &&L_EXTEND, &&L_BAD_OP,   // 252-255
    };
    void* const* const labels = kLabels;
#ifndef NDEBUG
    {
    void* check[256];
    for (int i__ = 0; i__ < 256; ++i__) check[i__] = &&L_BAD_OP;
    check[static_cast<unsigned int>(Op::EXTEND)]           = &&L_EXTEND;
    check[static_cast<unsigned int>(Op::PUSH_CONST)]       = &&L_PUSH_CONST;
    check[static_cast<unsigned int>(Op::PUSH_LOCAL)]       = &&L_PUSH_LOCAL;
    check[static_cast<unsigned int>(Op::STORE_LOCAL)]      = &&L_STORE_LOCAL;
    check[static_cast<unsigned int>(Op::DUP)]              = &&L_DUP;
    check[static_cast<unsigned int>(Op::POP)]              = &&L_POP;
    check[static_cast<unsigned int>(Op::PUSH_SELF)]        = &&L_PUSH_SELF;
    check[static_cast<unsigned int>(Op::PUSH_NIL)]         = &&L_PUSH_NIL;
    check[static_cast<unsigned int>(Op::PUSH_TRUE)]        = &&L_PUSH_TRUE;
    check[static_cast<unsigned int>(Op::PUSH_FALSE)]       = &&L_PUSH_FALSE;
    check[static_cast<unsigned int>(Op::SEND_UNARY)]       = &&L_SEND_UNARY;
    check[static_cast<unsigned int>(Op::SEND_BINARY)]      = &&L_SEND_BINARY;
    check[static_cast<unsigned int>(Op::SEND_KEYWORD)]     = &&L_SEND_KEYWORD;
    check[static_cast<unsigned int>(Op::SEND_SUPER)]       = &&L_SEND_SUPER;
    check[static_cast<unsigned int>(Op::SEND_CALL)]        = &&L_SEND_CALL;
    check[static_cast<unsigned int>(Op::JUMP)]             = &&L_JUMP;
    check[static_cast<unsigned int>(Op::JUMP_IF_TRUE)]     = &&L_JUMP_IF_TRUE;
    check[static_cast<unsigned int>(Op::JUMP_IF_FALSE)]    = &&L_JUMP_IF_FALSE;
    check[static_cast<unsigned int>(Op::JUMP_IF_NOT_BOOL)] = &&L_JUMP_IF_NOT_BOOL;
    check[static_cast<unsigned int>(Op::DEOPT_ENTER)]      = &&L_DEOPT_ENTER;
    check[static_cast<unsigned int>(Op::PUSH_DEOPT_BLOCK)] = &&L_PUSH_DEOPT_BLOCK;
    check[static_cast<unsigned int>(Op::DEOPT_EXIT)]       = &&L_DEOPT_EXIT;
    check[static_cast<unsigned int>(Op::RESET_LOCAL)]      = &&L_RESET_LOCAL;
    check[static_cast<unsigned int>(Op::JUMP_IF_NIL)]      = &&L_JUMP_IF_NIL;
    check[static_cast<unsigned int>(Op::JUMP_IF_NOT_NIL)]  = &&L_JUMP_IF_NOT_NIL;
    check[static_cast<unsigned int>(Op::IDENTICAL)]        = &&L_IDENTICAL;
    check[static_cast<unsigned int>(Op::BIN_INT_MUL)]      = &&L_BIN_INT_MUL;
    check[static_cast<unsigned int>(Op::BIN_INT_MOD)]      = &&L_BIN_INT_MOD;
    check[static_cast<unsigned int>(Op::BIN_INT_QUO)]      = &&L_BIN_INT_QUO;
    check[static_cast<unsigned int>(Op::BIN_INT_AND)]      = &&L_BIN_INT_AND;
    check[static_cast<unsigned int>(Op::BIN_INT_OR)]       = &&L_BIN_INT_OR;
    check[static_cast<unsigned int>(Op::PUSH_SHARED_LOCAL)]  = &&L_PUSH_SHARED_LOCAL;
    check[static_cast<unsigned int>(Op::STORE_SHARED_LOCAL)] = &&L_STORE_SHARED_LOCAL;
    check[static_cast<unsigned int>(Op::RETURN)]           = &&L_RETURN;
    check[static_cast<unsigned int>(Op::RETURN_TOP)]       = &&L_RETURN_TOP;
    check[static_cast<unsigned int>(Op::RETURN_FIELDS)]    = &&L_RETURN_FIELDS;
    check[static_cast<unsigned int>(Op::SEAL_CAPTURED)]    = &&L_SEAL_CAPTURED;
    check[static_cast<unsigned int>(Op::MAKE_LITERAL_ARRAY)] = &&L_MAKE_LITERAL_ARRAY;
    check[static_cast<unsigned int>(Op::MAKE_VALUE_SEQUENCE)] = &&L_MAKE_VALUE_SEQUENCE;
    check[static_cast<unsigned int>(Op::JUMP_BACK)]        = &&L_JUMP_BACK;
    check[static_cast<unsigned int>(Op::BIN_INT_ADD)]      = &&L_BIN_INT_ADD;
    check[static_cast<unsigned int>(Op::BIN_INT_SUB)]      = &&L_BIN_INT_SUB;
    check[static_cast<unsigned int>(Op::BIN_INT_LE)]       = &&L_BIN_INT_LE;
    check[static_cast<unsigned int>(Op::BIN_INT_LT)]       = &&L_BIN_INT_LT;
    check[static_cast<unsigned int>(Op::BIN_INT_GE)]       = &&L_BIN_INT_GE;
    check[static_cast<unsigned int>(Op::BIN_INT_GT)]       = &&L_BIN_INT_GT;
    check[static_cast<unsigned int>(Op::BIN_INT_EQ)]       = &&L_BIN_INT_EQ;
    check[static_cast<unsigned int>(Op::ASSERT_LOOP_BOOL)] = &&L_ASSERT_LOOP_BOOL;
    check[static_cast<unsigned int>(Op::PUSH_BLOCK)]       = &&L_PUSH_BLOCK;
    check[static_cast<unsigned int>(Op::PUSH_CAPTURED)]    = &&L_PUSH_CAPTURED;
    check[static_cast<unsigned int>(Op::STORE_CAPTURED)]   = &&L_STORE_CAPTURED;
    check[static_cast<unsigned int>(Op::DEFINE_CAPTURED)]  = &&L_DEFINE_CAPTURED;
    check[static_cast<unsigned int>(Op::STORE_CLASSVAR)]   = &&L_STORE_CLASSVAR;
    check[static_cast<unsigned int>(Op::PUSH_OWN_INSTVAR)] = &&L_PUSH_OWN_INSTVAR;
    check[static_cast<unsigned int>(Op::PUSH_GLOBAL)]      = &&L_PUSH_GLOBAL;
    check[static_cast<unsigned int>(Op::STORE_GLOBAL)]     = &&L_STORE_GLOBAL;
    check[static_cast<unsigned int>(Op::PUSH_INSTVAR)]     = &&L_PUSH_INSTVAR;
    check[static_cast<unsigned int>(Op::STORE_INSTVAR)]    = &&L_STORE_INSTVAR;
    check[static_cast<unsigned int>(Op::STORE_CONST_INSTVAR)] = &&L_STORE_CONST_INSTVAR;
    check[static_cast<unsigned int>(Op::STORE_ONCE_INSTVAR)] = &&L_STORE_ONCE_INSTVAR;
    check[static_cast<unsigned int>(Op::PUSH_CONST_INSTVAR)] = &&L_PUSH_CONST_INSTVAR;
    check[static_cast<unsigned int>(Op::IVAR_GROUP)]       = &&L_IVAR_GROUP;
    check[static_cast<unsigned int>(Op::IVAR_GROUP_END)]   = &&L_IVAR_GROUP_END;
    check[static_cast<unsigned int>(Op::MAKE_CAPTURED)]    = &&L_MAKE_CAPTURED;
    check[static_cast<unsigned int>(Op::MAKE_ARRAY)]       = &&L_MAKE_ARRAY;
    for (int i__ = 0; i__ < 256; ++i__)
        assert(check[i__] == kLabels[i__] && "runLoop jump table out of order with Opcodes.h");
    }
#endif
#endif

#if PROTOST_THREADED_DISPATCH
    // Word-sized: with a 32-bit `arg` GCC kept a second, widened copy of it
    // up to date in every dispatch.
    std::size_t arg = 0;
#else
    unsigned int arg = 0;
#endif
    Op op{};

    // --- the frame's registers -------------------------------------------
    //
    // While simple instructions run (locals, constants, SmallInteger
    // arithmetic, jumps), the frame's `pc` and `sp` live in the locals `ip`
    // and `sp`, with the pointers they are checked against, instead of being
    // loaded from and stored to the Frame by every instruction.
    //
    // SPILL_FRAME writes them back. Every instruction that can call out of
    // this function starts with it, so whatever reads the Frame from outside
    // (a stack trace, the debugger, a yield's snapshot, a nested engine, the
    // catch clauses below) sees the state it always saw. LOAD_FRAME reads
    // them again: after a call the frame on top may be another one, and
    // `frames_` or the slot array may have been reallocated.
    //
    // The collector needs neither: it scans the whole slot array.
    Frame*                       fp       = nullptr;
    const std::uint8_t*          code     = nullptr;
    const std::uint8_t*          ip       = nullptr;
    const std::uint8_t*          codeLast = nullptr;   // DISPATCH_FAST runs the instructions below it
    const proto::ProtoObject**   locals   = nullptr;
    const proto::ProtoObject**   spBase   = nullptr;
    const proto::ProtoObject**   spLimit  = nullptr;
    const proto::ProtoObject**   sp       = nullptr;   // the first free operand slot

    #define SPILL_FRAME() do {                                                  \
        fp->pc = static_cast<std::size_t>(ip - code);                           \
        fp->sp = static_cast<unsigned int>(sp - spBase);                        \
    } while (0)
    #define LOAD_FRAME() do {                                                   \
        fp = &frames_.back();                                                   \
        const auto& bytes__ = fp->m->bytes();                                   \
        code     = bytes__.data();                                              \
        /* With a debugger attached no instruction is fast: each one goes   \
           through the head of the loop, which calls its hook. */              \
        codeLast = bytes__.empty() || dbg_.attached()                           \
            ? code : code + bytes__.size() - 1;                                 \
        ip       = code + fp->pc;                                               \
        locals   = ctx_->getAutomaticLocals() + localsBase(*fp);                \
        spBase   = locals + fp->localCount;                                     \
        spLimit  = spBase + fp->maxStack;                                       \
        sp       = spBase + fp->sp;                                             \
    } while (0)
    // push and the underflow check of pop and peek, on the registers. The
    // failures go through the Frame versions, which throw.
    #define FAST_PUSH(v) do {                                                   \
        const proto::ProtoObject* v__ = (v);                                    \
        if (sp >= spLimit) [[unlikely]] { SPILL_FRAME(); operandStackOverflow(*fp); } \
        *sp++ = v__;                                                            \
    } while (0)
    #define FAST_NEED(n) do {                                                   \
        if (sp - spBase < (n)) [[unlikely]] {                                   \
            SPILL_FRAME();                                                      \
            operandStackUnderflow("engine operand stack underflow");            \
        }                                                                       \
    } while (0)

    // DISPATCH_FAST: the next instruction of the same frame, from the
    // registers. The end of the code and an attached debugger are left to the
    // head of the loop: both show as `codeLast`, which LOAD_FRAME sets, so a
    // debugger attached by another thread is seen at the next send, return or
    // loop back-edge. EXTEND is an instruction like any other here (its
    // handler reads the prefixed one), so the block stays short enough for
    // GCC to give each handler its own copy of the indirect jump: with the
    // prefix loop inline, 47 handlers shared one (seen in 0.19.2).
    // DISPATCH_DIRECT: the next instruction after one that may have changed
    // the frame.
#if PROTOST_THREADED_DISPATCH
    #define DISPATCH_OP() goto *labels[static_cast<unsigned int>(op)]
#else
    #define DISPATCH_OP() goto L_SWITCH
#endif
    #define DISPATCH_FAST() do {                                                \
        if (ip >= codeLast) [[unlikely]] {                                      \
            SPILL_FRAME();                                                      \
            goto L_DISPATCH_NEXT;                                               \
        }                                                                       \
        op  = static_cast<Op>(ip[0]);                                           \
        arg = ip[1];                                                            \
        ip += kInstrSize;                                                       \
        DISPATCH_OP();                                                          \
    } while (0)
    #define DISPATCH_DIRECT() do { LOAD_FRAME(); DISPATCH_FAST(); } while (0)
    // The next instruction, for a dispatch point where a local with a
    // destructor is still alive (a TransientPin, in practice). A computed goto
    // runs no destructor: GCC leaves the object undestroyed and says so
    // ("jump to label ... does not destroy"). Up to 0.6.2 23 such points
    // (every SEND, PUSH_BLOCK, the global and class-variable accesses) left
    // their pins claimed, the thread's 256 scratch slots ran out while the
    // kernel loaded, and from then on TransientPin pinned nothing in a
    // Release build. An ordinary goto leaves the scopes properly, destroying
    // their locals, and the loop head then dispatches as the switch build
    // does. Every DISPATCH_DIRECT that remains is in a scope with no such
    // local, which GCC checks: a new one brings the warning back.
    #define DISPATCH_SCOPED() goto L_DISPATCH_NEXT

    // Outer loop: lets us resume after a DebuggerHalt is caught and the
    // user steps/conts out of the session. Without this wrapper the catch
    // handler would return early and the remainder of the module would be
    // skipped.
    //
    // An exception this engine lets through (a non-local return homed in an
    // outer engine, a cooperative yield) is re-thrown after the loop, not
    // with `throw;` inside its catch clause. Same meaning under the Itanium
    // ABI; under MSVC a catch clause runs before the frames below it are
    // released, so a re-throw inside it, repeated by every nested engine the
    // exception crosses, grew the native stack until it overflowed.
    std::exception_ptr propagate;
    while (true) {
    try {
    L_DISPATCH_NEXT:
    while (!frames_.empty()) {
        Frame& f = frames_.back();
        const auto& bytes = f.m->bytes();
        if (f.pc + 1 >= bytes.size()) {
            // Off the end without an explicit RETURN — treat as RETURN_TOP
            // with PROTO_NONE on an empty stack, matching the legacy
            // engine's fallthrough behaviour.
            const proto::ProtoObject* r =
                f.sp == 0 ? PROTO_NONE : peek(f);
            popFrame();
            if (frames_.empty()) return r;
            push(frames_.back(), r);
            continue;
        }

        // F2: the debugger's per-instruction hook -- a breakpoint, a step or
        // a pause of this thread stops here, BEFORE the instruction at pc
        // runs. One relaxed load when no debugger is attached.
        if (dbg_.attached())
            dbg_.onInstruction(rt_, ctx_, f.m, f.pc);

        LOAD_FRAME();
        op  = static_cast<Op>(ip[0]);
        arg = ip[1];
        ip += kInstrSize;

#if !PROTOST_THREADED_DISPATCH
        L_SWITCH:
#endif
        switch (op) {
            case Op::PUSH_NIL: L_PUSH_NIL: {
                FAST_PUSH(PROTO_NONE);
                DISPATCH_FAST();
            }
            case Op::PUSH_TRUE: L_PUSH_TRUE: {
                FAST_PUSH(PROTO_TRUE);
                DISPATCH_FAST();
            }
            case Op::PUSH_FALSE: L_PUSH_FALSE: {
                FAST_PUSH(PROTO_FALSE);
                DISPATCH_FAST();
            }
            case Op::PUSH_CONST: L_PUSH_CONST: {
                // D26: literals are allocated on THIS thread's context. A
                // SmallInteger allocates nothing and a symbol is cached on
                // the module: neither needs materialize (0.10.0).
                if (const proto::ProtoObject* v = constImmediate(*fp->m, arg)) {
                    FAST_PUSH(v);
                    DISPATCH_FAST();
                }
                SPILL_FRAME();
                Frame& f = *fp;
                push(f, f.m->constKind(arg) == BytecodeModule::ConstKind::Symbol
                    ? reinterpret_cast<const proto::ProtoObject*>(f.m->constSym(ctx, arg))
                    : rt_.materialize(ctx, *f.m, arg));
                DISPATCH_DIRECT();
            }
            case Op::DUP: L_DUP: {
                FAST_NEED(1);
                FAST_PUSH(sp[-1]);
                DISPATCH_FAST();
            }
            case Op::POP: L_POP: {
                FAST_NEED(1);
                --sp;
                DISPATCH_FAST();
            }
            case Op::PUSH_LOCAL: L_PUSH_LOCAL: {
                checkLocal(*fp, arg);
                FAST_PUSH(locals[arg]);
                DISPATCH_FAST();
            }
            case Op::STORE_LOCAL: L_STORE_LOCAL: {
                checkLocal(*fp, arg);
                FAST_NEED(1);
                locals[arg] = *--sp;
                DISPATCH_FAST();
            }
            case Op::PUSH_SHARED_LOCAL: L_PUSH_SHARED_LOCAL: {
                checkLocal(*fp, arg);
                if (fp->deoptForwarded) {
                    SPILL_FRAME();
                    push(*fp, readForwardedLocal(ctx, *fp, arg));
                    DISPATCH_SCOPED();
                }
                FAST_PUSH(locals[arg]);
                DISPATCH_FAST();
            }
            case Op::STORE_SHARED_LOCAL: L_STORE_SHARED_LOCAL: {
                checkLocal(*fp, arg);
                if (fp->deoptForwarded) {
                    // The value stays rooted in its stack slot until the
                    // store (pop only lowers sp).
                    SPILL_FRAME();
                    const proto::ProtoObject* v = pop(*fp);
                    writeForwardedLocal(ctx, *fp, arg, v);
                    DISPATCH_SCOPED();
                }
                FAST_NEED(1);
                locals[arg] = *--sp;
                DISPATCH_FAST();
            }
            case Op::RESET_LOCAL: L_RESET_LOCAL: {
                checkLocal(*fp, arg);
                locals[arg] = PROTO_NONE;
                DISPATCH_FAST();
            }
            case Op::RETURN_TOP: L_RETURN_TOP: {
                SPILL_FRAME();
                Frame& f = *fp;
                // RETURN_TOP is the compiler's implicit trailer for a block
                // body and for a top-level module. It is ALWAYS a local
                // return: pop exactly this frame and hand its top-of-stack
                // to the caller frame (or back to the C++ caller of
                // run/runWithArgs when this was the last frame). Falling off
                // the end of a block therefore returns only from the block.
                const proto::ProtoObject* r =
                    f.sp == 0 ? PROTO_NONE : peek(f);
                popFrame();
                if (frames_.empty()) return r;
                push(frames_.back(), r);
                // DISPATCH_DIRECT re-reads frames_.back() — `f` is stale
                // here after popFrame but the macro rebinds.
                DISPATCH_DIRECT();
            }
            case Op::RETURN_FIELDS: L_RETURN_FIELDS: {
                SPILL_FRAME();
                Frame& f = *fp;
                // Explicit state II (plan decision D-b): the epilogue of a
                // pre-birth initialize. The `arg` field values are on the
                // operand stack, field 0 deepest; they stay rooted in their
                // slots (pop only lowers sp) while the immutable list is
                // made, and the list then takes their place, so it is rooted
                // until the frame returns it, as RETURN_TOP returns its top.
                if (f.sp < arg)
                    throw NativeError("RETURN_FIELDS with insufficient stack");
                std::vector<const proto::ProtoObject*> fields(arg);
                for (std::size_t i = 0; i < arg; ++i) {
                    const proto::ProtoObject* v = opAt(f, static_cast<unsigned int>(arg - 1 - i));
                    fields[i] = v ? v : PROTO_NONE;
                }
                const proto::ProtoList* list =
                    ctx->newList(static_cast<unsigned>(arg), fields.data());
                for (std::size_t i = 0; i < arg; ++i) pop(f);
                push(f, reinterpret_cast<const proto::ProtoObject*>(list));
                const proto::ProtoObject* r = peek(f);
                popFrame();
                if (frames_.empty()) return r;
                push(frames_.back(), r);
                DISPATCH_SCOPED();
            }
            case Op::RETURN: L_RETURN: {
                SPILL_FRAME();
                Frame& f = *fp;
                // Op::RETURN is emitted by an explicit `^expr` and by a
                // method's implicit trailer. Track 1 slice 1 makes it
                // home-aware.
                const proto::ProtoObject* r =
                    f.sp == 0 ? PROTO_NONE : peek(f);

                if (f.homeFrameId == f.frameId) {
                    // A method or top-level frame returning normally: the
                    // home IS this frame. Local return — identical to
                    // RETURN_TOP.
                    popFrame();
                    if (frames_.empty()) return r;
                    push(frames_.back(), r);
                    DISPATCH_DIRECT();
                }

                // A block frame running `^expr` — non-local return. Find the
                // home method activation in THIS engine's frame stack.
                std::size_t homeIdx = frames_.size();
                for (std::size_t i = frames_.size(); i-- > 0; ) {
                    if (frames_[i].frameId == f.homeFrameId) {
                        homeIdx = i;
                        break;  // INNER for-loop break — stays as break.
                    }
                }
                if (homeIdx != frames_.size()) {
                    // Explicit state II (plan decision D-e, pre-flight
                    // ruling C7): the home runs a pre-birth initialize. The
                    // `^` ends the initializer, not the construction: unwind
                    // to the home frame, not including it, and continue it at
                    // its epilogue with an empty operand stack (the value of
                    // the `^` is ignored, spec §5.3).
                    if (frames_[homeIdx].m->isPrebirth()) {
                        while (frames_.size() > homeIdx + 1)
                            popFrame();
                        Frame& home = frames_.back();
                        home.pc = home.m->prebirthEpilogue();
                        home.sp = 0;
                        DISPATCH_DIRECT();
                    }
                    // Home found locally: unwind every frame from the top
                    // down to AND INCLUDING the home frame. popFrame()
                    // rewinds g_slotCursor per pop, so the cursor stays
                    // correct across the multi-frame unwind.
                    while (frames_.size() > homeIdx)
                        popFrame();
                    if (frames_.empty()) return r;
                    push(frames_.back(), r);
                    DISPATCH_DIRECT();
                }

                // The home is not in THIS engine's frames_. Two cases:
                //
                //  * D8 (MNT-b2): the home method has ALREADY RETURNED — a
                //    "dead home". `homeFrameAlive` scans every live engine on
                //    this thread; if none holds the home activation, the `^`
                //    can never reach a live method. Previously this surfaced
                //    only later, as an uncatchable `std::runtime_error` at the
                //    outermost `runWithArgs` — by which point any `on:do:` on
                //    the path had already popped its handler. Signal a
                //    catchable `BlockCannotReturn` (a subclass of `Error`)
                //    HERE instead, while the handler stack is still intact, so
                //    `[ … ] on: Error do: [:e| …]` catches it.
                //
                //  * The home lives in an OUTER engine — a legitimate
                //    non-local return across an invokeBlock boundary. Throw
                //    NonLocalReturn so the C++ stack unwinds (running RAII
                //    guards) up to the engine that owns the home frame.
                if (!homeFrameAlive(f.homeFrameId)) {
                    auto* res = signalErrorOfClass(
                        rt_, ctx, bs_.blockCannotReturnProto,
                        kBlockCannotReturnText);
                    // BlockCannotReturn is non-resumable, so signalErrorOfClass
                    // normally threw (UnwindToHandler to a catching `on:do:`,
                    // or UnhandledSTException at top level). If a handler did
                    // `resume:` anyway, treat the resumed value as this `^`'s
                    // result and continue from the block.
                    push(f, res ? res : PROTO_NONE);
                    DISPATCH_DIRECT();
                }
                throw NonLocalReturn(ctx, f.homeFrameId, r);
            }
            case Op::PUSH_DEOPT_BLOCK: L_PUSH_DEOPT_BLOCK: {
                SPILL_FRAME();
                Frame& f = *fp;
                // The box is a frame value (its slot) until DEOPT_EXIT.
                const proto::ProtoObject* box = pop(f);
                push(f, newClosure(ctx, f, arg, box));
                DISPATCH_SCOPED();
                break;
            }
            case Op::DEOPT_ENTER: L_DEOPT_ENTER: {
                SPILL_FRAME();
                Frame& f = *fp;
                deoptEnter(ctx, f, arg);
                DISPATCH_SCOPED();
                break;
            }
            case Op::DEOPT_EXIT: L_DEOPT_EXIT: {
                // The variables stay shared: only the box's slot is cleared.
                SPILL_FRAME();
                Frame& f = *fp;
                setLocal(f, f.m->deoptEntry(arg).boxSlot, PROTO_NONE);
                DISPATCH_DIRECT();
                break;
            }
            case Op::PUSH_BLOCK: L_PUSH_BLOCK: {
                SPILL_FRAME();
                Frame& f = *fp;
                // arg = block index inside f.m->blocks(). A BlockClosure is
                // an IMMUTABLE child of the Block prototype with four own
                // attributes, written as one version (setAttributes):
                //   __bc_ptr__      the sub-module (an opaque pointer);
                //   __captured__    the creating frame's captured dict, so
                //                   the block resolves its free variables in
                //                   the outer scope (F3-C5);
                //   __home_frame__  the creating frame's homeFrameId (not its
                //                   frameId): a block created in a method
                //                   gets that method's home, and one created
                //                   in a block inherits the method home that
                //                   block carries, so `^` at any nesting
                //                   depth targets the method (Track 1);
                //   __block_self__  the `self` of the creating frame (the
                //                   inherited self in a nested block), the
                //                   receiver of a block frame (CLO Part 1).
                // Nothing writes a block after this point. Until 0.10.0 the
                // block was a mutable object written by four setAttribute
                // calls, each one a publication into protoCore's mutable
                // table (a snapshot cell and a shard-root path copy): about
                // 2.3 us and most of the garbage of every block created.
                // Each value that allocates is pinned before the next
                // allocation; the captured dict and self are frame values.
                push(f, newClosure(ctx, f, arg, getCaptured(f)));
                DISPATCH_SCOPED();
                break;
            }
            // 2026-05-24: SmallInt binary fast-path opcodes. Compiler emits
            // these for every `+ - <= < >= > =` binary send. The hot path
            // is two tag checks + the native op + push. The cold path
            // re-pushes the operands, rewrites `op` to SEND_BINARY, and
            // jumps to the shared SEND handler — so user-defined `+` on
            // non-Integer receivers and bignum overflow still dispatch
            // through normal `prim_*` paths. `arg` (selector const idx) is
            // identical to the SEND_BINARY encoding so the fall-through
            // needs no operand rewrite.
            case Op::BIN_INT_ADD: L_BIN_INT_ADD: {
                FAST_NEED(2);
                const proto::ProtoObject* lhs = sp[-2];
                const proto::ProtoObject* rhs = sp[-1];
                if (proto::isSmallInt(lhs) && proto::isSmallInt(rhs)) {
                    long long r;
                    if (!addOverflows(proto::asSmallInt(lhs), proto::asSmallInt(rhs), &r)
                            && proto::smallIntInRange(r)) {
                        --sp;
                        sp[-1] = proto::makeSmallInt(r);
                        DISPATCH_FAST();
                    }
                }
                SPILL_FRAME();
                if (const proto::ProtoObject* r =
                        floatOperator(ctx, op, lhs, rhs, fp->m->constSym(ctx, arg))) {
                    --sp;
                    sp[-1] = r;
                    DISPATCH_FAST();
                }
                if (fp->ivGroupActive) flushInstVarGroup(ctx, *fp);  // the send may observe self
                op = Op::SEND_BINARY; goto L_SEND_BINARY;
            }
            case Op::BIN_INT_MUL: L_BIN_INT_MUL:
            case Op::BIN_INT_MOD: L_BIN_INT_MOD:
            case Op::BIN_INT_QUO: L_BIN_INT_QUO:
            case Op::BIN_INT_AND: L_BIN_INT_AND:
            case Op::BIN_INT_OR:  L_BIN_INT_OR: {
                // Opcodes.h: the SmallInteger result, or the send.
                SPILL_FRAME();
                Frame& f = *fp;
                const proto::ProtoObject* rhs = pop(f);
                const proto::ProtoObject* lhs = pop(f);
                if (proto::isSmallInt(lhs) && proto::isSmallInt(rhs)) {
                    const long long a = proto::asSmallInt(lhs);
                    const long long b = proto::asSmallInt(rhs);
                    long long r = 0;
                    bool hit = true;
                    switch (op) {
                        case Op::BIN_INT_MUL:
                            hit = !mulOverflows(a, b, &r);
                            break;
                        case Op::BIN_INT_MOD:   // floored: the sign of the divisor
                            if (b == 0) { hit = false; break; }
                            r = a % b;
                            if (r != 0 && ((r < 0) != (b < 0))) r += b;
                            break;
                        case Op::BIN_INT_QUO:   // floored quotient
                            if (b == 0) { hit = false; break; }
                            r = a / b;
                            if ((a % b != 0) && ((a < 0) != (b < 0))) --r;
                            break;
                        case Op::BIN_INT_AND: r = a & b; break;
                        default:              r = a | b; break;   // BIN_INT_OR
                    }
                    // Operands are 54-bit, so / and % cannot overflow 64 bits;
                    // only the range of the result is left to check.
                    if (hit && proto::smallIntInRange(r)) {
                        push(f, proto::makeSmallInt(r));
                        DISPATCH_DIRECT();
                    }
                }
                push(f, lhs); push(f, rhs);
                if (op == Op::BIN_INT_MUL) {
                    if (const proto::ProtoObject* r =
                            floatOperator(ctx, op, lhs, rhs, f.m->constSym(ctx, arg))) {
                        --sp;
                        sp[-1] = r;
                        DISPATCH_FAST();
                    }
                }
                if (f.ivGroupActive) flushInstVarGroup(ctx, f);  // the send may observe self
                if (op == Op::BIN_INT_MUL || op == Op::BIN_INT_MOD || op == Op::BIN_INT_QUO) {
                    op = Op::SEND_BINARY; goto L_SEND_BINARY;
                }
                op = Op::SEND_KEYWORD; goto L_SEND_KEYWORD;
            }
            case Op::BIN_INT_SUB: L_BIN_INT_SUB: {
                FAST_NEED(2);
                const proto::ProtoObject* lhs = sp[-2];
                const proto::ProtoObject* rhs = sp[-1];
                if (proto::isSmallInt(lhs) && proto::isSmallInt(rhs)) {
                    long long r;
                    if (!subOverflows(proto::asSmallInt(lhs), proto::asSmallInt(rhs), &r)
                            && proto::smallIntInRange(r)) {
                        --sp;
                        sp[-1] = proto::makeSmallInt(r);
                        DISPATCH_FAST();
                    }
                }
                SPILL_FRAME();
                if (const proto::ProtoObject* r =
                        floatOperator(ctx, op, lhs, rhs, fp->m->constSym(ctx, arg))) {
                    --sp;
                    sp[-1] = r;
                    DISPATCH_FAST();
                }
                if (fp->ivGroupActive) flushInstVarGroup(ctx, *fp);  // the send may observe self
                op = Op::SEND_BINARY; goto L_SEND_BINARY;
            }
            case Op::BIN_INT_LE: L_BIN_INT_LE: {
                FAST_NEED(2);
                const proto::ProtoObject* lhs = sp[-2];
                const proto::ProtoObject* rhs = sp[-1];
                if (proto::isSmallInt(lhs) && proto::isSmallInt(rhs)) {
                    --sp;
                    sp[-1] = proto::asSmallInt(lhs) <= proto::asSmallInt(rhs) ? PROTO_TRUE : PROTO_FALSE;
                    DISPATCH_FAST();
                }
                SPILL_FRAME();
                if (const proto::ProtoObject* r =
                        floatOperator(ctx, op, lhs, rhs, fp->m->constSym(ctx, arg))) {
                    --sp;
                    sp[-1] = r;
                    DISPATCH_FAST();
                }
                if (fp->ivGroupActive) flushInstVarGroup(ctx, *fp);  // the send may observe self
                op = Op::SEND_BINARY; goto L_SEND_BINARY;
            }
            case Op::BIN_INT_LT: L_BIN_INT_LT: {
                FAST_NEED(2);
                const proto::ProtoObject* lhs = sp[-2];
                const proto::ProtoObject* rhs = sp[-1];
                if (proto::isSmallInt(lhs) && proto::isSmallInt(rhs)) {
                    --sp;
                    sp[-1] = proto::asSmallInt(lhs) < proto::asSmallInt(rhs) ? PROTO_TRUE : PROTO_FALSE;
                    DISPATCH_FAST();
                }
                SPILL_FRAME();
                if (const proto::ProtoObject* r =
                        floatOperator(ctx, op, lhs, rhs, fp->m->constSym(ctx, arg))) {
                    --sp;
                    sp[-1] = r;
                    DISPATCH_FAST();
                }
                if (fp->ivGroupActive) flushInstVarGroup(ctx, *fp);  // the send may observe self
                op = Op::SEND_BINARY; goto L_SEND_BINARY;
            }
            case Op::BIN_INT_GE: L_BIN_INT_GE: {
                FAST_NEED(2);
                const proto::ProtoObject* lhs = sp[-2];
                const proto::ProtoObject* rhs = sp[-1];
                if (proto::isSmallInt(lhs) && proto::isSmallInt(rhs)) {
                    --sp;
                    sp[-1] = proto::asSmallInt(lhs) >= proto::asSmallInt(rhs) ? PROTO_TRUE : PROTO_FALSE;
                    DISPATCH_FAST();
                }
                SPILL_FRAME();
                if (const proto::ProtoObject* r =
                        floatOperator(ctx, op, lhs, rhs, fp->m->constSym(ctx, arg))) {
                    --sp;
                    sp[-1] = r;
                    DISPATCH_FAST();
                }
                if (fp->ivGroupActive) flushInstVarGroup(ctx, *fp);  // the send may observe self
                op = Op::SEND_BINARY; goto L_SEND_BINARY;
            }
            case Op::BIN_INT_GT: L_BIN_INT_GT: {
                FAST_NEED(2);
                const proto::ProtoObject* lhs = sp[-2];
                const proto::ProtoObject* rhs = sp[-1];
                if (proto::isSmallInt(lhs) && proto::isSmallInt(rhs)) {
                    --sp;
                    sp[-1] = proto::asSmallInt(lhs) > proto::asSmallInt(rhs) ? PROTO_TRUE : PROTO_FALSE;
                    DISPATCH_FAST();
                }
                SPILL_FRAME();
                if (const proto::ProtoObject* r =
                        floatOperator(ctx, op, lhs, rhs, fp->m->constSym(ctx, arg))) {
                    --sp;
                    sp[-1] = r;
                    DISPATCH_FAST();
                }
                if (fp->ivGroupActive) flushInstVarGroup(ctx, *fp);  // the send may observe self
                op = Op::SEND_BINARY; goto L_SEND_BINARY;
            }
            case Op::BIN_INT_EQ: L_BIN_INT_EQ: {
                FAST_NEED(2);
                const proto::ProtoObject* lhs = sp[-2];
                const proto::ProtoObject* rhs = sp[-1];
                if (proto::isSmallInt(lhs) && proto::isSmallInt(rhs)) {
                    --sp;
                    sp[-1] = proto::asSmallInt(lhs) == proto::asSmallInt(rhs) ? PROTO_TRUE : PROTO_FALSE;
                    DISPATCH_FAST();
                }
                SPILL_FRAME();
                if (const proto::ProtoObject* r =
                        floatOperator(ctx, op, lhs, rhs, fp->m->constSym(ctx, arg))) {
                    --sp;
                    sp[-1] = r;
                    DISPATCH_FAST();
                }
                if (fp->ivGroupActive) flushInstVarGroup(ctx, *fp);  // the send may observe self
                op = Op::SEND_BINARY; goto L_SEND_BINARY;
            }
            case Op::SEND_UNARY: L_SEND_UNARY:
            case Op::SEND_BINARY: L_SEND_BINARY:
            case Op::SEND_KEYWORD: L_SEND_KEYWORD:
            case Op::SEND_SUPER: L_SEND_SUPER: {
                SPILL_FRAME();
                Frame& f = *fp;
                // pop N args (0 for unary, 1 for binary, count from selector
                // for keyword / super)
                int argcOp = (op == Op::SEND_UNARY)  ? 0
                           : (op == Op::SEND_BINARY) ? 1
                           : /* keyword */ 0;
                const std::string& selStr = f.m->constSymbol(arg);
                if (op == Op::SEND_KEYWORD)
                    argcOp = static_cast<int>(f.m->constSymbolColons(arg));
                // BL-1: a `super` send is its own instruction: the compiler
                // pushes self and the arguments, then SEND_SUPER, so only
                // this send looks up above the defining class -- not a send
                // in its arguments (`super foo: self bar`), which a flag
                // armed by the receiver and consumed by the next send got
                // wrong.
                const bool isSuperSend = (op == Op::SEND_SUPER);
                if (isSuperSend)
                    argcOp = static_cast<int>(BytecodeModule::sendArgCount(op, selStr));

                if (static_cast<int>(f.sp) < argcOp + 1)
                    throw NativeError("SEND with insufficient stack");
                // F6 v3 E3: pop args/receiver off the operand stack. `pop`
                // only decrements sp — the values remain physically in the
                // frame's slot region, which the GC traces in full (the whole
                // automaticLocals array is scanned, not just [0, sp)). So the
                // popped objects stay rooted while we build the send below,
                // even though `sendArgs` is a plain C++ array.
                //
                // callArgs is [receiver, arg1 .. argn], the layout a method
                // frame takes, so a method call needs no second array;
                // sendArgs is its tail. A send of more than kInlineSendArgs
                // arguments (a keyword message may have any number of parts)
                // uses the engine's wideCallArgs_ instead (ExecutionEngine.h).
                constexpr int kInlineSendArgs = 8;
                const proto::ProtoObject* inlineCallArgs[kInlineSendArgs + 1];
                const proto::ProtoObject** callArgs = inlineCallArgs;
                if (argcOp > kInlineSendArgs) [[unlikely]] {
                    wideCallArgs_.resize(static_cast<std::size_t>(argcOp) + 1);
                    callArgs = wideCallArgs_.data();
                }
                const proto::ProtoObject** sendArgs = callArgs + 1;
                for (int i = argcOp - 1; i >= 0; --i)
                    sendArgs[i] = pop(f);
                const proto::ProtoObject* recv = pop(f);
                callArgs[0] = recv;

                // Selector symbol — interned once and cached on the module
                // (constSym), not re-interned on every send.
                auto* selSym = f.m->constSym(ctx, arg);
                // `selSym` needs no pin across the allocations below: an
                // interned symbol is perennial (protoCore builds it outside
                // every freelist, so no cycle can reclaim it). The pin this
                // used to take dates from when the selector was a fresh,
                // collectable string (the known #5 bug).

                // F6-A4: actor fast-path. If the receiver is an actor (i.e.
                // carries a __wrapped__ attribute installed by Object>>asActor),
                // we bypass the synchronous dispatch entirely. The send is
                // converted into a Message envelope, enqueued on the actor's
                // mailbox, the actor is scheduled, and a fresh pending Future
                // is pushed onto the operand stack as the apparent result of
                // the send. The actual method execution happens later when
                // STRuntime::drainOne pulls a message from the mailbox.
                // Only an object can be an actor proxy: a SmallInteger
                // receiver, the commonest immediate, skips the probe.
                if (!proto::isSmallInt(recv)
                    && rt_.isActor(ctx, recv) && !isActorLocalSelector(selStr)) {
                    const proto::ProtoString* msgSelKey =
                        bs_.sym.selector;
                    const proto::ProtoString* msgArgsKey =
                        bs_.sym.args;
                    const proto::ProtoString* msgFutKey =
                        bs_.sym.future;

                    // Allocate a fresh pending Future.
                    // F6 v3 E5: `fut` is held in a C++ local across newChild,
                    // newList, the argument loop, three setAttribute calls on
                    // mutable objects, the mailbox push and schedule() — all
                    // of which allocate. Pin it.
                    auto* fut = const_cast<proto::ProtoObject*>(rt_.newFuture(ctx));
                    TransientPin pinFut(ctx, fut);
                    // The actor that will settle this future: Future>>wait
                    // follows it to detect a cycle of actors waiting on each
                    // other (see detectWaitCycle in future_prims.cpp).
                    fut->setAttribute(ctx, bs_.sym.targetActor, recv);

                    // Build the message envelope. F6 v6 (2026-05-23 night):
                    // the envelope is built IMMUTABLE. After construction
                    // its only consumer is drainOne, which `getAttribute`s
                    // its three fields and then drops the reference — the
                    // envelope is never mutated. An immutable setAttribute
                    // returns a fresh ProtoObjectCell with the new
                    // attribute, allocating one SparseList node + one cell
                    // (vs the mutable path's three allocations + shard CAS
                    // + global mutex). Saves ~ 1 cell per setAttribute
                    // and removes the mutable shard contention entirely;
                    // with 100K SENDs that is ~ 300K cells.
                    const proto::ProtoObject* msg =
                        bs_.objectProto->newChild(
                            ctx, /*isMutable=*/false);
                    TransientPin pinMsg(ctx, msg);

                    // Build args ProtoList by FIFO appendLast of each arg.
                    // F6 v3 E5: `argsList` is rebuilt by appendLast each turn
                    // (structural-sharing COW) and then held across the
                    // setAttribute calls. A single pin tracks the latest list
                    // value via reset(); the previous values become garbage
                    // immediately and need no rooting.
                    auto* argsList = ctx->newList();
                    TransientPin pinArgsList(
                        ctx, reinterpret_cast<const proto::ProtoObject*>(argsList));
                    for (int i = 0; i < argcOp; ++i) {
                        argsList = argsList->appendLast(ctx, sendArgs[i]);
                        pinArgsList.reset(
                            reinterpret_cast<const proto::ProtoObject*>(argsList));
                    }

                    // Immutable setAttribute: each call returns a NEW cell.
                    // Reseat the local handle and the pin to keep the latest
                    // version anchored.
                    msg = msg->setAttribute(ctx, msgSelKey,
                                            reinterpret_cast<const proto::ProtoObject*>(selSym));
                    pinMsg.reset(msg);
                    msg = msg->setAttribute(ctx, msgArgsKey, argsList->asObject(ctx));
                    pinMsg.reset(msg);
                    msg = msg->setAttribute(ctx, msgFutKey, fut);
                    pinMsg.reset(msg);

                    // Push onto the actor's ProtoMPSCQueue mailbox: lock-free,
                    // O(1), one cell, and safe from any number of concurrent
                    // senders. It replaces a compare-and-swap retry loop that
                    // rebuilt the whole mailbox list on every send and again on
                    // every pop — quadratic in the depth of an undrained
                    // mailbox. The collector traces the queued messages, so the
                    // envelope needs no further root once it is pushed.
                    rt_.actorMailbox(ctx, recv)->push(ctx, msg);

                    // Schedule the actor for processing and stash the Future
                    // as the apparent result of the send. The push happens
                    // BEFORE schedule(): that mailbox-then-sched order is what
                    // lets finishDrain decide at turn end without a lock (see
                    // STRuntime::finishDrain).
                    rt_.schedule(ctx, recv);
                    push(f, fut);
                    DISPATCH_SCOPED();
                    break;
                }

                // F6 v3 A2: direct block invocation fast-path. If the
                // receiver carries `__bc_ptr__` as an OWN attribute (it is a
                // BlockClosure built by PUSH_BLOCK) AND the selector is a
                // `value`-family selector matching its formal-arg count, we
                // push a block Frame onto frames_ and let runLoop continue.
                // This is the equivalent of the user-method push-frame path
                // (F6 v3 A) but specialised for blocks: no self-binding into
                // slot 0, args go into slots 0..argcOp-1, captured dict
                // threaded from the closure's `__captured__` attribute.
                //
                // The legacy path (primitive `prim_Block_value` in
                // block_prims.cpp spinning a fresh recursive
                // ExecutionEngine) remains as a fallback for indirect block
                // invocation (e.g. via `perform:` once that exists, or any
                // dispatch path that does NOT come through SEND_UNARY /
                // SEND_KEYWORD here). It is also still used by
                // `ifTrue:`/`whileTrue:`/`thenDo:` primitives that take a
                // block as an argument and evaluate it internally — those
                // remain non-yieldable. See the limitation block at the top
                // of this file.
                {
                    const proto::ProtoString* recvBcKey =
                        bs_.sym.bcPtr;
                    const proto::ProtoString* recvHomeKey =
                        bs_.sym.homeFrame;
                    const proto::ProtoString* recvBlkSelfKey =
                        bs_.sym.blockSelf;
                    // getAttribute walks the receiver first then the proto
                    // chain. `__bc_ptr__` is set only on BlockClosures (by
                    // PUSH_BLOCK), never on `blockProto` itself, so a hit
                    // here is unambiguous evidence that `recv` is a block.
                    // Only a value-family selector (value, value:,
                    // value:value:, ...) can take this path, so the selector
                    // is tested first and only such a send probes the
                    // receiver for __bc_ptr__ (0.10.0: every send to an
                    // object paid that probe). SEND_BINARY never matches.
                    const bool isValueFamily =
                        (op == Op::SEND_UNARY || op == Op::SEND_KEYWORD)
                        && f.m->constIsBlockValue(arg);
                    const protoST::BytecodeModule* recvCode = isValueFamily
                        ? blockCodeOfCached(rt_, ctx, recv->getOwnAttributeDirect(ctx, recvBcKey))
                        : nullptr;
                    if (recvCode) {
                        if (isValueFamily) {
                            const protoST::BytecodeModule* sub = recvCode;
                            if (sub->argCount() != argcOp) {
                                // A catchable Error (with the trace when
                                // unhandled), like any other runtime error.
                                const std::string msg =
                                    "block arg count mismatch (expected " +
                                    std::to_string(sub->argCount()) +
                                    ", got " + std::to_string(argcOp) + ")";
                                signalNativeError(rt_, ctx, msg);
                                throw NativeError(msg);   // not reached: Error is not resumable
                            }
                            // Track 1 slice 1: read the block's home method
                            // activation, stamped by PUSH_BLOCK. The block
                            // frame inherits it as its homeFrameId so an
                            // `^expr` inside the block returns from that
                            // method, not just from the block. Absent only
                            // for blocks not built by PUSH_BLOCK — fall back
                            // to 0 ("own home", a plain local return).
                            proto::proto_ulong blkHome = 0;
                            // A body that cannot use it skips the lookup.
                            const proto::ProtoObject* homeObj = sub->usesHome()
                                ? recv->getOwnAttributeDirect(ctx, recvHomeKey) : nullptr;
                            if (homeObj && homeObj != PROTO_NONE)
                                blkHome = static_cast<proto::proto_ulong>(
                                    homeObj->asLong(ctx));

                            // CLO Part 1: blocks bind args into locals
                            // 0..argcOp-1. The block frame's `self` (header
                            // slot, baseSlot+1) is the `self` stamped onto
                            // the block by PUSH_BLOCK as `__block_self__` —
                            // the receiver of the method the block was
                            // textually created in. PUSH_SELF / PUSH_INSTVAR
                            // inside the block read that header slot and so
                            // resolve to the enclosing method's receiver.
                            // Absent only for blocks not built by PUSH_BLOCK
                            // — fall back to PROTO_NONE.
                            const proto::ProtoObject* blkSelf =
                                recv->getOwnAttributeDirect(ctx, recvBlkSelfKey);
                            if (!blkSelf || blkSelf == PROTO_NONE)
                                blkSelf = PROTO_NONE;
                            if (frameTooDeep(sub, static_cast<unsigned int>(argcOp))) [[unlikely]] {
                                signalTooDeep(ctx, f);
                                DISPATCH_DIRECT();
                            }
                            pushFrame(sub, /*self=*/blkSelf, /*captured=*/recv,
                                      sendArgs,
                                      static_cast<unsigned int>(argcOp),
                                      blkHome);
                            frames_.back().capturedPending = true;
                            // Call entry is a safepoint (see gcSafepoint).
                            gcSafepoint(ctx);
                            // `f` is now invalidated when frames_ grows
                            // its backing storage. DISPATCH_DIRECT
                            // re-reads frames_.back() and dispatches the
                            // block from its pc=0.
                            DISPATCH_DIRECT();
                        }
                    }
                }

                // Lookup starts at the receiver's method holder (methodHolder,
                // Bootstrap.h): an instance itself, whose chain reaches the
                // methods of its class, or for a class object its metaclass
                // (D52), never the class's own instance-side methods.
                //
                // Note: getAttribute on a tagged immediate (SmallInteger,
                // Boolean, ...) correctly delegates to its protoCore
                // prototype slot (smallIntegerPrototype etc.), which our
                // bootstrap has already re-pointed at the protoST
                // prototypes (see Bootstrap.cpp).
                //
                // BL-1: `super` sends. The receiver value (`recv`) is the
                // same object as `self` — it is still bound into the callee's
                // local 0 and passed to primitives. What differs is WHERE the
                // method lookup begins: not at `recv` itself, but one level
                // above the class that defines the currently executing
                // method (f.m->definingClass()). We resolve that class via
                // globals, take its first parent, and look the selector up
                // from there. This correctly skips an override on the
                // receiver's own class while still finding the inherited
                // implementation.
                const proto::ProtoObject* lookupFrom = methodHolder(bs_, ctx, recv);
                // T3-b: when a `super` send resolves the inherited method by
                // a multi-parent depth-first walk, the resolved attribute is
                // captured here so the shared lookup below uses it directly
                // rather than re-running getAttribute from a single node.
                bool superResolved = false;
                const proto::ProtoObject* superResolvedAttr = nullptr;
                if (isSuperSend) {
                    const std::string& defCls = f.m->definingClass();
                    if (defCls.empty())
                        signalCatchable(rt_, ctx,
                            "super send outside a method body");
                    // T3-a: resolve the defining class by IDENTITY, not by
                    // re-resolving its name through the global namespace.
                    //
                    // The defining class is recorded by the compiler only as a
                    // *name* (BL-1). A name lookup through `globals()` breaks the
                    // moment the defining class is not a top-level global —
                    // notably a class defined inside an imported module: the
                    // module's classes are attributes of the module object, not
                    // globals of the importing program. So a `super` send inside
                    // such a module's own method would fail to resolve.
                    //
                    // Instead, walk the receiver's own prototype chain (which is
                    // built from real object identities — `FastCounter` ->
                    // `Counter` -> `Object`, crossing module boundaries freely)
                    // and find the chain entry whose `__class_name__` equals the
                    // defining class name. That entry IS the defining class
                    // object; its first parent is the superclass where the
                    // inherited implementation lives. This is robust regardless
                    // of where the class was defined.
                    // Cached on Bootstrap (see Bootstrap.h) — same per-space
                    // discipline as the inline createSymbol call but read once
                    // at construction instead of on every super send.
                    const proto::ProtoString* classNameSym = bs_.sym.className;
                    // By identity when the method was installed with
                    // __installMethod:as: (its class's __class_id__), by name
                    // otherwise. A name match took the first class of that
                    // name on the chain: with `m Figura subclass: #Figura` the
                    // imported Figura's `super` found the local Figura and
                    // recursed.
                    const std::int64_t defClsId = f.m->definingClassId();
                    const proto::ProtoObject* defClsObj = nullptr;
                    {
                        // T3-b: bounded depth-first, left-to-right walk over
                        // the FULL parent list, starting at the receiver. With
                        // single inheritance this follows parent 0, identical
                        // to the pre-T3-b behaviour. With multiple parents
                        // (a `uses:` class) the defining class may be reached
                        // through any parent subtree — a mixin's own method
                        // doing a `super` send — so every parent must be
                        // searched, in resolution order.
                        // D52: the chain of the receiver's method holder --
                        // for a class, its metaclass chain, where its
                        // class-side methods are defined.
                        std::vector<const proto::ProtoObject*> stack;
                        stack.push_back(lookupFrom);
                        for (int hops = 0; !stack.empty() && hops < 4096;
                             ++hops) {
                            const proto::ProtoObject* node = stack.back();
                            stack.pop_back();
                            if (!node || node == PROTO_NONE) continue;
                            if (defClsId != 0) {
                                auto* own =
                                    node->getOwnAttributeDirect(ctx, bs_.sym.classId);
                                if (own && own != PROTO_NONE && own->isInteger(ctx)
                                    && own->asLong(ctx) == defClsId) {
                                    defClsObj = node;
                                    break;
                                }
                            } else {
                                auto* own =
                                    node->getOwnAttributeDirect(ctx, classNameSym);
                                if (own && own != PROTO_NONE) {
                                    auto* nameStr = own->asString(ctx);
                                    if (nameStr &&
                                        defCls == nameStr->toStdString(ctx)) {
                                        defClsObj = node;
                                        break;
                                    }
                                }
                            }
                            auto* ps = node->getParents(ctx);
                            if (ps) {
                                // Push parents in reverse so the depth-first
                                // pop order is left-to-right (parent 0 first).
                                proto::proto_ulong sz = ps->getSize(ctx);
                                for (proto::proto_ulong k = sz; k > 0; --k)
                                    stack.push_back(
                                        ps->getAt(ctx, listIndex(k - 1)));
                            }
                        }
                    }
                    if (!defClsObj || defClsObj == PROTO_NONE) {
                        // Fallback: the receiver's chain does not name the
                        // defining class (e.g. a class object used directly as
                        // receiver, or a built-in). Resolve through globals as
                        // before so existing behaviour is preserved.
                        auto* clsSym = proto::ProtoString::createSymbol(
                            ctx, defCls.c_str());
                        TransientPin pinClsSym(
                            ctx, reinterpret_cast<const proto::ProtoObject*>(
                                     clsSym));
                        auto* g = rt_.globals();
                        defClsObj = g ? g->getAttribute(ctx, clsSym) : nullptr;
                    }
                    if (!defClsObj || defClsObj == PROTO_NONE)
                        signalCatchable(rt_, ctx,
                            "super: cannot resolve defining class " + defCls);
                    // T3-b: `super` across multiple parents. Single
                    // inheritance has one parent; the defining class then has
                    // exactly one place the inherited method can live, and the
                    // pre-T3-b behaviour (search parent 0) is unchanged.
                    //
                    // With multiple parents (a class assembled with `uses:`
                    // mixins) the inherited implementation may live in ANY of
                    // the defining class's parent subtrees. `super` must take
                    // the NEXT class in the resolution order after the
                    // defining class: depth-first, left-to-right over
                    // `getParents` — the primary superclass subtree first,
                    // then each mixin subtree in listed order. The diamond
                    // case (a selector reachable via two parents) resolves to
                    // the first in this order.
                    //
                    // `getAttribute` already performs the depth-first walk of
                    // a single subtree (the node itself plus its parents), so
                    // searching each parent in order via `getAttribute` and
                    // taking the first non-nil hit yields exactly that order.

                    auto* parents = defClsObj->getParents(ctx);
                    if (!parents || parents->getSize(ctx) == 0)
                        signalCatchable(rt_, ctx,
                            "super: class " + defCls + " has no superclass");
                    const proto::ProtoObject* superAttr = nullptr;
                    proto::proto_ulong pcount = parents->getSize(ctx);
                    for (proto::proto_ulong pi = 0; pi < pcount; ++pi) {
                        const proto::ProtoObject* parent =
                            parents->getAt(ctx, listIndex(pi));
                        if (!parent || parent == PROTO_NONE) continue;
                        const proto::ProtoObject* hit =
                            parent->getAttribute(ctx, selSym);
                        if (hit && hit != PROTO_NONE) {
                            superAttr = hit;
                            break;
                        }
                    }
                    // Reaching here with no hit means no parent subtree
                    // defines the selector — fall through to `doesNotUnderstand`
                    // exactly as a normal failed lookup would. Anchor the
                    // lookup at parent 0 so the unresolved path below still has
                    // a coherent `lookupFrom` (its getAttribute also returns
                    // nil, so the doesNotUnderstand signal fires).
                    superResolvedAttr = superAttr;
                    superResolved = true;
                    lookupFrom = parents->getAt(ctx, 0);
                }
                // K14, D52: lookupFrom is the receiver's method holder (a
                // class's metaclass), so a class finds its class-side methods
                // and the class protocol, and an instance never sees them.
                const proto::ProtoObject* attr = superResolvedAttr;
                if (!superResolved) attr = lookupFrom->getAttribute(ctx, selSym);
                if (!attr || attr == PROTO_NONE) {
                    // D3 (MNT-b2): an unresolved selector is NOT a hard abort.
                    // It happens inside the engine's own SEND dispatch, never
                    // inside a primitive, so it bypasses the EXC-d
                    // `translateNativeException` boundary (which wraps only the
                    // primitive call below). Signal a catchable
                    // `MessageNotUnderstood` (a subclass of `Error`) through
                    // the normal `signalInstance` handler-stack path, so
                    // `[ obj bogusSel ] on: Error do: [:e| …]` catches it and
                    // `e messageText` reads back informatively. With no
                    // handler, `defaultAction` throws `UnhandledSTException`,
                    // preserving the previous uncaught-error behaviour for the
                    // top level / REPL. `UnwindToHandler` from a `return:`
                    // handler propagates out of runLoop untouched (the engine
                    // does not catch it) straight to the owning `on:do:`.
                    auto* r = doesNotUnderstand(ctx, recv, selStr, sendArgs,
                                                static_cast<int>(argcOp));
                    // A resumable handler (`resume:`) would let `signalInstance`
                    // return a value here — push it as the send's result. A
                    // MessageNotUnderstood is non-resumable, so in practice the
                    // line above either threw or this pushes nil; handling it
                    // keeps the send well-formed regardless.
                    push(f, r ? r : PROTO_NONE);
                    DISPATCH_DIRECT();
                    break;
                }
                // F4-U4: a user method is a Block-shaped wrapper carrying
                // __bc_ptr__, installed by Compiler-emitted
                // __installMethod:as:; it runs in a frame pushed on this
                // engine. A primitive is a protoCore native method cell
                // (bindPrimitive), called directly. Anything else is a value.
                const proto::ProtoString* bcKey =
                    bs_.sym.bcPtr;
                // A user method is an object carrying __bc_ptr__; for a
                // primitive (a method value) or any other non-object,
                // getOwnAttributeDirect answers nullptr at once.
                const proto::ProtoObject* bcRef = attr->getOwnAttributeDirect(ctx, bcKey);
                const protoST::BytecodeModule* sub =
                    bcRef ? blockCodeOfCached(rt_, ctx, bcRef) : nullptr;
                if (sub) {
                    // User method: F6 v3 A previously recursed via
                    //   ExecutionEngine subEng(rt_);
                    //   subEng.runWithArgs(...)
                    // — i.e. a new C++ stack frame per Smalltalk call.
                    // Now we push a Frame onto our own frames_ instead and
                    // let runLoop pick it up. The callee's eventual
                    // RETURN/RETURN_TOP pops its frame and pushes its
                    // result onto OUR opStack (this very `f.opStack`,
                    // though by then `f` is a dangling reference).
                    if (sub->argCount() != argcOp + 1) {
                        signalCatchable(rt_, ctx,
                            "method " + selStr + " expects " +
                            std::to_string(sub->argCount() - 1) +
                            " args, got " + std::to_string(argcOp));
                    }
                    // A body that only answers a value runs without a frame
                    // (BytecodeModule::quickBody); with a debugger attached
                    // it gets one, to stop in.
                    const auto quick = sub->quickBody();
                    const proto::ProtoObject* initPending = nullptr;
                    if (quick.kind == BytecodeModule::Quick::New) {
                        if (!isSuperSend && !dbg_.attached()) {
                            if (const proto::ProtoObject* made =
                                    quickNew(ctx, sub, lookupFrom, recv, &initPending)) {
                                push(f, made);
                                DISPATCH_DIRECT();
                            }
                            // Rooted in the receiver's slot, which pushFrame
                            // does not touch, until the frame holds it.
                            if (initPending) { push(f, initPending); pop(f); }
                        }
                    } else if (quick.kind != BytecodeModule::Quick::None && !dbg_.attached()) {
                        const proto::ProtoObject* r = nullptr;
                        switch (quick.kind) {
                            case BytecodeModule::Quick::Self:  r = recv; break;
                            case BytecodeModule::Quick::Local: r = callArgs[quick.arg]; break;
                            case BytecodeModule::Quick::InstVar:   // PUSH_INSTVAR
                                r = (recv && recv != PROTO_NONE)
                                    ? recv->getAttribute(ctx, sub->ivSymbol(ctx, quick.arg))
                                    : nullptr;
                                break;
                            case BytecodeModule::Quick::True:  r = PROTO_TRUE; break;
                            case BytecodeModule::Quick::False: r = PROTO_FALSE; break;
                            default: break;
                        }
                        push(f, r ? r : PROTO_NONE);
                        DISPATCH_DIRECT();
                    }

                    // F6 v3 E3: local 0 = recv (self), locals 1..argcOp =
                    // call args. pushFrame packs them into the callee's
                    // region inside the GC-traced automaticLocals.
                    // Receiver and arguments, contiguous (callArgs above).
                    const proto::ProtoObject* const* methodArgs = callArgs;
                    if (frameTooDeep(sub, static_cast<unsigned int>(argcOp) + 1)) [[unlikely]] {
                        signalTooDeep(ctx, f);
                        DISPATCH_DIRECT();
                    }
                    pushFrame(sub, /*self=*/recv, /*captured=*/attr, methodArgs,
                              static_cast<unsigned int>(argcOp) + 1);
                    frames_.back().capturedPending = true;
                    if (initPending) {
                        // Continue the constructor at `instance initialize`.
                        Frame& nf = frames_.back();
                        setLocal(nf, quick.arg, initPending);
                        push(nf, initPending);
                        nf.pc = BytecodeModule::kNewInitializePc;
                    }
                    // Call entry is a safepoint (see gcSafepoint): a
                    // recursion that never loops reaches no back-edge.
                    gcSafepoint(ctx);
                    // `f` is now invalidated by the vector growth (when it
                    // reallocates). DISPATCH_DIRECT re-reads frames_.back()
                    // and dispatches the callee from its pc=0.
                    DISPATCH_DIRECT();
                }
                if (const proto::ProtoMethod native = attr->asMethod(ctx)) {
                    // A primitive (or another runtime's exported method):
                    // called with the receiver as `self` and the operand
                    // array as its positional arguments, nothing copied.
                    const proto::ProtoArguments positional(
                        sendArgs, static_cast<unsigned>(argcOp));
                    // F6 v3 A note: this primitive call MAY itself end up
                    // invoking invokeBlock() (e.g. ifTrue:, thenDo:, value)
                    // which spins up a FRESH ExecutionEngine on the C++ stack.
                    // That secondary engine has its own independent frames_
                    // and does not interact with ours. The bounded primitive-
                    // nesting depth makes that acceptable for F6 v3 A; the
                    // unbounded user-method recursion was the actual target of
                    // this refactor and is now gone.
                    //
                    // EXC-d: this is the engine's single native-primitive call
                    // boundary. Wrap it in translateNativeException so a C++
                    // exception thrown by the primitive (a std::runtime_error
                    // from a bad selector / arity / arithmetic, or any UMD-native
                    // throw) becomes a catchable protoST Error. The control-flow
                    // siblings (NonLocalReturn / UnwindToHandler / RetrySignal /
                    // ResumeSignal / PassSignal / FutureYield) and DebuggerHalt /
                    // UnhandledSTException are re-thrown untouched by the wrapper,
                    // so primitives that raise them on purpose are unaffected.
                    auto* result = translateNativeException(
                        rt_, ctx,
                        [&] { return callMethodCell(native, ctx, recv, &positional, nullptr); });
                    push(f, result ? result : PROTO_NONE);
                    DISPATCH_DIRECT();
                    break;
                }
                // F5-M3: member-access semantics. An attribute that is neither
                // a user method nor a native method is a value: a unary send
                // reads it -- this is what lets `m Greeter` resolve the class
                // stored on a module wrapper (or any plain value attribute).
                // For non-unary sends, treating a value as a method is an
                // error.
                if (argcOp == 0) {
                    push(f, attr);
                    DISPATCH_DIRECT();
                    break;
                }
                signalCatchable(rt_, ctx,
                    "#" + selStr + ": the attribute is a value, not a method; "
                    "only unary sends read value attributes");
            }
            case Op::SEND_CALL: L_SEND_CALL: {
                // protoCore-style call-form send (positional + named args).
                // The operand names a *mangled* selector symbol of the form
                // `<name>#<nPos>[#<sortedKey1>#<sortedKey2>...]`. We parse it
                // once per const-pool slot into a CallDescriptor and publish
                // it on the module, so subsequent passes through the same
                // send site skip the string split entirely.
                SPILL_FRAME();
                Frame& f = *fp;
                const BytecodeModule::CallDescriptor* descPtr =
                    f.m->callDescriptor(arg);
                if (!descPtr) {
                    // Parse `<name>#<nPos>[#<key1>...]`. Selectors are
                    // never empty; the mangling always yields at least the
                    // two-segment `<name>#0` form for a zero-arg call.
                    //
                    // D25: parse into a private descriptor and publish it
                    // only when complete. Another worker may be running this
                    // send site for the first time too; a published
                    // descriptor is never written again.
                    auto descSlot =
                        std::make_unique<BytecodeModule::CallDescriptor>();
                    const std::string& mangled = f.m->constSymbol(arg);
                    descSlot->mangled = mangled;
                    size_t hash1 = mangled.find('#');
                    if (hash1 == std::string::npos) {
                        throw NativeError(
                            "SEND_CALL: malformed call selector '" +
                            mangled + "' (missing nPos delimiter)");
                    }
                    std::string namePart = mangled.substr(0, hash1);
                    size_t hash2 = mangled.find('#', hash1 + 1);
                    std::string nPosPart =
                        (hash2 == std::string::npos)
                            ? mangled.substr(hash1 + 1)
                            : mangled.substr(hash1 + 1, hash2 - hash1 - 1);
                    int parsedNPos = 0;
                    try { parsedNPos = std::stoi(nPosPart); }
                    catch (...) {
                        throw NativeError(
                            "SEND_CALL: malformed call selector '" +
                            mangled + "' (nPos not an integer)");
                    }
                    descSlot->name = proto::ProtoString::createSymbol(
                        ctx, namePart.c_str());
                    descSlot->nPos = parsedNPos;
                    if (hash2 != std::string::npos) {
                        size_t pos = hash2 + 1;
                        while (pos <= mangled.size()) {
                            size_t next = mangled.find('#', pos);
                            std::string key =
                                (next == std::string::npos)
                                    ? mangled.substr(pos)
                                    : mangled.substr(pos, next - pos);
                            if (!key.empty()) {
                                descSlot->sortedKeys.push_back(
                                    proto::ProtoString::createSymbol(
                                        ctx, key.c_str()));
                            }
                            if (next == std::string::npos) break;
                            pos = next + 1;
                        }
                    }
                    descPtr = f.m->publishCallDescriptor(arg, std::move(descSlot));
                }
                const auto& desc = *descPtr;
                const int callNPos    = desc.nPos;
                const int callNNamed  = static_cast<int>(desc.sortedKeys.size());
                const int callTotal   = callNPos + callNNamed;
                if (callTotal > 16) {
                    signalCatchable(rt_, ctx, 
                        "SEND_CALL: more than 16 args not supported (v1 limit): "
                        + desc.mangled);
                }
                if (static_cast<int>(f.sp) < callTotal + 1) {
                    throw NativeError(
                        "SEND_CALL with insufficient stack for " +
                        desc.mangled);
                }
                const proto::ProtoObject* callArgs[16];
                for (int i = callTotal - 1; i >= 0; --i) {
                    callArgs[i] = pop(f);
                }
                const proto::ProtoObject* recv = pop(f);

                // The bare-name key is interned (perennial): no pin, as for
                // selSym in the keyword path.

                // Refuse actor receivers in v1 — async call-form sends
                // would need a new message-envelope shape that drainOne
                // does not yet decode. Tracked as a v2 follow-up.
                if (rt_.isActor(ctx, recv)) {
                    signalCatchable(rt_, ctx, 
                        "call-form send to an actor is not supported in v1: "
                        + desc.mangled);
                }

                // Attribute lookup uses the bare name (no mangling) — this
                // is the protoCore convention.
                const proto::ProtoObject* attr =
                    methodHolder(bs_, ctx, recv)->getAttribute(ctx, desc.name);
                if (!attr || attr == PROTO_NONE) {
                    auto* r = doesNotUnderstand(ctx, recv, desc.mangled, nullptr, 0);
                    push(f, r ? r : PROTO_NONE);
                    DISPATCH_SCOPED();
                    break;
                }

                // Bytecode method? Read declared signature and bind.
                const proto::ProtoString* bcKey  = bs_.sym.bcPtr;
                const proto::ProtoString* capKey = bs_.sym.captured;
                if (const protoST::BytecodeModule* sub =
                        blockCodeOfCached(rt_, ctx, attr->getOwnAttributeDirect(ctx, bcKey))) {
                    if (!sub->isCallForm()) {
                        // The receiver has a method under this bare name,
                        // but it was declared with Smalltalk syntax. Reject
                        // with a clear message — call-form and Smalltalk
                        // methods are distinct attributes by design.
                        signalCatchable(rt_, ctx, 
                            "method '" + std::string(desc.name->toStdString(ctx))
                            + "' is not a call-form method; called as "
                            + desc.mangled);
                    }
                    const int declNPos = sub->callPosArity();
                    const auto& declKeys = sub->callNamedKeys();
                    const int declNNamed = static_cast<int>(declKeys.size());
                    if (callNPos != declNPos) {
                        signalCatchable(rt_, ctx, 
                            "call-form method " + std::string(
                                desc.name->toStdString(ctx))
                            + " expects " + std::to_string(declNPos)
                            + " positional args, got "
                            + std::to_string(callNPos));
                    }

                    // Bind positional values directly (locals 1..nPos), then
                    // walk the declared named keys in sorted order, copying
                    // the call's value when the call provides that key and
                    // installing the unset sentinel otherwise. Reject any
                    // call-site key not present in the declaration.
                    const proto::ProtoObject* methodArgs[1 + 16];
                    methodArgs[0] = recv;
                    for (int i = 0; i < callNPos; ++i) {
                        methodArgs[1 + i] = callArgs[i];
                    }
                    int callCursor = 0;   // index into desc.sortedKeys
                    for (int i = 0; i < declNNamed; ++i) {
                        const std::string& declKey = declKeys[i];
                        bool matched = false;
                        // Advance callCursor through call-site keys while
                        // they sort BEFORE declKey — any such key is a
                        // foreign name and triggers an error.
                        while (callCursor < callNNamed) {
                            const std::string callKey =
                                desc.sortedKeys[callCursor]->toStdString(ctx);
                            if (callKey < declKey) {
                                signalCatchable(rt_, ctx, 
                                    "call-form method " + std::string(
                                        desc.name->toStdString(ctx))
                                    + " does not accept named arg '"
                                    + callKey + "'");
                            }
                            if (callKey == declKey) {
                                methodArgs[1 + callNPos + i] =
                                    callArgs[callNPos + callCursor];
                                matched = true;
                                ++callCursor;
                                break;
                            }
                            // callKey > declKey — call did not provide
                            // this declared key; leave matched=false.
                            break;
                        }
                        if (!matched) {
                            methodArgs[1 + callNPos + i] =
                                bs_.unsetMarker;
                        }
                    }
                    // Any remaining call-site keys are foreign.
                    if (callCursor < callNNamed) {
                        std::string foreign =
                            desc.sortedKeys[callCursor]->toStdString(ctx);
                        signalCatchable(rt_, ctx, 
                            "call-form method " + std::string(
                                desc.name->toStdString(ctx))
                            + " does not accept named arg '" + foreign + "'");
                    }

                    auto* capDict = attr->getOwnAttributeDirect(ctx, capKey);
                    if (capDict == PROTO_NONE) capDict = nullptr;

                    const unsigned int totalArgs =
                        static_cast<unsigned int>(1 + declNPos + declNNamed);
                    if (sub->argCount() != static_cast<int>(totalArgs)) {
                        throw NativeError(
                            "internal: call-form module argCount mismatch for "
                            + std::string(desc.name->toStdString(ctx)));
                    }
                    if (frameTooDeep(sub, totalArgs)) [[unlikely]] {
                        signalTooDeep(ctx, f);
                        DISPATCH_SCOPED();
                    }
                    pushFrame(sub, /*self=*/recv, capDict, methodArgs,
                              totalArgs);
                    gcSafepoint(ctx);  // call entry (see gcSafepoint)
                    DISPATCH_SCOPED();
                }

                // A protoCore method: a primitive, or what a module written in
                // C++ or in another language exports (proto::ProtoMethod).
                // Called directly with the receiver as `self`, the positional
                // arguments and the named ones (interned names) as array
                // descriptors. A primitive refuses named arguments. It is a
                // native boundary: a ProtoException it raises (the module's
                // own error type, protoCore's error) is signalled as a
                // Smalltalk exception with its value unchanged, and a C++
                // exception becomes an Error (translateNativeException).
                if (const proto::ProtoMethod native = attr->asMethod(ctx)) {
                    proto::ProtoKeywordArgument keywords[16];
                    for (int i = 0; i < callNNamed; ++i)
                        keywords[i] = proto::ProtoKeywordArgument{
                            desc.sortedKeys[i], callArgs[callNPos + i]};
                    const proto::ProtoArguments positional(
                        callArgs, static_cast<unsigned>(callNPos));
                    const proto::ProtoKeywordArguments named(
                        keywords, static_cast<unsigned>(callNNamed));
                    auto* result = translateNativeException(rt_, ctx, [&] {
                        return callMethodCell(native, ctx, recv, &positional,
                                              callNNamed > 0 ? &named : nullptr);
                    });
                    push(f, result ? result : PROTO_NONE);
                    DISPATCH_SCOPED();
                    break;
                }

                // Non-method attribute. Call-form requires a callable: a
                // 0-arg bare call falls back to member access (mirrors the
                // unary-send behaviour for foreign-attribute lookups).
                if (callTotal == 0) {
                    push(f, attr);
                    DISPATCH_SCOPED();
                    break;
                }

                // Non-zero args on a non-method attribute is an error.
                auto* r = doesNotUnderstand(ctx, recv, desc.mangled, nullptr, 0);
                push(f, r ? r : PROTO_NONE);
                DISPATCH_SCOPED();
                break;
            }
            case Op::JUMP: L_JUMP: {
                ip += static_cast<std::size_t>(arg) * kInstrSize;
                DISPATCH_FAST();
            }
            case Op::JUMP_BACK: L_JUMP_BACK: {
                ip -= static_cast<std::size_t>(arg) * kInstrSize;
                // S15: the loop back-edge is protoST's garbage-collection
                // safepoint. See the comment on `gcSafepoint` for why the
                // back-edge is the right place and what it fixes. It runs no
                // Smalltalk code, so the registers stay valid; the frame is
                // written back because an interrupt leaves it by exception.
                SPILL_FRAME();
                gcSafepoint(ctx);
                if (dbg_.attached()) [[unlikely]] DISPATCH_SCOPED();
                DISPATCH_FAST();
            }
            case Op::ASSERT_LOOP_BOOL: L_ASSERT_LOOP_BOOL: {
                // The condition of an inlined whileTrue: / whileFalse:
                // (Opcodes.h). A non-Boolean is replaced by the truth a
                // resumed NonBooleanReceiver gives, as in the primitives.
                FAST_NEED(1);
                if (sp[-1] == PROTO_TRUE || sp[-1] == PROTO_FALSE) DISPATCH_FAST();
                SPILL_FRAME();
                const bool truth = loopConditionIsTrue(rt_, ctx, sp[-1], fp->m->constSymbol(arg));
                LOAD_FRAME();   // the handler of NonBooleanReceiver ran Smalltalk code
                sp[-1] = truth ? PROTO_TRUE : PROTO_FALSE;
                DISPATCH_FAST();
            }
            case Op::JUMP_IF_TRUE: L_JUMP_IF_TRUE: {
                FAST_NEED(1);
                if (*--sp == PROTO_TRUE) ip += static_cast<std::size_t>(arg) * kInstrSize;
                DISPATCH_FAST();
            }
            case Op::JUMP_IF_FALSE: L_JUMP_IF_FALSE: {
                FAST_NEED(1);
                if (*--sp == PROTO_FALSE) ip += static_cast<std::size_t>(arg) * kInstrSize;
                DISPATCH_FAST();
            }
            case Op::JUMP_IF_NIL: L_JUMP_IF_NIL: {
                // An inlined nil test (Opcodes.h): peek, jump on nil.
                FAST_NEED(1);
                if (!sp[-1] || sp[-1] == PROTO_NONE)
                    ip += static_cast<std::size_t>(arg) * kInstrSize;
                DISPATCH_FAST();
            }
            case Op::JUMP_IF_NOT_NIL: L_JUMP_IF_NOT_NIL: {
                FAST_NEED(1);
                if (sp[-1] && sp[-1] != PROTO_NONE)
                    ip += static_cast<std::size_t>(arg) * kInstrSize;
                DISPATCH_FAST();
            }
            case Op::IDENTICAL: L_IDENTICAL: {
                // `==` (Opcodes.h): the identity test of Object>>==, no send.
                FAST_NEED(2);
                --sp;
                sp[-1] = sp[-1] == sp[0] ? PROTO_TRUE : PROTO_FALSE;
                DISPATCH_FAST();
            }
            case Op::JUMP_IF_NOT_BOOL: L_JUMP_IF_NOT_BOOL: {
                // The guard of an inlined value conditional (Opcodes.h):
                // a non-Boolean goes to the out-of-line doesNotUnderstand:.
                FAST_NEED(1);
                if (sp[-1] != PROTO_TRUE && sp[-1] != PROTO_FALSE)
                    ip += static_cast<std::size_t>(arg) * kInstrSize;
                DISPATCH_FAST();
            }
            case Op::PUSH_CAPTURED: L_PUSH_CAPTURED: {
                SPILL_FRAME();
                Frame& f = *fp;
                // arg = constant pool index of the (interned) symbol name.
                auto* sym = f.m->constSym(ctx, arg);
                const proto::ProtoObject* capD = getCaptured(f);
                const proto::ProtoObject* val =
                    (capD && capD != PROTO_NONE)
                        ? capD->getAttribute(ctx, sym)
                        : nullptr;
                push(f, val ? val : PROTO_NONE);
                DISPATCH_DIRECT();
                break;
            }
            case Op::STORE_CAPTURED: L_STORE_CAPTURED: {
                SPILL_FRAME();
                Frame& f = *fp;
                if (f.sp == 0)
                    throw NativeError("STORE_CAPTURED with empty stack");
                const proto::ProtoObject* val = pop(f);
                const proto::ProtoObject* capD = getCaptured(f);
                if (!capD || capD == PROTO_NONE)
                    throw NativeError("STORE_CAPTURED without captured dict");
                auto* sym = f.m->constSym(ctx, arg);
                // `sym` is interned (perennial), so it needs no pin across
                // the allocating setAttribute; `val` stays rooted in its
                // frame slot.
                // Write to the dict that owns the name: the innermost
                // activation up the parent chain that binds it. Each
                // activation binds its declared captured names on entry, so
                // the owner exists; a name bound nowhere yet lands here.
                const proto::ProtoObject* owner = capD;
                for (const proto::ProtoObject* d = capD;
                     d && d != PROTO_NONE && d != bs_.objectProto;
                     d = d->getFirstParent(ctx)) {
                    if (d->hasOwnAttribute(ctx, sym) == PROTO_TRUE) { owner = d; break; }
                }
                const_cast<proto::ProtoObject*>(owner)->setAttribute(ctx, sym, val);
                DISPATCH_SCOPED();
                break;
            }
            case Op::DEFINE_CAPTURED: L_DEFINE_CAPTURED: {
                SPILL_FRAME();
                Frame& f = *fp;
                if (f.sp == 0)
                    throw NativeError("DEFINE_CAPTURED with empty stack");
                const proto::ProtoObject* val = pop(f);
                const proto::ProtoObject* capD = getCaptured(f);
                if (!capD || capD == PROTO_NONE)
                    throw NativeError("DEFINE_CAPTURED without captured dict");
                auto* sym = f.m->constSym(ctx, arg);
                const_cast<proto::ProtoObject*>(capD)->setAttribute(ctx, sym, val);
                DISPATCH_SCOPED();
                break;
            }
            case Op::PUSH_GLOBAL: L_PUSH_GLOBAL: {
                SPILL_FRAME();
                Frame& f = *fp;
                // arg = constant pool index of the (interned) global name.
                const std::string& nameStr = f.m->constSymbol(arg);
                auto* sym = f.m->constSym(ctx, arg);
                auto* g = rt_.globals();
                auto* val = g ? g->getAttribute(ctx, sym) : nullptr;
                if (!val || val == PROTO_NONE) {
                    // A catchable Error (with the trace when unhandled).
                    const std::string msg = "undefined global: " + nameStr;
                    signalNativeError(rt_, ctx, msg);
                    throw NativeError(msg);   // not reached: Error is not resumable
                }
                push(f, val);
                DISPATCH_DIRECT();
                break;
            }
            case Op::STORE_GLOBAL: L_STORE_GLOBAL: {
                SPILL_FRAME();
                Frame& f = *fp;
                if (f.sp == 0)
                    throw NativeError("STORE_GLOBAL with empty stack");
                const proto::ProtoObject* val = pop(f);
                auto* sym = f.m->constSym(ctx, arg);
                // `sym` is interned (perennial): no pin needed across the
                // allocating setAttribute on the globals object.
                auto* g = rt_.globals();
                if (!g) throw NativeError("globals not initialized");
                // The reserved global UnsetConstantError (spec §6.9): a REPL
                // assignment to it is refused in place and binds nothing.
                // One pointer comparison; the helper runs only on a match.
                if (sym == bs_.sym.unsetConstantErrorName && bs_.unsetConstantErrorClass
                    && val != bs_.unsetConstantErrorClass) {
                    refuseReservedGlobalStore(rt_, ctx, sym, val);
                    DISPATCH_SCOPED();
                }
                g->setAttribute(ctx, sym, val);
                DISPATCH_SCOPED();
                break;
            }
            case Op::PUSH_INSTVAR: L_PUSH_INSTVAR: {
                SPILL_FRAME();
                Frame& f = *fp;
                // F4-U5: read an instance variable from `self`. `self` is
                // populated by runWithArgs into slot 0 of locals (see the
                // user-method dispatch path in SEND_*). arg is the constant-
                // pool index of the (interned) inst-var name symbol.
                //
                // We store inst vars under a mangled key ("_iv_<name>") so
                // their storage does NOT collide with same-named method
                // selectors in the receiver's prototype chain. Without this,
                // `Counter >> value ^ value.` would have the message-send
                // `c value` find the integer attribute stored by STORE_INSTVAR
                // instead of the method installed on the class, since
                // getAttribute walks own-attrs first.
                // Mangled "_iv_<name>" key, interned once and cached on the
                // module (BytecodeModule::ivSymbol) — NOT rebuilt as a
                // std::string and re-interned on every instance-variable
                // access, which the profile measured as the dominant cost.
                auto* sym = f.m->ivSymbol(ctx, arg);
                // CLO Part 1: read `self` from the frame's header self-slot
                // (baseSlot+1). For a method frame this equals local 0; for a
                // block frame local 0 is the first block argument, so the
                // header slot is the only correct source. PUSH_BLOCK stamps
                // the block's self and block invocation primes that slot.
                const proto::ProtoObject* self = getSelf(f);
                auto* val = (self && self != PROTO_NONE)
                    ? self->getAttribute(ctx, sym) : nullptr;
                push(f, val ? val : PROTO_NONE);
                DISPATCH_DIRECT();
                break;
            }
            case Op::STORE_INSTVAR: L_STORE_INSTVAR: {
                SPILL_FRAME();
                Frame& f = *fp;
                // F4-U5: write an instance variable on `self`: pop the value
                // (it stays rooted in its slot) and set it under the module's
                // cached "_iv_<name>" key on the frame's `self` (the header
                // slot, right for method and block frames alike).
                // storeInstVar refuses a write to an immutable receiver
                // instead of losing it (review M1; this handler wrote
                // directly, without that check, until 0.10.0).
                const proto::ProtoObject* val = pop(f);
                storeInstVar(ctx, f, arg, val);
                DISPATCH_DIRECT();
                break;
            }
            case Op::STORE_CONST_INSTVAR: L_STORE_CONST_INSTVAR: {
                // `:=` to a constant (explicit-state spec §6.2): pop the
                // value and CAS it in from unset (storeConstInstVar). A
                // refused store signals ModificationForbidden in place.
                SPILL_FRAME();
                Frame& f = *fp;
                const proto::ProtoObject* val = pop(f);
                storeConstInstVar(ctx, f, arg, val);
                DISPATCH_DIRECT();
                break;
            }
            case Op::STORE_ONCE_INSTVAR: L_STORE_ONCE_INSTVAR: {
                // `:=` to a write-once variable (explicit-state spec §6.3),
                // stack `x v -> w` (pre-flight ruling C2): pop the value,
                // CAS it in from unset (storeOnceInstVar), and replace the
                // DUPed copy below it with the value the variable holds
                // afterwards. The helper may run Smalltalk code (the
                // installed value's `=`, a handler), so the frame is
                // re-acquired after it; its pins live inside it.
                const proto::ProtoObject* w;
                SPILL_FRAME();
                {
                    Frame& f = *fp;
                    if (f.sp < 2)
                        throw NativeError("STORE_ONCE_INSTVAR stack underflow");
                    const proto::ProtoObject* val = pop(f);
                    w = storeOnceInstVar(ctx, f, arg, val);
                }
                Frame& f = frames_.back();
                pop(f);
                push(f, w ? w : PROTO_NONE);
                DISPATCH_DIRECT();
                break;
            }
            case Op::PUSH_CONST_INSTVAR: L_PUSH_CONST_INSTVAR: {
                // A read of a constant (explicit-state spec §6.2). A
                // constant is the receiver's OWN attribute, as for its
                // store and for instVarNamed:, so it is read own-only (as
                // PUSH_OWN_INSTVAR reads): a same-named class-instance
                // variable or class attribute up the chain never answers
                // for it. An unset constant (absent or nil) signals
                // UnsetConstantError (M14) in place instead of answering
                // nil. The signal runs handlers on top of this
                // frame, so the frame is re-acquired after the helper, which
                // keeps the slow path out of line.
                const proto::ProtoObject* val;
                SPILL_FRAME();
                {
                    Frame& f = *fp;
                    auto* sym = f.m->ivSymbol(ctx, arg);
                    const proto::ProtoObject* self = getSelf(f);
                    val = (self && self != PROTO_NONE) ? self->getOwnAttributeDirect(ctx, sym)
                                                       : nullptr;
                    if (!val || val == PROTO_NONE)
                        val = unsetConstantRead(ctx, f, arg);
                }
                Frame& f = frames_.back();
                push(f, val ? val : PROTO_NONE);
                DISPATCH_DIRECT();
                break;
            }
            case Op::IVAR_GROUP: L_IVAR_GROUP: {
                // A write of an instance-variable write group, not its last
                // (see "Instance-variable write groups" above). The value
                // stays on the operand stack either way.
                SPILL_FRAME();
                Frame& f = *fp;
                if (f.sp == 0)
                    throw NativeError("IVAR_GROUP empty stack");
                const auto& e = f.m->instVarGroupEntry(arg);
                if (e.position == 0) {
                    // A null self is reported by the per-write path, at the
                    // first write, as STORE_INSTVAR reports it.
                    const proto::ProtoObject* self = getSelf(f);
                    f.ivGroupActive = self && self != PROTO_NONE
                                      && !dbg_.attached();
                    f.ivGroupPending = 0;
                    f.ivGroupBase = f.sp - 1;
                    f.ivGroupFirst = arg;
                }
                if (f.ivGroupActive) {
                    ++f.ivGroupPending;
                } else {
                    storeInstVar(ctx, f, e.nameConst, peek(f));
                }
                DISPATCH_DIRECT();
                break;
            }
            case Op::IVAR_GROUP_END: L_IVAR_GROUP_END: {
                // The last write of a group: publish the run as one version
                // of self, or write this one variable when the run is being
                // written per write; then leave only the last value.
                SPILL_FRAME();
                Frame& f = *fp;
                const auto& e = f.m->instVarGroupEntry(arg);
                if (f.sp < e.count)
                    throw NativeError("IVAR_GROUP_END stack underflow");
                if (f.ivGroupActive) {
                    f.ivGroupActive = false;
                    f.ivGroupPending = 0;
                    const std::size_t first = arg - e.position;
                    const proto::ProtoString* names[BytecodeModule::kMaxInstVarGroup];
                    const proto::ProtoObject* values[BytecodeModule::kMaxInstVarGroup];
                    for (uint16_t k = 0; k < e.count; ++k) {
                        // Interned names are perennial; the values stay
                        // rooted in their operand-stack slots until the
                        // stack is cut below.
                        names[k] = f.m->ivSymbol(
                            ctx, f.m->instVarGroupEntry(first + k).nameConst);
                        values[k] = opAt(f, e.count - 1 - k);
                    }
                    const proto::ProtoObject* self = getSelf(f);
                    if (!self || self == PROTO_NONE)
                        throw NativeError("STORE_INSTVAR self is null");
                    if (self->setAttributes(ctx, e.count, names, values) != self) {
                        // Nothing was written. The refusal signals in
                        // place; should it return, the frame is
                        // re-acquired before the run's values are cut.
                        const uint16_t count = e.count;
                        // The run is refused whole; the text names its
                        // first variable.
                        refuseImmutableStore(ctx, *f.m, f.m->instVarGroupEntry(first).nameConst, self);
                        cutInstVarGroupValues(frames_.back(), count);
                        DISPATCH_DIRECT();
                        break;
                    }
                } else {
                    // The per-write path: the store may signal in place
                    // (an immutable receiver), so the frame is re-acquired.
                    const uint16_t count = e.count;
                    storeInstVar(ctx, f, e.nameConst, peek(f));
                    cutInstVarGroupValues(frames_.back(), count);
                    DISPATCH_DIRECT();
                    break;
                }
                cutInstVarGroupValues(f, e.count);
                DISPATCH_DIRECT();
                break;
            }
            case Op::PUSH_OWN_INSTVAR: L_PUSH_OWN_INSTVAR: {
                SPILL_FRAME();
                Frame& f = *fp;
                auto* sym = f.m->ivSymbol(ctx, arg);
                const proto::ProtoObject* self = getSelf(f);
                const proto::ProtoObject* val = nullptr;
                if (self && self != PROTO_NONE)
                    val = self->getOwnAttributeDirect(ctx, sym);
                push(f, val ? val : PROTO_NONE);
                DISPATCH_DIRECT();
                break;
            }
            case Op::STORE_CLASSVAR: L_STORE_CLASSVAR: {
                SPILL_FRAME();
                Frame& f = *fp;
                if (f.sp == 0)
                    throw NativeError("STORE_CLASSVAR empty stack");
                const proto::ProtoObject* val = pop(f);
                auto* sym = f.m->ivSymbol(ctx, arg);
                const proto::ProtoObject* self = getSelf(f);
                if (!self || self == PROTO_NONE)
                    throw NativeError("STORE_CLASSVAR self is null");
                // The declaring class owns the variable (installed as an own
                // attribute when the class was declared).
                const proto::ProtoObject* owner = nullptr;
                for (const proto::ProtoObject* p = self; p && p != PROTO_NONE;
                     p = p->getFirstParent(ctx)) {
                    if (p->hasOwnAttribute(ctx, sym) == PROTO_TRUE) { owner = p; break; }
                    if (p == bs_.objectProto) break;
                }
                if (!owner) owner = self;   // defensive: a class var always has an owner
                const_cast<proto::ProtoObject*>(owner)->setAttribute(ctx, sym, val);
                DISPATCH_SCOPED();
                break;
            }
            case Op::MAKE_CAPTURED: L_MAKE_CAPTURED: {
                SPILL_FRAME();
                Frame& f = *fp;
                // Install a fresh captured dict in frame slot 0, where
                // getCaptured / PUSH_CAPTURED / STORE_CAPTURED read it.
                //   arg 0: a method's root dict (its prologue, when inner
                //          blocks capture anything).
                //   arg 1: a block activation that declares captured names:
                //          a child of the dict the block inherited through
                //          PUSH_BLOCK, so each activation has its own
                //          bindings and reaches enclosing ones through the
                //          parent chain.
                const proto::ProtoObject* parent = bs_.objectProto;
                if (arg == 1) {
                    const proto::ProtoObject* inherited = getCaptured(f);
                    if (inherited && inherited != PROTO_NONE) parent = inherited;
                }
                auto* dict = const_cast<proto::ProtoObject*>(parent)
                                 ->newChild(ctx, /*isMutable=*/true);
                TransientPin pinDict(ctx, dict);
                setCaptured(f, dict);
                DISPATCH_SCOPED();
                break;
            }
            case Op::SEAL_CAPTURED: L_SEAL_CAPTURED: {
                // Explicit state II (addendum §5.2, C1): the sealed
                // environment of a scope whose captured names are never
                // assigned once a block reads them. The first seal of an
                // activation builds it; every later one finds it made.
                {
                    const BytecodeModule::SealEntry& e = fp->m->sealEntry(arg);
                    checkLocal(*fp, static_cast<unsigned int>(e.sealedSlot));
                    const proto::ProtoObject* made = locals[e.sealedSlot];
                    if (made && made != PROTO_NONE) DISPATCH_FAST();
                }
                SPILL_FRAME();
                Frame& f = *fp;
                const BytecodeModule::SealEntry& e = f.m->sealEntry(arg);
                // The parent MAKE_CAPTURED would give: Object for a method,
                // the inherited environment for a block.
                const proto::ProtoObject* parent = bs_.objectProto;
                if (!e.rootParent) {
                    const proto::ProtoObject* inherited = getCaptured(f);
                    if (inherited && inherited != PROTO_NONE) parent = inherited;
                }
                // One immutable child (no mutable reference, no table entry)
                // and one version holding every name: setAttributes on an
                // immutable object answers the new object. The values are
                // frame values (rooted); a slot a de-optimised copy shares
                // holds a forward, so each is read through it. The names are
                // interned symbols (perennial).
                const proto::ProtoObject* bare = parent->newChild(ctx, /*isMutable=*/false);
                TransientPin pinBare(ctx, bare);
                const std::size_t n = e.names.size();
                constexpr std::size_t kInlineNames = 8;
                const proto::ProtoString* keysInline[kInlineNames];
                const proto::ProtoObject* valsInline[kInlineNames];
                std::vector<const proto::ProtoString*> keysHeap;
                std::vector<const proto::ProtoObject*> valsHeap;
                const proto::ProtoString** keys = keysInline;
                const proto::ProtoObject** vals = valsInline;
                if (n > kInlineNames) {
                    keysHeap.resize(n);
                    valsHeap.resize(n);
                    keys = keysHeap.data();
                    vals = valsHeap.data();
                }
                for (std::size_t i = 0; i < n; ++i) {
                    keys[i] = f.m->constSym(ctx, e.names[i].first);
                    const proto::ProtoObject* v = readForwardedLocal(ctx, f, e.names[i].second);
                    vals[i] = v ? v : PROTO_NONE;
                }
                const proto::ProtoObject* sealed =
                    n == 0 ? bare
                           : bare->setAttributes(ctx, static_cast<unsigned>(n), keys, vals);
                setLocal(f, static_cast<unsigned int>(e.sealedSlot), sealed);
                setCaptured(f, sealed);
                DISPATCH_SCOPED();
            }
            case Op::MAKE_ARRAY: L_MAKE_ARRAY: {
                SPILL_FRAME();
                Frame& f = *fp;
                // COL-a: collection-literal builder. `arg` element values are
                // on the operand stack, oldest-pushed deepest (so element 0 is
                // at depth arg-1). Collect them bottom-up into a ProtoList,
                // pop them, wrap the list as a fresh Array instance and push.
                if (f.sp < arg)
                    throw NativeError("MAKE_ARRAY with insufficient stack");
                const proto::ProtoList* data = ctx->newList();
                // `data` is a transient reachable from nowhere the GC traces;
                // it is rebuilt by appendLast each turn (structural-sharing
                // COW). The element values stay rooted via their frame slots
                // (pop only decrements sp; the slots remain GC-traced). A
                // single pin tracks the latest list value.
                TransientPin pinData(
                    ctx, reinterpret_cast<const proto::ProtoObject*>(data));
                for (unsigned int i = 0; i < arg; ++i) {
                    const proto::ProtoObject* v = opAt(f, arg - 1 - i);
                    data = data->appendLast(ctx, v ? v : PROTO_NONE);
                    pinData.reset(
                        reinterpret_cast<const proto::ProtoObject*>(data));
                }
                for (unsigned int i = 0; i < arg; ++i) pop(f);
                const proto::ProtoObject* arr =
                    makeArrayInstance(rt_, ctx, data);
                push(f, arr ? arr : PROTO_NONE);
                DISPATCH_SCOPED();
                break;
            }
            case Op::MAKE_LITERAL_ARRAY: L_MAKE_LITERAL_ARRAY: {
                SPILL_FRAME();
                Frame& f = *fp;
                // Explicit state II (addendum §5.3, C2): a literal `#(...)`.
                // The elements are gathered as MAKE_ARRAY gathers them
                // (gatherOperandList); the answer is the read-only Array
                // (one immutable object, no mutable), so a write into it
                // signals VC4.
                TransientPin pinData(ctx, nullptr);
                const proto::ProtoList* data = gatherOperandList(
                    ctx, f, arg, pinData, "MAKE_LITERAL_ARRAY with insufficient stack");
                const proto::ProtoObject* arr =
                    makeImmutableArrayInstance(rt_, ctx, data);
                push(f, arr ? arr : PROTO_NONE);
                DISPATCH_SCOPED();
                break;
            }
            case Op::MAKE_VALUE_SEQUENCE: L_MAKE_VALUE_SEQUENCE: {
                SPILL_FRAME();
                Frame& f = *fp;
                // Explicit state II (addendum §5.6, C5, D78): a value literal
                // `#{...}`. The elements are gathered as MAKE_ARRAY gathers
                // them (gatherOperandList); the answer is one ValueSequence
                // birth through makeValueSequence, never makeArrayInstance:
                // no mutable.
                TransientPin pinData(ctx, nullptr);
                const proto::ProtoList* data = gatherOperandList(
                    ctx, f, arg, pinData, "MAKE_VALUE_SEQUENCE with insufficient stack");
                const proto::ProtoObject* seq = makeValueSequence(rt_, ctx, data);
                push(f, seq ? seq : PROTO_NONE);
                DISPATCH_SCOPED();
                break;
            }
            case Op::PUSH_SELF: L_PUSH_SELF: {
                // CLO Part 1: the current frame's `self`, from the header
                // self-slot (baseSlot+1, just below the locals). pushFrame
                // primes that slot for method frames (= the receiver) and
                // block invocation primes it from the block's stamped
                // `__block_self__`, so it is correct for both. Reading local 0
                // would be wrong for a block whose local 0 is its first arg.
                static_assert(kHeaderSlots == 2);
                const proto::ProtoObject* self = locals[-1];
                FAST_PUSH(self ? self : PROTO_NONE);
                DISPATCH_FAST();
            }
            case Op::EXTEND: L_EXTEND: {
                // BL-2: wide-operand decode. An instruction is one or more
                // EXTEND prefix words followed by the real opcode word. Each
                // EXTEND carries the next-most-significant 8 bits of the
                // operand. `ip` moves past every consumed word, so it always
                // lands on an instruction boundary and a restored frame
                // resumes correctly.
                do {
                    if (ip + 1 >= code + fp->m->bytes().size()) {
                        SPILL_FRAME();
                        throw NativeError("ExecutionEngine: truncated EXTEND prefix");
                    }
                    op  = static_cast<Op>(ip[0]);
                    arg = (arg << 8) | ip[1];
                    ip += kInstrSize;
                } while (op == Op::EXTEND);
                DISPATCH_OP();
            }
            default:
#if PROTOST_THREADED_DISPATCH
            L_BAD_OP:
#endif
                SPILL_FRAME();
                throw NativeError(
                    "ExecutionEngine: unimplemented opcode at pc=" +
                    std::to_string(fp->pc - kInstrSize));
        }
    }
    // frames_ drained without hitting a RETURN at the top frame — this
    // can happen if a top-level module's bytes simply run out (the
    // implicit RETURN_TOP trailer is normally emitted by the compiler,
    // but be defensive).
    return PROTO_NONE;
    } catch (const NonLocalReturn& nlr) {
        // Track 1 slice 1: a non-local return is propagating up the C++
        // stack. It was thrown either by THIS engine's RETURN handler (home
        // not in our frames_) or by a nested engine reached via invokeBlock.
        // Either way, check whether the home method activation lives in this
        // engine's frame stack.
        std::size_t homeIdx = frames_.size();
        for (std::size_t i = frames_.size(); i-- > 0; ) {
            if (frames_[i].frameId == nlr.homeFrameId()) {
                homeIdx = i;
                break;
            }
        }
        if (homeIdx == frames_.size()) {
            // The home belongs to an outer engine — let the exception
            // propagate. invokeBlock's nested-engine call site does NOT
            // swallow it; it bubbles to the parent engine's runLoop, which
            // repeats this check.
            propagate = std::current_exception();
            break;
        }
        // Explicit state II (plan decision D-e, pre-flight ruling C7): a
        // home running a pre-birth initialize continues at its epilogue, as
        // in the RETURN handler: unwind to it, not including it.
        if (frames_[homeIdx].m->isPrebirth()) {
            while (frames_.size() > homeIdx + 1)
                popFrame();
            Frame& home = frames_.back();
            home.pc = home.m->prebirthEpilogue();
            home.sp = 0;
            continue;
        }
        // The home is ours: unwind every frame from the top down to and
        // including the home frame, then resume normally with the value
        // pushed onto the home frame's caller (or return it to the C++
        // caller if the home was the outermost frame here).
        const proto::ProtoObject* r = nlr.value();
        while (frames_.size() > homeIdx)
            popFrame();
        if (frames_.empty())
            return r ? r : PROTO_NONE;
        push(frames_.back(), r ? r : PROTO_NONE);
        // Fall through to the outer while(true) so the dispatch loop
        // resumes on the (now top) home-caller frame.
        continue;
    } catch (const FutureYield& y) {
        // F6 v3 C: cooperative yield. The wait primitive threw because we
        // are inside an actor handler AND the awaited future is still
        // pending. Snapshot the frame stack onto the actor and rethrow so
        // STRuntime::drainOne sees the yield and returns the worker to
        // the ready queue without resolving the message's future.
        //
        // The snapshot is taken BEFORE we clear frames_; restoreFrames
        // (used by the resume path) will rebuild the same shape later.
        const proto::ProtoObject* actor = rt_.currentActor();
        if (!actor) {
            // FutureYield outside an actor handler is a programming
            // error. Convert to a normal runtime_error rather than
            // letting an unmatched exception escape. Future>>wait only
            // throws when currentActor() != nullptr, so reaching here
            // would indicate a primitive misuse.
            throw NativeError("FutureYield outside of actor handler");
        }

        // Symbols resolved fresh from the live ctx (not cached in statics):
        // protoCore interns symbols per-ProtoSpace, so a static binds to the
        // first runtime's space and dangles for every later STRuntime. The
        // matching drainOne resume path resolves the same names the same
        // way; consistency across both sites is what makes the suspended-
        // frame handoff observable.
        const proto::ProtoString* suspKey =
            bs_.sym.suspendedFrame;
        const proto::ProtoString* waitingOnKey =
            bs_.sym.waitingOn;
        // F6 v3 E5: `suspKey` / `waitingOnKey` are freshly interned strings
        // held across snapshotFrames (which allocates a ProtoList plus one
        // mutable object and several lists per frame — heavy GC pressure) and
        // the setAttribute calls below. Pin both.
        TransientPin pinSuspKey(
            ctx, reinterpret_cast<const proto::ProtoObject*>(suspKey));
        TransientPin pinWaitKey(
            ctx, reinterpret_cast<const proto::ProtoObject*>(waitingOnKey));

        // F6 v6 (2026-05-23 night): coalesce snapshots across nested
        // engines. A primitive that calls invokeBlock (`ifTrue:`,
        // `whileTrue:`, `catch:`, `do:`, `select:` … — anything in
        // collection_prims / bool_prims / atom_prims that takes a block
        // argument) spins up a fresh recursive ExecutionEngine on the
        // C++ stack. A `Future>>wait` from inside that nested engine
        // yields normally — the INNER engine catches FutureYield here,
        // snapshots its frames, registers with the future, rethrows.
        // The throw propagates through invokeBlock + the primitive
        // back into SEND_* of the OUTER engine, which lands here
        // again. Pre-fix the outer catch unconditionally OVERWROTE the
        // actor's __suspended_frame__ — only the outermost engine's
        // frames survived restore, losing the inner block frame and
        // every state mutation it would have performed on resume.
        //
        // Fix: read whatever a deeper engine already stored and PREPEND
        // our frames so the combined list orders frames outermost-first
        // (i.e. `frames_` order after restoreFrames). Only the FIRST
        // (innermost) catch is the one that owns the future
        // registration: outer catches that follow it must not
        // re-append the actor to the future's waiter list (that would
        // wake the actor twice) and must not overwrite __waiting_on__.
        const proto::ProtoObject* existing =
            actor->getAttribute(ctx, suspKey);
        const bool firstCatch = (!existing || existing == PROTO_NONE);

        const proto::ProtoObject* mySnap = snapshotFrames(ctx);
        // `mySnap` is held across appendLast iterations (which allocate
        // sparse-list nodes) and across the final setAttribute on the
        // actor — pin it.
        TransientPin pinMySnap(ctx, mySnap);
        SCHED_DIAG("engine YIELD actor=" << actor
                   << " future=" << y.future()
                   << " frames=" << frames_.size()
                   << " firstCatch=" << firstCatch);

        const proto::ProtoObject* combined;
        if (firstCatch) {
            combined = mySnap;
        } else {
            // mySnap holds OUTER frames (this catch's engine);
            // `existing` already holds the INNER engines' frames. We
            // want frames_ on restore to read outermost-first, last
            // entry = innermost — so concatenate ours first, then the
            // existing list.
            const proto::ProtoList* myList = mySnap->asList(ctx);
            const proto::ProtoList* exList = existing->asList(ctx);
            const proto::ProtoList* result = ctx->newList();
            TransientPin pinResult(
                ctx, reinterpret_cast<const proto::ProtoObject*>(result));
            if (myList) {
                const proto::proto_ulong mn = myList->getSize(ctx);
                for (proto::proto_ulong i = 0; i < mn; ++i) {
                    result = result->appendLast(
                        ctx, myList->getAt(ctx, listIndex(i)));
                    pinResult.reset(
                        reinterpret_cast<const proto::ProtoObject*>(result));
                }
            }
            if (exList) {
                const proto::proto_ulong en = exList->getSize(ctx);
                for (proto::proto_ulong i = 0; i < en; ++i) {
                    result = result->appendLast(
                        ctx, exList->getAt(ctx, listIndex(i)));
                    pinResult.reset(
                        reinterpret_cast<const proto::ProtoObject*>(result));
                }
            }
            combined = result->asObject(ctx);
        }
        TransientPin pinCombined(ctx, combined);

        const_cast<proto::ProtoObject*>(actor)->setAttribute(
            ctx, suspKey, combined);

        if (firstCatch && y.future()) {
            const_cast<proto::ProtoObject*>(actor)->setAttribute(
                ctx, waitingOnKey, y.future());

            // CAS-append the actor to the future's __waiters__ list. The
            // helper returns false if the future had ALREADY settled — its
            // settle drained __waiters__ before our append landed — in which
            // case we must schedule the actor ourselves so the resume path
            // runs and consumes the settled value.
            //
            // The helper lives in future_prims.cpp (declared at the top of
            // this file); the linker connects them.
            bool parked = appendFutureWaiter(rt_, ctx, y.future(), actor);
            if (!parked) {
                // The future settled before our append landed; the settle's
                // waiter drain did not see this actor. Schedule it explicitly
                // so the resume path
                // observes the settled state.
                rt_.schedule(ctx, actor);
            }
        }

        // Drop frames_ now that the snapshot owns the state; the engine
        // is single-shot and will not be reused. Rethrow so drainOne's
        // catch path runs.
        frames_.clear();
        propagate = std::current_exception();
        break;
    } catch (DebuggerHalt& h) {
        // F6 v3 A: enter the debugger session on the CURRENT top frame.
        // The legacy engine captured pc/stack/locals from local C++ vars;
        // we now read them from frames_.back() which holds equivalent
        // state. If frames_ is empty (shouldn't happen — the halt was
        // thrown from inside a primitive called by some active frame),
        // fall back to a synthetic empty frame to keep the debugger
        // contract.
        DebugFrame dframe;
        if (!frames_.empty()) {
            dframe = makeDebugStack();
        }
        dbg_.enterSession(rt_, ctx_, std::move(dframe), h.reason());
        // After the session resumes (user typed c/s/n/f), fall back through
        // the outer while(true) and continue executing from the current pc.
        // The halt primitive pushes PROTO_NONE as its return value into the
        // caller's stack via the SEND_UNARY handler, but throwing aborted
        // that. Push PROTO_NONE now so the operand stack matches what the
        // compiler expects after a unary send.
        if (!frames_.empty()) {
            push(frames_.back(), PROTO_NONE);
        }
        continue;
    }
    } // outer while(true)
    std::rethrow_exception(propagate);
}

// ---------------------------------------------------------------------------
// F6 v3 B: snapshot/restore round-trip for cooperative yield.
//
// Encoding (one ProtoObject per frame, packaged into a ProtoList):
//   pc            -> ProtoInteger (long long via ctx->fromLong)
//   op_stack      -> ProtoList of operand-stack contents (oldest at index 0)
//   locals        -> ProtoList of local-slot contents; nullptr slots become
//                    PROTO_NONE so the list size equals locals.size()
//   self_obj      -> the frame's self, or PROTO_NONE
//   captured_dict -> the frame's captured-vars environment, or PROTO_NONE
//   m_ptr         -> ExternalPointer wrapping the const BytecodeModule*,
//                    finalizer = nullptr (modules are owned elsewhere)
//
// Keys are interned symbols cached in function-local statics so the symbol
// table is hit at most once per process per key.
// ---------------------------------------------------------------------------

const proto::ProtoObject*
ExecutionEngine::snapshotFrames(proto::ProtoContext* ctx) const {
    // Resolve fresh from the live ctx — symbols are interned per-ProtoSpace,
    // so a function-local static would dangle once the runtime that first
    // ran snapshotFrames is destroyed. restoreFrames resolves the identical
    // names; the two must agree within a runtime for the round trip to work.
    const proto::ProtoString* pcKey       = proto::ProtoString::createSymbol(ctx, "pc");
    const proto::ProtoString* opStackKey  = proto::ProtoString::createSymbol(ctx, "op_stack");
    const proto::ProtoString* localsKey   = proto::ProtoString::createSymbol(ctx, "locals");
    const proto::ProtoString* selfKey     = proto::ProtoString::createSymbol(ctx, "self_obj");
    const proto::ProtoString* capturedKey = proto::ProtoString::createSymbol(ctx, "captured_dict");
    const proto::ProtoString* mPtrKey     = proto::ProtoString::createSymbol(ctx, "m_ptr");
    // Track 1 slice 1: frame identity. Global ids stay valid across a
    // yield/resume with no renumbering, so a non-local return that survives a
    // cooperative yield still finds its home after restore.
    const proto::ProtoString* frameIdKey  = proto::ProtoString::createSymbol(ctx, "frame_id");
    const proto::ProtoString* homeIdKey   = proto::ProtoString::createSymbol(ctx, "home_frame_id");
    // F6 v3 E5: the attribute keys are freshly interned ProtoStrings held
    // in C++ locals for the entire frame-encoding loop, which allocates one
    // mutable object plus three lists plus an ExternalPointer PER FRAME — a
    // deep cooperative chain snapshots dozens of frames, so a GC cycle mid-
    // loop is near-certain under aggressive GC. Pin every key for the loop.
    TransientPin pinPcKey(ctx, reinterpret_cast<const proto::ProtoObject*>(pcKey));
    TransientPin pinOpKey(ctx, reinterpret_cast<const proto::ProtoObject*>(opStackKey));
    TransientPin pinLocKey(ctx, reinterpret_cast<const proto::ProtoObject*>(localsKey));
    TransientPin pinSelfKey(ctx, reinterpret_cast<const proto::ProtoObject*>(selfKey));
    TransientPin pinCapKey(ctx, reinterpret_cast<const proto::ProtoObject*>(capturedKey));
    TransientPin pinMKey(ctx, reinterpret_cast<const proto::ProtoObject*>(mPtrKey));
    TransientPin pinFidKey(ctx, reinterpret_cast<const proto::ProtoObject*>(frameIdKey));
    TransientPin pinHidKey(ctx, reinterpret_cast<const proto::ProtoObject*>(homeIdKey));

    // `result` accumulates one frameObj per frame via appendLast (COW); a
    // single pin tracks the latest list value.
    const proto::ProtoList* result = ctx->newList();
    TransientPin pinResult(
        ctx, reinterpret_cast<const proto::ProtoObject*>(result));
    for (const Frame& fr : frames_) {
        // Each frame becomes a fresh mutable child of objectProto. This
        // mirrors how Object>>asActor builds the actor wrapper and how the
        // SEND fast-path builds message envelopes — see the
        // `bootstrap.objectProto->newChild(ctx, /*isMutable=*/true)` pattern
        // elsewhere in this file.
        auto* frameObj = const_cast<proto::ProtoObject*>(bs_.objectProto)
            ->newChild(ctx, /*isMutable=*/true);
        // F6 v3 E5: `frameObj` is held across every setAttribute, the two
        // inner appendLast loops, fromLong / fromExternalPointer, and the
        // final result->appendLast. Pin it for the iteration.
        TransientPin pinFrameObj(ctx, frameObj);

        // pc
        frameObj->setAttribute(
            ctx, pcKey,
            ctx->fromLong(static_cast<long long>(fr.pc)));

        // op_stack as ProtoList (preserve order: index 0 = bottom of stack).
        // F6 v3 E3: the live operand stack is the [0, sp) slice of the
        // frame's operand-stack slot region inside automaticLocals.
        // F6 v3 E5: `opList` is rebuilt by appendLast each turn; a single pin
        // tracks the latest value across the inner loop's allocations.
        const proto::ProtoList* opList = ctx->newList();
        TransientPin pinOpList(
            ctx, reinterpret_cast<const proto::ProtoObject*>(opList));
        for (unsigned int j = 0; j < fr.sp; ++j) {
            const proto::ProtoObject* v =
                ctx->getAutomaticLocal(opStackBase(fr) + j);
            opList = opList->appendLast(ctx, v ? v : PROTO_NONE);
            pinOpList.reset(
                reinterpret_cast<const proto::ProtoObject*>(opList));
        }
        frameObj->setAttribute(ctx, opStackKey, opList->asObject(ctx));

        // locals as ProtoList (size == localCount). F6 v3 E3: read every
        // local slot out of the frame's region.
        // F6 v3 E5: same per-turn rebuild as opList — single pin via reset.
        const proto::ProtoList* locList = ctx->newList();
        TransientPin pinLocList(
            ctx, reinterpret_cast<const proto::ProtoObject*>(locList));
        for (unsigned int j = 0; j < fr.localCount; ++j) {
            const proto::ProtoObject* v = getLocal(fr, j);
            locList = locList->appendLast(ctx, v ? v : PROTO_NONE);
            pinLocList.reset(
                reinterpret_cast<const proto::ProtoObject*>(locList));
        }
        frameObj->setAttribute(ctx, localsKey, locList->asObject(ctx));

        // self_obj — read from the frame's header slot.
        const proto::ProtoObject* selfV = getSelf(fr);
        frameObj->setAttribute(
            ctx, selfKey,
            selfV ? selfV : PROTO_NONE);

        // captured_dict — read from the frame's header slot.
        const proto::ProtoObject* capV = getCaptured(fr);
        frameObj->setAttribute(
            ctx, capturedKey,
            capV ? capV : PROTO_NONE);

        // m_ptr — borrow the BytecodeModule pointer; no finalizer because the
        // module is owned by STRuntime::loadedModules or by the original
        // top-level caller. const_cast is safe here: the snapshot only reads
        // the module through the const protoST::BytecodeModule* recovered on
        // restoreFrames.
        frameObj->setAttribute(
            ctx, mPtrKey,
            ctx->fromExternalPointer(
                const_cast<protoST::BytecodeModule*>(fr.m),
                /*finalizer=*/nullptr));

        // Track 1 slice 1: frame identity. Stored as SmallIntegers; the
        // global ids are NOT renumbered on restore so a suspended home frame
        // resolves the same way after resume.
        frameObj->setAttribute(
            ctx, frameIdKey,
            ctx->fromLong(static_cast<long long>(fr.frameId)));
        frameObj->setAttribute(
            ctx, homeIdKey,
            ctx->fromLong(static_cast<long long>(fr.homeFrameId)));

        result = result->appendLast(ctx, frameObj);
        pinResult.reset(
            reinterpret_cast<const proto::ProtoObject*>(result));
    }
    return result->asObject(ctx);
}

void
ExecutionEngine::restoreFrames(proto::ProtoContext* ctx,
                               const proto::ProtoObject* snapshot) {
    // F6 v3 E3: restoreFrames is the engine's entry point on the resume path
    // (drainOne calls it before resumeWith + continueRun). Establish the same
    // engine-context state runWithArgs would: bind ctx_, ensure the GC-traced
    // slot array has its initial size, and anchor this engine's frame regions
    // at the current thread-local cursor so a nested engine cannot overlap
    // them. (TransientPin also sizes the context for its scratch region, and
    // each frame region below grows the array as needed.)
    ctx_ = ctx;
    ensureEngineSlots(ctx_, kInitialEngineSlots);

    // Resolve fresh from the live ctx — see snapshotFrames for the
    // per-space interning rationale.
    const proto::ProtoString* pcKey       = proto::ProtoString::createSymbol(ctx, "pc");
    const proto::ProtoString* opStackKey  = proto::ProtoString::createSymbol(ctx, "op_stack");
    const proto::ProtoString* localsKey   = proto::ProtoString::createSymbol(ctx, "locals");
    const proto::ProtoString* selfKey     = proto::ProtoString::createSymbol(ctx, "self_obj");
    const proto::ProtoString* capturedKey = proto::ProtoString::createSymbol(ctx, "captured_dict");
    const proto::ProtoString* mPtrKey     = proto::ProtoString::createSymbol(ctx, "m_ptr");
    // Track 1 slice 1: frame identity (see snapshotFrames).
    const proto::ProtoString* frameIdKey  = proto::ProtoString::createSymbol(ctx, "frame_id");
    const proto::ProtoString* homeIdKey   = proto::ProtoString::createSymbol(ctx, "home_frame_id");
    // F6 v3 E5: the keys are held across the per-frame getAttribute loop
    // (each turn interns nothing, but a getAttribute walk that crosses a
    // safepoint plus the array writes below can sit either side of a GC
    // cycle). Pin them — the context was sized above so the scratch region
    // exists.
    TransientPin pinPcKey(ctx, reinterpret_cast<const proto::ProtoObject*>(pcKey));
    TransientPin pinOpKey(ctx, reinterpret_cast<const proto::ProtoObject*>(opStackKey));
    TransientPin pinLocKey(ctx, reinterpret_cast<const proto::ProtoObject*>(localsKey));
    TransientPin pinSelfKey(ctx, reinterpret_cast<const proto::ProtoObject*>(selfKey));
    TransientPin pinCapKey(ctx, reinterpret_cast<const proto::ProtoObject*>(capturedKey));
    TransientPin pinMKey(ctx, reinterpret_cast<const proto::ProtoObject*>(mPtrKey));
    TransientPin pinFidKey(ctx, reinterpret_cast<const proto::ProtoObject*>(frameIdKey));
    TransientPin pinHidKey(ctx, reinterpret_cast<const proto::ProtoObject*>(homeIdKey));

    if (!snapshot)
        throw NativeError("restoreFrames: snapshot is null");
    auto* asList = snapshot->asList(ctx);
    if (!asList)
        throw NativeError("restoreFrames: snapshot is not a list");

    frames_.clear();
    slotBase_ = g_slotCursor;

    const proto::proto_ulong n = asList->getSize(ctx);
    frames_.reserve(std::max<std::size_t>(64, static_cast<std::size_t>(n)));

    for (proto::proto_ulong i = 0; i < n; ++i) {
        const proto::ProtoObject* frameObj =
            asList->getAt(ctx, listIndex(i));
        if (!frameObj)
            throw NativeError("restoreFrames: null frame entry");

        // pc
        auto* pcVal = frameObj->getAttribute(ctx, pcKey);
        if (!pcVal || pcVal == PROTO_NONE)
            throw NativeError("restoreFrames: missing pc");
        const std::size_t pc =
            static_cast<std::size_t>(pcVal->asLong(ctx));

        // op_stack
        auto* opStackVal = frameObj->getAttribute(ctx, opStackKey);
        auto* opList = opStackVal ? opStackVal->asList(ctx) : nullptr;
        if (!opList)
            throw NativeError("restoreFrames: missing op_stack");
        const proto::proto_ulong opN = opList->getSize(ctx);

        // locals
        auto* locVal = frameObj->getAttribute(ctx, localsKey);
        auto* locList = locVal ? locVal->asList(ctx) : nullptr;
        if (!locList)
            throw NativeError("restoreFrames: missing locals");
        const proto::proto_ulong locN = locList->getSize(ctx);

        // m_ptr
        auto* mPtrVal = frameObj->getAttribute(ctx, mPtrKey);
        if (!mPtrVal || mPtrVal == PROTO_NONE)
            throw NativeError("restoreFrames: missing m_ptr");
        auto* ep = mPtrVal->asExternalPointer(ctx);
        if (!ep)
            throw NativeError("restoreFrames: m_ptr is not an ExternalPointer");
        const BytecodeModule* m =
            static_cast<const BytecodeModule*>(ep->getPointer(ctx));
        if (!m)
            throw NativeError("restoreFrames: m_ptr decoded to nullptr");

        // self_obj / captured_dict — PROTO_NONE sentinel kept as-is in slots.
        auto* selfVal = frameObj->getAttribute(ctx, selfKey);
        auto* capVal  = frameObj->getAttribute(ctx, capturedKey);

        // Track 1 slice 1: frame identity. Older snapshots (none exist on
        // disk, but be defensive) without these keys fall back to 0 — the
        // frame then becomes its own home, i.e. plain local returns.
        proto::proto_ulong frameId = 0;
        proto::proto_ulong homeId  = 0;
        auto* frameIdVal = frameObj->getAttribute(ctx, frameIdKey);
        if (frameIdVal && frameIdVal != PROTO_NONE)
            frameId = static_cast<proto::proto_ulong>(frameIdVal->asLong(ctx));
        auto* homeIdVal = frameObj->getAttribute(ctx, homeIdKey);
        if (homeIdVal && homeIdVal != PROTO_NONE)
            homeId = static_cast<proto::proto_ulong>(homeIdVal->asLong(ctx));

        // F6 v3 E3: allocate this frame's slot region. localCount must be at
        // least the snapshot's locals count AND the module's own ceiling, so
        // a resumed frame can store every local the body touches. maxStack
        // must hold the snapshotted operand stack.
        Frame fr;
        fr.m          = m;
        fr.pc         = pc;
        fr.localCount = std::max<unsigned int>(
            computeLocalCount(*m, 0),
            static_cast<unsigned int>(locN));
        fr.maxStack   = std::max<unsigned int>(
            computeMaxStack(*m), static_cast<unsigned int>(opN));
        fr.sp         = static_cast<unsigned int>(opN);
        fr.baseSlot   = g_slotCursor;
        // Track 1 slice 1: restore the global ids verbatim — no renumbering,
        // so a non-local return that survives the yield finds its home.
        fr.frameId    = frameId;
        fr.homeFrameId = (homeId == 0) ? frameId : homeId;

        const unsigned int regionSize = frameRegionSize(fr);
        const unsigned int regionEnd  = fr.baseSlot + regionSize;
        if (regionEnd > kFrameRegionLimit)
            throw NativeError("engine slot region exhausted");
        ensureEngineSlots(ctx_, regionEnd);

        // Initialise the region, then write self/captured/locals/opStack.
        for (unsigned int s = fr.baseSlot; s < regionEnd; ++s)
            ctx_->setAutomaticLocal(s, PROTO_NONE);
        ctx_->setAutomaticLocal(fr.baseSlot + 0,
                                capVal ? capVal : PROTO_NONE);
        ctx_->setAutomaticLocal(fr.baseSlot + 1,
                                selfVal ? selfVal : PROTO_NONE);
        for (proto::proto_ulong j = 0; j < locN; ++j) {
            const proto::ProtoObject* v = locList->getAt(ctx, listIndex(j));
            ctx_->setAutomaticLocal(localsBase(fr) + static_cast<unsigned int>(j),
                                    v ? v : PROTO_NONE);
        }
        for (proto::proto_ulong j = 0; j < opN; ++j) {
            const proto::ProtoObject* v = opList->getAt(ctx, listIndex(j));
            ctx_->setAutomaticLocal(opStackBase(fr) + static_cast<unsigned int>(j),
                                    v ? v : PROTO_NONE);
        }

        // A slot that holds a forward (DEOPT_ENTER) keeps it: the variable
        // is still shared with the closure, through the same dictionary.
        for (proto::proto_ulong j = 0; j < locN && !fr.deoptForwarded; ++j)
            if (deoptForwardOf(ctx, getLocal(fr, static_cast<unsigned int>(j))))
                fr.deoptForwarded = true;

        g_slotCursor += regionSize;
        frames_.push_back(fr);
    }
}

// ---------------------------------------------------------------------------
// F6 v3 C+D: resume entry points.
//
// resumeWith is called after restoreFrames has populated frames_ from a
// snapshot. It primes the topmost frame's operand stack with the result the
// yielded `Future>>wait` would have returned synchronously:
//
//   * resolved → push `value` (or PROTO_NONE if null) onto opStack.
//   * rejected → throw std::runtime_error so the engine's normal
//     in-flight exception path takes over from continueRun. The error
//     surfaces in drainOne's std::exception catch, which rejects the
//     message-level future with the same string a synchronous
//     `wait` on a rejected future would have produced.
//
// continueRun then re-enters runLoop. The dispatch loop reads frames_.back()
// and resumes at the pc the snapshot was taken on — which the engine
// already advanced past the SEND of `wait` (pc is incremented BEFORE the
// switch). So the next bytecode executed is whatever was emitted AFTER
// the `wait` call site, with the resumed value sitting on top of the
// operand stack exactly as the SEND handler would have left it.
// ---------------------------------------------------------------------------

void
ExecutionEngine::resumeWith(proto::ProtoContext* ctx,
                            const proto::ProtoObject* value,
                            const proto::ProtoObject* error) {
    if (error) {
        // The same raise as a synchronous Future>>wait on a rejected future:
        // an exception instance is re-signalled, anything else becomes an
        // Error carrying its text.
        const proto::ProtoObject* v = raiseRejection(rt_, ctx, error);
        if (frames_.empty()) return;
        push(frames_.back(), v ? v : PROTO_NONE);
        return;
    }
    if (frames_.empty()) {
        // No frames to resume — restoreFrames must have been called with an
        // empty snapshot. There's nothing to push the value onto; treat as
        // a no-op so continueRun returns PROTO_NONE.
        return;
    }
    // F6 v3 E3: push onto the top frame's GC-traced operand-stack region.
    push(frames_.back(), value ? value : PROTO_NONE);
}

const proto::ProtoObject*
ExecutionEngine::continueRun(proto::ProtoContext* ctx) {
    // Same dispatch loop as runWithArgs; frames_ has been primed by
    // restoreFrames + resumeWith.
    return runLoop(ctx);
}

} // namespace protoST
