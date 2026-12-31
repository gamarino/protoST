#pragma once
#include "runtime/Opcodes.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include "protoCore.h"  // proto::proto_ulong

namespace proto {
    class ProtoContext;
    class ProtoObject;
}

namespace protoST {

class STRuntime;
class BytecodeModule;
class TransientPin;
class EntryContext;
class DebuggerRuntime;
struct Bootstrap;
struct DebugFrame;

// The built-in primitive behind the BIN_INT_* operator `op` (int_prims.cpp),
// or nullptr: what Number answers for its selector until a program redefines it.
proto::ProtoMethod numberOperatorPrimitive(Op op);

// The primitive bound to `basicNew` (object_prims.cpp).
proto::ProtoMethod basicNewPrimitive();

// F6 v3 A: ExecutionEngine is now non-recursive. Each user-method SEND no
// longer creates a sub-engine on the C++ stack — instead a Frame is pushed
// onto the engine's `frames_` vector and the single dispatch loop
// (runLoop) picks it up on the next iteration. This is the foundation for
// the cooperative yield work in F6 v3 C+: a future-yield can later snapshot
// `frames_` and resume it, which is impossible with the previous recursive
// design where every active Smalltalk method occupies an unreachable C++
// stack frame.
//
// Out of scope for F6 v3 A: block invocations from primitive code
// (bool>>ifTrue:, future>>thenDo:, block>>whileTrue:, the value/value:/...
// family). Those primitives still call invokeBlock() which creates a fresh
// ExecutionEngine on the C++ stack. Bounded by primitive nesting depth and
// unrelated to the unbounded user-method recursion this task targets.
class ExecutionEngine {
public:
    // The methods active on this thread, innermost first, as
    // "  at Class>>selector (file:line)" lines (at most maxFrames).
    static std::string describeActiveStack(std::size_t maxFrames);

    // The debugger's view of the calling thread: every frame of every live
    // engine of runtime `rt` on this thread, oldest first, as one DebugFrame
    // whose callStack holds them all and whose own fields mirror the innermost
    // frame. `innermostAtInstruction` is true for a stop before an instruction
    // (breakpoint, step): the innermost frame's line is the line of its pc.
    // Every other frame -- and the innermost one for a stop inside a send (an
    // exception, a halt) -- is past the send in progress, whose line it shows.
    static DebugFrame snapshotThreadStack(const STRuntime& rt, bool innermostAtInstruction);
    // The number of frames of `rt`'s engines on this thread: the call depth the
    // debugger's step over / step out compare.
    static int threadFrameDepth(const STRuntime& rt);

    explicit ExecutionEngine(STRuntime& rt);
    ~ExecutionEngine();

    ExecutionEngine(const ExecutionEngine&) = delete;
    ExecutionEngine& operator=(const ExecutionEngine&) = delete;

    // D8 (MNT-b2): true when SOME currently-live engine on THIS thread holds a
    // frame whose `frameId` equals `frameId` — i.e. the activation is still on
    // the (possibly multi-engine) call chain. Engines nest strictly LIFO on the
    // C++ stack and register themselves for their whole lifetime, so a query
    // that finds no match means the home method has genuinely already returned
    // (a "dead home"). The block-frame `Op::RETURN` path uses this to decide
    // between a legitimate non-local return and a catchable `BlockCannotReturn`.
    static bool homeFrameAlive(proto::proto_ulong frameId);

    // Number of engines currently live on the calling thread. 1 means the
    // caller runs directly under a top-level engine with no primitive-created
    // nested engine (and therefore no C++ primitive frame holding cells in
    // locals) between them; callers use it to decide whether submitting the
    // thread's young generation is safe.
    static std::size_t liveEnginesOnThisThread();

    // S23: true when one more nested engine can start on the calling thread,
    // i.e. the engine nesting limit (kMaxNestedEngines) is not yet reached.
    // `signal` asks before it runs a handler block, which needs an engine of
    // its own; when the answer is no, it raises kNestingLimitMessage instead
    // (see NestingLimitUnwind.h).
    static bool canStartNestedEngine();

    // The messageText of the Error raised at the engine nesting limit.
    static const char* const kNestingLimitMessage;

    // Runs `m` in `ctx`; returns the value at RETURN_TOP (or method RETURN).
    const proto::ProtoObject* run(proto::ProtoContext* ctx,
                                  const BytecodeModule& m,
                                  const proto::ProtoObject* self = nullptr);

    // Runs `m` with `argc` arguments pre-loaded into locals 0..argc-1.
    // Used by BlockClosure>>value etc. (Task 44).
    //
    // `capturedDict` (F3) — optional mutable ProtoObject acting as the closure
    // environment for captured (free) variables in `m`. PUSH_CAPTURED reads
    // attributes from it, STORE_CAPTURED writes them. Pass nullptr if `m`
    // does not use any captured names.
    //
    // Track 1 slice 1: `homeFrameId` selects the initial frame's home method
    // activation. 0 (the default) means the initial frame is its own home —
    // used for top-level modules and user-method dispatch. A non-zero value
    // is passed by invokeBlock when this engine runs a BLOCK whose home lives
    // in an outer engine: an `^expr` inside such a block then throws a
    // NonLocalReturn carrying that id, which the outer engine catches.
    const proto::ProtoObject* runWithArgs(proto::ProtoContext* ctx,
                                          const BytecodeModule& m,
                                          const proto::ProtoObject* self,
                                          const proto::ProtoObject* const* args,
                                          int argc,
                                          const proto::ProtoObject* capturedDict = nullptr,
                                          proto::proto_ulong homeFrameId = 0);

    // F6 v3 B: snapshot/restore round-trip for the engine's frame stack.
    //
    // snapshotFrames serialises the entire `frames_` vector (oldest first,
    // most recent last) into a single ProtoObject (a ProtoList of per-frame
    // mutable objects). The encoding captures pc, operand stack, locals,
    // selfObj, capturedDict and an opaque pointer to the frame's
    // BytecodeModule. Modules are NOT cloned — the BytecodeModule* is wrapped
    // as a finalizer-free ExternalPointer because module lifetime is owned
    // by STRuntime's loadedModules vector (or the top-level caller's stack
    // BytecodeModule); the snapshot only borrows the pointer.
    //
    // restoreFrames is the inverse: it clears frames_ and rebuilds it from
    // the snapshot. After restoreFrames returns, the engine is ready to
    // continue execution from where the snapshot was taken — runLoop() will
    // pick up frames_.back() and dispatch the instruction at its pc.
    //
    // These methods are the plumbing for cooperative yield/resume in F6 v3
    // C+: a Future>>wait that cannot resolve synchronously will snapshot
    // the engine, hand the snapshot to the Future as a continuation, and
    // unwind; the worker thread that eventually resolves the Future will
    // restore the snapshot into a fresh engine and resume execution.
    //
    // No behaviour change for normal execution — these methods are not
    // wired into any opcode in F6 v3 B; they exist only to be exercised by
    // the F6 v3 C+ yield path and by the round-trip test in this task.
    const proto::ProtoObject* snapshotFrames(proto::ProtoContext* ctx) const;
    void restoreFrames(proto::ProtoContext* ctx, const proto::ProtoObject* snapshot);

    // F6 v3 C+D: resume helpers used by STRuntime::drainOne on the
    // cooperative-resume path.
    //
    // resumeWith injects the result of the Future>>wait that originally
    // yielded into the resumed engine. When the awaited future resolved
    // (`error` is nullptr), it pushes `value` onto the top frame's
    // operand stack — exactly the slot the original `wait` would have
    // produced on return. When the awaited future rejected (`error` is
    // non-null), it instead throws std::runtime_error carrying the error
    // message; the engine's normal SEND-time exception path will
    // propagate that out through continueRun, where drainOne can reject
    // the message's own future.
    //
    // continueRun re-enters the same dispatch loop runWithArgs uses,
    // operating on the frames_ already restored by restoreFrames +
    // primed by resumeWith. It returns whatever the resumed frame stack
    // ultimately produces at RETURN_TOP.
    void resumeWith(proto::ProtoContext* ctx,
                    const proto::ProtoObject* value,
                    const proto::ProtoObject* error);
    const proto::ProtoObject* continueRun(proto::ProtoContext* ctx);

private:
    friend class EntryContext;   // K18: reads rt_ and ctx_ of live engines
    // F6 v3 E3: GC-correctness fix. The frame stack no longer holds any
    // ProtoObject* in plain C++ std::vectors — protoCore's tracing GC cannot
    // see the C++ heap. Instead, EVERY ProtoObject* a frame needs (locals,
    // operand stack, self, captured dict) lives in a slot of the ONE engine
    // context's `automaticLocals` array, which the GC already traces.
    //
    // `automaticLocals` is treated as concatenated per-frame regions:
    //
    //   [frame0 region][frame1 region][frame2 region] ...
    //
    // Each frame's region is laid out as:
    //
    //   [ capturedDict ][ self ][ localCount locals ][ maxStack opStack ]
    //   ^baseSlot       ^+1     ^+kHeaderSlots        ^+kHeaderSlots+localCount
    //
    // Frame carries only plain integers/pointers — fine as C++ fields, the GC
    // never needs to see them.
    struct Frame {
        const BytecodeModule* m          = nullptr;
        std::size_t           pc         = 0;
        unsigned int          baseSlot   = 0;   // region start in automaticLocals
        unsigned int          localCount = 0;   // local-slot count for this frame
        unsigned int          maxStack   = 0;   // operand-stack capacity
        unsigned int          sp         = 0;   // current operand-stack depth
        // Track 1 slice 1: non-local return identity.
        //   frameId      — process-globally unique id for this activation,
        //                  assigned by nextFrameId() at pushFrame time.
        //   homeFrameId  — id of the home method activation. For a method or
        //                  top-level frame homeFrameId == frameId (it is its
        //                  own home). For a block frame it is the home id
        //                  carried by the block object's __home_frame__ —
        //                  the method in which the block was textually
        //                  created. `Op::RETURN` in a block frame returns
        //                  from the frame whose frameId == homeFrameId.
        proto::proto_ulong         frameId      = 0;
        proto::proto_ulong         homeFrameId  = 0;
        // Instance-variable write group in progress (Op::IVAR_GROUP). While
        // `ivGroupActive`, the writes of the run's first `ivGroupPending`
        // positions are held as the operand-stack values from
        // `ivGroupBase` up, not yet written; `ivGroupFirst` is the run's
        // first group entry. Cleared once the run is published, or written
        // out one by one before a send (flushInstVarGroup).
        bool                       ivGroupActive  = false;
        // Some local slot of this frame holds a forward (DEOPT_ENTER): its
        // variable is shared with a de-optimised closure and lives in a
        // scope dictionary. PUSH_SHARED_LOCAL and STORE_SHARED_LOCAL test it
        // before reading or writing their slot directly.
        bool                       deoptForwarded : 1 = false;
        // The captured slot still holds the closure this frame runs, not its
        // captured dictionary: few bodies read captured variables, so the
        // closure's `__captured__` is looked up by the first getCaptured.
        // (It is a cache fill, hence mutable; both bits share a byte so that
        // a Frame stays 64 bytes.)
        mutable bool               capturedPending : 1 = false;
        uint16_t                   ivGroupPending = 0;
        unsigned int               ivGroupBase    = 0;
        std::size_t                ivGroupFirst   = 0;
    };

    // Header slots reserved at the start of every frame region.
    //   slot 0 = capturedDict, slot 1 = self
    static constexpr unsigned int kHeaderSlots = 2;

    STRuntime&            rt_;
    // The runtime's bootstrap and debugger, read once per engine. Their
    // accessors live in another translation unit, so calling them on every
    // instruction (the debugger check) and several times per send (the
    // bootstrap symbols) cost an out-of-line call each time.
    const Bootstrap&      bs_;
    DebuggerRuntime&      dbg_;
    std::vector<Frame>    frames_;
    proto::ProtoContext*  ctx_ = nullptr;   // the engine context (GC-traced)

    // Per-thread pool of frame-stack buffers. A fresh ExecutionEngine is
    // built on every message turn (and every nested invocation); without a
    // pool, runWithArgs's frames_.reserve() malloc'd ~4 KB per turn — the
    // profile's #1 mutator-thread hotspot. The constructor borrows a buffer
    // (keeping its capacity from a previous engine) and the destructor
    // returns it. After warm-up the pool holds one buffer per nesting level
    // and the message path never mallocs here. thread_local: engines run on
    // one thread (mirrors g_liveEngines / g_slotCursor).
    static thread_local std::vector<std::vector<Frame>> framePool_;

    // [receiver, arg1 .. argn] of a send with more than 8 arguments (the
    // SEND_* handler keeps up to 8 in an array on the C++ stack). One buffer
    // per engine is enough: a send is done with it once the callee's frame
    // holds the arguments or the primitive it called has returned, and any
    // send made meanwhile by a primitive runs in a nested engine of its own.
    // The values stay rooted in the operand-stack slots they were popped
    // from; a stale pointer left here is never read again.
    std::vector<const proto::ProtoObject*> wideCallArgs_;

    // F6 v3 E3: the automaticLocals slot index where THIS engine's frame
    // regions begin. Captured from the shared thread-local slot cursor at
    // engine entry; nested engines (invoked by primitives) pack their regions
    // above this engine's. Used to rewind the cursor when frames_ is cleared
    // (yield / completion).
    unsigned int          slotBase_ = 0;

    // The most automaticLocals grows to (kEngineSlotCapacity). Frame regions
    // are packed into [kFrameRegionBase, kSlotCapacity); the array grows on
    // demand (TransientPin.h). Overflow is a hard error.
    static constexpr unsigned int kSlotCapacity = 1u << 20;
    // Frame slots kept free below kFrameRegionLimit so the handler of a
    // "stack depth exceeded" error can run.
    static constexpr unsigned int kOverflowReserve = 16384;

    const proto::ProtoObject* doesNotUnderstand(proto::ProtoContext* ctx,
                                                const proto::ProtoObject* recv,
                                                const std::string& selector,
                                                const proto::ProtoObject* const* args,
                                                int argc);
    // Whether a frame for `m` would pass the depth limit. signalTooDeep then
    // signals it as an Error and pushes the error's value on `f`.
    // A send to the class `recv` resolved to the standard constructor `sub`
    // (BytecodeModule::Quick::New). Answers the new instance when the class
    // neither replaces basicNew nor has an initialize that does anything, so
    // the send is complete. Otherwise answers nullptr, with `*initPending`
    // set to the instance when it was created and only `initialize` and the
    // return remain to be run, or to nullptr when nothing was done.
    const proto::ProtoObject* quickNew(proto::ProtoContext* ctx, const BytecodeModule* sub,
                                       const proto::ProtoObject* holder,
                                       const proto::ProtoObject* recv,
                                       const proto::ProtoObject** initPending);
    bool frameTooDeep(const BytecodeModule* m, unsigned int argc) const;
    void signalTooDeep(proto::ProtoContext* ctx, Frame& f);
    // The result of the BIN_INT_* operator `op` when an operand is a Float
    // (and the other one a Float or, for arithmetic, a SmallInteger) and the
    // receiver still answers `selector` with the built-in primitive; nullptr
    // otherwise, and the instruction sends.
    const proto::ProtoObject* floatOperator(proto::ProtoContext* ctx, Op op,
                                            const proto::ProtoObject* lhs,
                                            const proto::ProtoObject* rhs,
                                            const proto::ProtoString* selector);

    // --- per-frame region geometry -----------------------------------------
    static unsigned int frameRegionSize(const Frame& f) {
        return kHeaderSlots + f.localCount + f.maxStack;
    }
    // Slot index where this frame's locals begin.
    static unsigned int localsBase(const Frame& f) {
        return f.baseSlot + kHeaderSlots;
    }
    // Slot index where this frame's operand stack begins.
    static unsigned int opStackBase(const Frame& f) {
        return f.baseSlot + kHeaderSlots + f.localCount;
    }

    // --- slot accessors (route through the GC-traced context) --------------
    const proto::ProtoObject* getLocal(const Frame& f, unsigned int i) const;
    void setLocal(const Frame& f, unsigned int i, const proto::ProtoObject* v);
    const proto::ProtoObject* getSelf(const Frame& f) const;
    void setSelf(const Frame& f, const proto::ProtoObject* v);
    const proto::ProtoObject* getCaptured(const Frame& f) const;
    void setCaptured(const Frame& f, const proto::ProtoObject* v);
    // push / pop / peek run on nearly every instruction: they are defined
    // here and forced inline into runLoop (0.10.0; until then GCC left them
    // out of line in that very large function, a call per stack access).
    // The checks stay, with their failures out of line.
#if defined(_MSC_VER)
#define PROTOST_ENGINE_INLINE __forceinline
#else
#define PROTOST_ENGINE_INLINE inline __attribute__((always_inline))
#endif
    PROTOST_ENGINE_INLINE void push(Frame& f, const proto::ProtoObject* v) {
        // The compiler's code never overflows: frames are sized from the
        // deepest point of their module. A hand-built module can, and then
        // it is an ordinary catchable Error.
        // The region is inside the slot array (pushFrame), so the slot is
        // indexed directly (0.10.0; see getLocal).
        if (f.sp >= f.maxStack) [[unlikely]] operandStackOverflow(f);
        ctx_->getAutomaticLocals()[opStackBase(f) + f.sp] = v;
        ++f.sp;
    }
    PROTOST_ENGINE_INLINE const proto::ProtoObject* pop(Frame& f) {
        if (f.sp == 0) [[unlikely]] operandStackUnderflow("engine operand stack underflow");
        --f.sp;
        return ctx_->getAutomaticLocals()[opStackBase(f) + f.sp];
    }
    PROTOST_ENGINE_INLINE const proto::ProtoObject* peek(const Frame& f) const {
        if (f.sp == 0) [[unlikely]] operandStackUnderflow("engine operand stack peek on empty");
        return ctx_->getAutomaticLocals()[opStackBase(f) + f.sp - 1];
    }
    // IVAR_GROUP_END's tail: a run of `count` assignments leaves its values
    // on the operand stack until its last write; cut them, keeping only the
    // last value, which is the run's value.
    PROTOST_ENGINE_INLINE void cutInstVarGroupValues(Frame& f, uint16_t count) {
        const proto::ProtoObject* last = pop(f);
        f.sp -= count - 1u;
        push(f, last);
    }
    // MAKE_LITERAL_ARRAY and MAKE_VALUE_SEQUENCE (explicit state II): pop the
    // top n operands into a new list (the first pushed is element 1), held by
    // `pin`, which the caller keeps alive across the birth that consumes the
    // list. Out of line on purpose: forced inline, it changed GCC's register
    // allocation across runLoop's MAKE_ARRAY handler; out of line, that
    // handler keeps its instruction sequence (objdump, Task 16 report).
    // MAKE_ARRAY keeps its own copy of the gather for the same reason.
    // Neither caller is a fast-path opcode, and each already calls newList
    // and appendLast, so the call adds nothing measurable.
#if defined(_MSC_VER)
    __declspec(noinline)
#else
    __attribute__((noinline))
#endif
    const proto::ProtoList* gatherOperandList(
        proto::ProtoContext* ctx, Frame& f, unsigned int n, TransientPin& pin,
        const char* insufficient);
#undef PROTOST_ENGINE_INLINE
    [[noreturn]] void operandStackOverflow(const Frame& f);
    [[noreturn]] static void operandStackUnderflow(const char* what);
    const proto::ProtoObject* opAt(const Frame& f, unsigned int depth) const;

    // Instance-variable write groups: STORE_INSTVAR's write of `val` under
    // group entry `entry`'s name, and the write, one by one and in order, of
    // the pending writes of an active group (before a send, which could
    // observe `self`).
    // A closure of sub-module `blockIdx` of the frame's module, created by
    // the frame, resolving its free variables in `capD` (PUSH_BLOCK passes
    // the frame's captured dict, PUSH_DEOPT_BLOCK a de-optimisation box).
    const proto::ProtoObject* newClosure(proto::ProtoContext* ctx, const Frame& f,
                                         unsigned int blockIdx,
                                         const proto::ProtoObject* capD);
    // The de-optimisation opcodes (Opcodes.h, DEOPT_ENTER and DEOPT_EXIT).
    void deoptEnter(proto::ProtoContext* ctx, Frame& f, unsigned int entry);
    // A slot value that is a forward (DEOPT_ENTER), or nullptr.
    const proto::ProtoObject* deoptForwardOf(proto::ProtoContext* ctx,
                                             const proto::ProtoObject* v) const;
    // The value of local `slot` through its forward, if it has one.
    const proto::ProtoObject* readForwardedLocal(proto::ProtoContext* ctx, const Frame& f,
                                                 unsigned int slot) const;
    // Stores into local `slot`, through its forward if it has one.
    void writeForwardedLocal(proto::ProtoContext* ctx, const Frame& f, unsigned int slot,
                             const proto::ProtoObject* v);

    void storeInstVar(proto::ProtoContext* ctx, const Frame& f, uint32_t nameConst,
                      const proto::ProtoObject* val);
    // The refusal of STORE_INSTVAR, IVAR_GROUP and IVAR_GROUP_END when the
    // receiver is an immutable value: nothing was written. Signals
    // ModificationForbidden in place (explicit-state spec §13.1, pre-flight
    // ruling C1), so on:do: catches it by class. ModificationForbidden is not
    // resumable, so a handler leaves by unwinding; the caller still
    // re-acquires its frame should the signal return. Out of line and cold:
    // the store handlers' fast path is unchanged.
#if defined(_MSC_VER)
    __declspec(noinline)
#else
    __attribute__((noinline, cold))
#endif
    // Takes the name's constant index, not a string: the string is built
    // here, in the cold helper, so runLoop's handlers build no std::string
    // temporary (one in IVAR_GROUP_END's refusal branch grew runLoop's
    // frame and cleanup paths and cost every plain read; 0.17.0 gate).
    void refuseImmutableStore(proto::ProtoContext* ctx, const BytecodeModule& m,
                              uint32_t nameConst, const proto::ProtoObject* self);
    // STORE_CONST_INSTVAR's write: a CAS of `val` from unset into the
    // constant named by constant `nameConst`, on the frame's `self`. Storing
    // nil into an unset constant does nothing. A set constant (M3) or an
    // immutable receiver signals ModificationForbidden in place.
    void storeConstInstVar(proto::ProtoContext* ctx, const Frame& f, uint32_t nameConst,
                           const proto::ProtoObject* val);
    // STORE_ONCE_INSTVAR's write (spec §6.3): a CAS of `val` from unset into
    // the write-once variable named by constant `nameConst`, on the frame's
    // `self`. Answers the value the variable holds afterwards: `val` when
    // this write won, the installed value when it lost to an identical or
    // `=` one, the current value (nil when unset) when `val` is nil. A
    // losing write whose value is not `=` signals ModificationForbidden
    // (M12) in place; ModificationForbidden is not resumable, so no handler
    // supplies the store's value. An exception from `=` propagates. Runs
    // Smalltalk code (the `=` send, a handler): the caller re-acquires its
    // frame after. It is safe from FutureYield only because `wait` never
    // yields inside a nested engine, where the `=` send runs
    // (future_prims.cpp, prim_Future_wait).
    const proto::ProtoObject* storeOnceInstVar(proto::ProtoContext* ctx, const Frame& f,
                                               uint32_t nameConst,
                                               const proto::ProtoObject* val);
    // PUSH_CONST_INSTVAR's slow path: the constant named by constant
    // `nameConst` is unset on the frame's `self`. Signals UnsetConstantError
    // (M14) in place and answers what the signal answers. Runs Smalltalk code
    // (a handler): the caller re-acquires its frame after.
#if defined(_MSC_VER)
    __declspec(noinline)
#else
    __attribute__((noinline, cold))
#endif
    const proto::ProtoObject* unsetConstantRead(proto::ProtoContext* ctx, const Frame& f,
                                                uint32_t nameConst);
    // `an Account`: the receiver's class name in printString's default form,
    // as the modifier errors (M3, M12) name the object.
    std::string ivarOwnerDescription(proto::ProtoContext* ctx,
                                     const proto::ProtoObject* self) const;
    void flushInstVarGroup(proto::ProtoContext* ctx, Frame& f);

    // Push a new frame for module `m`, returning a reference is unsafe across
    // the vector growth; callers re-acquire frames_.back(). Initialises the
    // region's slots to PROTO_NONE, then binds the supplied arg objects into
    // locals 0..argc-1. `self` / `captured` go into the header slots.
    //
    // Track 1 slice 1: every pushed frame gets a process-globally unique
    // `frameId`. `homeFrameId` selects the frame's home method activation:
    //   * 0  — the frame IS its own home (a method or top-level frame);
    //          pushFrame sets fr.homeFrameId = fr.frameId.
    //   * !=0 — a block frame; fr.homeFrameId = the supplied id (the home
    //          carried by the block object's __home_frame__ attribute).
    void pushFrame(const BytecodeModule* m,
                   const proto::ProtoObject* self,
                   const proto::ProtoObject* captured,
                   const proto::ProtoObject* const* args,
                   unsigned int argc,
                   proto::proto_ulong homeFrameId = 0);

    // Pop the top frame, rewinding the shared thread-local slot cursor.
    void popFrame();

    // Build a DebugFrame (module/pc/stack/locals) from a frame's slot region.
    DebugFrame makeDebugFrame(const Frame& f) const;

    // F8-4: build a DebugFrame for the current (innermost) frame whose
    // `callStack` field carries the WHOLE frame stack — every entry in
    // `frames_` snapshotted oldest-first, current frame last. The returned
    // top-level fields mirror the innermost frame so single-frame consumers
    // (the text debugger) keep working unchanged.
    DebugFrame makeDebugStack() const;

    // S15: protoST's garbage-collection safepoint.
    //
    // protoCore reclaims nothing a context has not handed over. Every cell a
    // context allocates is chained onto that context's *young generation*, and
    // the collector's root scan records that chain's head as a root and marks
    // the whole chain — so, until the chain is submitted, every cell the
    // context ever allocated is permanently live. A context submits its chain
    // in exactly two places: when it is destroyed, and from
    // `ProtoContext::safepoint()` once it has crossed
    // `maxAllocatedCellsPerContext` (10,000 cells by default).
    //
    // protoST creates no `ProtoContext` of its own: a whole program runs on
    // the runtime's root context, and a whole actor turn on its worker's root
    // context. Those contexts are destroyed only when the process ends. Before
    // this hook the interpreter called `safepoint()` nowhere at all, so the
    // root context's young generation was never submitted and every collection
    // cycle reclaimed exactly zero cells — measured: 2,748,398 cells in the
    // root context's chain after four runs of a 20,000-iteration allocating
    // loop, a heap that only ever grew, and, under
    // `PROTOCORE_HEAP_LIMIT_CELLS`, the abort "last cycle reclaimed 0". That
    // is bug S15.
    //
    // The loop back-edge (`Op::JUMP_BACK`), engine entry and call entry (right
    // after a send or a block call has pushed the callee's frame) are the
    // points where this engine holds no half-built value in a C++ local: every
    // live object is in a frame region or a `TransientPin` scratch slot, both
    // of which are `ProtoContext::automaticLocals` and therefore traced. That
    // is exactly the precondition `ProtoContext::safepoint()` documents, and it
    // is why the submission may not be made from `allocCell` instead.
    //
    // Call entry was added in 0.6.1: a program that only recurses (the
    // textbook fib) reaches neither a back-edge nor a new engine, so before
    // it nothing was submitted, fib 29 ran out of memory under the then-default
    // 640 MB limit and every cycle under protoCore's adaptive controller was
    // futile (`tests/cli/test_cli_gc_recursion_reclaims.sh`).
    //
    // `safepoint()` is also the stop-the-world park point, so a long
    // allocation-free loop no longer stalls a collection either.
    //
    // Cost: the submission is threshold-gated inside protoCore, so all a
    // back-edge normally pays is a handful of atomic loads. Worst case, on a
    // 20,000,000-iteration loop that does nothing but add: +2.7 % instructions,
    // +4 % cycles. `PROTOST_NO_GC_SAFEPOINT=1` disables the hook for A/B
    // measurement, and is read once per process.
    //
    // Defined in ExecutionEngine.cpp, because this header only forward-declares
    // `proto::ProtoContext`.
    void gcSafepoint(proto::ProtoContext* ctx) const;

    // Read once from PROTOST_NO_GC_SAFEPOINT at static-init time; see
    // gcSafepoint.
    static const bool gcSafepointEnabled_;

    // Single dispatch loop operating on frames_.back(). Returns when frames_
    // becomes empty (the original C++ caller's frame's RETURN_TOP popped the
    // last frame) — the returned value is whatever that final frame produced.
    const proto::ProtoObject* runLoop(proto::ProtoContext* ctx);
};

// K18: the context a message sent into protoST from outside runs on.
//
// protoST's engine treats its context's automaticLocals as its own: frame
// regions at the thread's frame cursor, transient pins in the scratch slots
// [0, kScratchSlots), and it grows the array to its geometry. That is right
// for protoST's root context and for the context of an engine already running
// on this thread, and wrong for any other context of protoST's space -- above
// all another runtime's frame context, whose locals live in those same slots.
//
// Construct one at an entry with the context the message would run on. When
// that context is not protoST's (isProtoSTContext), the entry opens a child
// context of it and runs there, with the thread's frame and scratch cursors
// started afresh for that context and restored when the entry ends. Answer the
// result through leave(), which anchors it as the child's return value, so it
// survives the child's young generation being submitted.
class EntryContext {
public:
    EntryContext(STRuntime& rt, proto::ProtoContext* ctx);
    ~EntryContext();
    EntryContext(const EntryContext&) = delete;
    EntryContext& operator=(const EntryContext&) = delete;

    proto::ProtoContext* ctx() const { return ctx_; }
    const proto::ProtoObject* leave(const proto::ProtoObject* result);

    // True when `ctx` is `rt`'s root context or the context of an engine of
    // `rt` live on this thread.
    static bool isProtoSTContext(const STRuntime& rt, const proto::ProtoContext* ctx);

private:
    proto::ProtoContext* ctx_;
    std::optional<proto::ProtoContext> own_;   // destroyed after the cursors are restored
    unsigned int savedSlotCursor_ = 0;
    unsigned int savedScratchCursor_ = 0;
};

// A send `recv` does not understand: its doesNotUnderstand: method, when its
// class defines one in Smalltalk, runs with a Message; otherwise a resumable
// MessageNotUnderstood is signalled. What a SEND and perform: both do.
const proto::ProtoObject* sendDoesNotUnderstand(STRuntime& rt, proto::ProtoContext* ctx,
                                                const proto::ProtoObject* recv,
                                                const std::string& selector,
                                                const proto::ProtoObject* const* args,
                                                int argc);

} // namespace protoST

