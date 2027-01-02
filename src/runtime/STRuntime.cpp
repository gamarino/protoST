#include "runtime/ClassedErrorSignal.h"
#include "runtime/NativeError.h"
#include "runtime/ListIndex.h"
#include "runtime/ValueClass.h"
#include "protoST/STRuntime.h"
#include "protoST/primitives.h"
#include "runtime/BlockCode.h"
#include "ExecutionEngine.h"
#include "FutureYield.h"
#include "NonLocalReturn.h"
#include "UnwindToHandler.h"
#include "NestingLimitUnwind.h"
#include "ResumeSignal.h"
#include "RetrySignal.h"
#include "ReadyStack.h"
#include "TimerService.h"
#include "BytecodeModule.h"
#include "Bootstrap.h"
#include "Venv.h"
#include "SchedDiag.h"
#include "TransientPin.h"
#include "UnhandledSTException.h"
#include "protoST/STUncaughtError.h"
#include "NativeExceptionBridge.h"
#include "debugger/DebuggerRuntime.h"
#include "frontend/Parser.h"
#include "frontend/Compiler.h"
#include "modules/STModuleProvider.h"
#include "modules/STForeignSend.h"
#include "primitives/BytesSupport.h"
#include "primitives/StringSupport.h"
#include "protoCore.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include "Semaphore.h"
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <queue>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// Executable self-location (see executablePath() below). protoPython does the
// same thing in src/runtime/main.cpp; protoST needs it so an installed binary
// can find share/protoST/lib on macOS and Windows, not only on Linux.
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <intrin.h>
#elif defined(__APPLE__)
#include <climits>
#include <mach-o/dyld.h>
#else
#include <climits>
#include <unistd.h>
#endif

namespace protoST { void installIntPrimitives(STRuntime& rt); }
namespace protoST { void installMathPrimitives(STRuntime& rt); }
namespace protoST { void installFractionPrimitives(STRuntime& rt); }
namespace protoST { void installTimePrimitives(STRuntime& rt); }
namespace protoST { void installBoolPrimitives(STRuntime& rt); }
namespace protoST { void installStringPrimitives(STRuntime& rt); }
namespace protoST { void installBlockPrimitives(STRuntime& rt); }
namespace protoST { void installDebuggerPrimitives(STRuntime& rt); }
namespace protoST { void installObjectPrimitives(STRuntime& rt); }
namespace protoST { void installFuturePrimitives(STRuntime& rt); }
namespace protoST { void installAtomPrimitives(STRuntime& rt); }
namespace protoST { void installScopedValuePrimitives(STRuntime& rt); }
namespace protoST { void installStatePrimitives(STRuntime& rt); }
namespace protoST { void installImportGlobal(STRuntime& rt); }
namespace protoST { void installWorkerPoolGlobal(STRuntime& rt); }
namespace protoST { void installExceptionPrimitives(STRuntime& rt); }
namespace protoST { void installCollectionPrimitives(STRuntime& rt); }
namespace protoST { void installValueCollectionPrimitives(STRuntime& rt); }
namespace protoST { void installIoPrimitives(STRuntime& rt); }
namespace protoST { void installBytesPrimitives(STRuntime& rt); }
namespace protoST { void installBinaryFilePrimitives(STRuntime& rt); }
namespace protoST { void installMessagePackPrimitives(STRuntime& rt); }
namespace protoST { void installTimerPrimitives(STRuntime& rt); }
// Runs a timer settle task (enqueueTask), defined with the timer primitives.
namespace protoST { void runTimerTask(STRuntime& rt, proto::ProtoContext* ctx,
                                      const proto::ProtoObject* task); }

// F6-A6: future transition helpers defined alongside the Future primitives.
// resolveFutureFromDrain / rejectFutureFromDrain perform the lock-free
// settle sequence (claim via setAttributeIfEqual, write value, fire
// callbacks, publish state, schedule waiters). drainOne calls these instead
// of writing state and firing callbacks itself.
namespace protoST {
void resolveFutureFromDrain(STRuntime& rt, proto::ProtoContext* ctx,
                            const proto::ProtoObject* future,
                            const proto::ProtoObject* value);
void reportUnobservedActorErrors();
void rejectFutureFromDrain(STRuntime& rt, proto::ProtoContext* ctx,
                           const proto::ProtoObject* future,
                           const proto::ProtoObject* error);
}

namespace protoST {

namespace {
// What an actor's message Future is rejected with. For a ProtoException that
// left the method -- a protoST exception that went unhandled in it, a module's
// error, another language's exception -- the exception's value itself, so a
// waiter re-signals it with its class and messageText intact (the
// ProtoException keeps the value pinned until the Future holds it). For a C++
// failure, its text.
const proto::ProtoObject* rejectionFor(proto::ProtoContext* ctx, const proto::ProtoException& e) {
    if (const auto* u = dynamic_cast<const UnhandledSTException*>(&e))
        if (!u->actorException()) return makeString(ctx, u->message());
    return e.value();
}
const proto::ProtoObject* rejectionFor(proto::ProtoContext* ctx, const std::exception& e) {
    // A NativeError carries its full text; what() would end at a NUL.
    return makeString(ctx, nativeErrorText(e));
}

// One drainOne turn on a worker thread. Whatever escapes it -- it has no
// caller that could handle it, the message's own errors already rejected its
// Future -- is reported on stderr instead of reaching std::terminate, and the
// worker goes on draining.
bool drainOneReporting(STRuntime& rt, proto::ProtoContext* ctx) {
    try {
        return rt.drainOne(ctx);
    } catch (const proto::ProtoException& e) {
        writeWholeLine(stderr, describeUncaught(ctx, e)
                                    + " (escaped an actor drain on a worker thread)");
    } catch (const std::exception& e) {
        writeWholeLine(stderr, describeUncaught(e)
                                    + " (escaped an actor drain on a worker thread)");
    } catch (...) {
        std::fprintf(stderr, "error: an unknown exception escaped an actor drain on a worker thread\n");
    }
    return true;   // a message was taken; look for the next one
}
} // namespace

// F6 v3 C: thread-local "actor currently being processed on THIS thread".
// drainOne writes it before invoking the user method body; Future>>wait
// reads it to decide between blocking on the future's cv (nullptr ⇒ main
// thread / non-actor context) and throwing FutureYield (non-null ⇒ inside
// an actor handler). Worker threads each see their own slot because
// thread_local is per-OS-thread.
namespace {
    thread_local const proto::ProtoObject* g_currentActor = nullptr;
}

namespace detail {
constinit thread_local proto::ProtoMethod t_dispatchedMethod = nullptr;

void refuseNamedArguments(proto::ProtoContext*) {
    throw NativeError("a primitive method takes no named arguments");
}

} // namespace detail

void bindPrimitive(STRuntime& rt, const proto::ProtoObject* proto, const char* selector,
                   proto::ProtoMethod method) {
    auto* ctx = rt.rootCtx();
    // F6 v3 E5: intern the selector as a STRONG SYMBOL via createSymbol. A
    // strong symbol is eternal — recorded in protoCore's process-wide symbol
    // table and never reclaimed by the GC — so the method binding installed under it
    // can never lose its key. Previously this used fromUTF8String()->asString
    // which, for selectors longer than 6 bytes (INLINE_STRING_MAX_BYTES),
    // produced an ordinary heap ProtoString reachable from no GC root: a GC
    // cycle could reclaim it, leaving the method effectively un-findable
    // (observed as a deep-chain `doesNotUnderstand`). The SEND-dispatch site
    // (ExecutionEngine.cpp) now also interns selectors via createSymbol, so
    // both sides agree on the same eternal symbol.
    auto* sel = proto::ProtoString::createSymbol(ctx, selector);
    // A primitive is a native method cell. Its receiver is never bound: the
    // send passes it as `self`, and a cell bound to the prototype it is
    // installed on would be a reference cycle protoCore never collects
    // (ProtoContext::fromMethod). The cell is reachable from the prototype,
    // which keeps it alive.
    const proto::ProtoObject* val = ctx->fromMethod(nullptr, method);
    const_cast<proto::ProtoObject*>(proto)->setAttribute(ctx, sel, val);
}

void bindClassPrimitive(STRuntime& rt, const proto::ProtoObject* cls, const char* selector,
                        proto::ProtoMethod method) {
    bindPrimitive(rt, ensureMetaclass(rt.bootstrap(), rt.rootCtx(), cls), selector, method);
}

// F6 v3 E2b: derive a unique attribute key from an object pointer. The live
// registry (a mutable ProtoObject) stores each anchored object under such a
// key so the entry can later be removed by pointer identity. Pointer identity
// is stable for a live object — exactly what is needed since the object is
// kept alive precisely while the entry exists.
//
// The key is an interned symbol.  setAttribute / removeAttribute intern a
// heap-string name on every call anyway (protoCore keys attributes by
// symbol), so building a heap string first only added an allocation and the
// interning slow path (protoCore's nonInternedNameCounts counted ~97k such
// calls in the test suite).  A symbol is perennial: it needs no GC pin.
const proto::ProtoString*
ptrRegistryKey(proto::ProtoContext* ctx, const proto::ProtoObject* o) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "p%llx",
                  static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(o)));
    return proto::ProtoString::createSymbol(ctx, buf);
}

// ---------------------------------------------------------------------------
// Three priority bands for the scheduler. Index 0 = high, 1 = medium,
// 2 = low. The actor's `__priority__` attribute (a SmallInteger) selects
// the band at enqueueReady time; workers drain the highest non-empty
// band first. Missing/invalid priority => medium (index 1) so every
// pre-priority code path keeps working unchanged.
enum class ActorPriorityBand : int {
    High   = 0,
    Medium = 1,
    Low    = 2,
};
static constexpr int kNumPriorityBands = 3;

// Scheduler ready queue: one lock-free ReadyStack per priority band
// (src/runtime/ReadyStack.h).
//
// Replaces the previous `liveRegistry.__ready__` ProtoList + CAS-retry-rebuild
// scheme, which under N-thread contention became a GIL-equivalent (every
// enqueue/dequeue allocated a new ProtoList; under contention the retries
// piled up garbage and serialised throughput). See
// docs/archive/design-specs/2026-05-23-ready-queue-mpmc-spec.md.
//
// push/pop are O(1) compare-and-swaps with no allocation in steady state.
// LIFO; FIFO fairness is a future iteration (Michael-Scott or work-stealing).
//
// Memory safety under concurrent pops (D27): a Treiber stack that frees its
// nodes has a use-after-free read and an ABA hazard, and glibc's tcache
// recycles a freed node immediately, so neither is rare. ReadyStack never
// frees a node while it lives (type-stable pool plus a free list) and tags
// each head with a generation counter; see the header for the argument.
//
// GC liveness of the actor held by a queue entry: the actor is anchored
// in `liveRegistry.__live_actors__` (a ProtoList) on its FIRST enqueue
// via a per-actor `__live__` CAS flag. The C++ queue entry never holds
// the only reference to an actor — the ProtoList anchor does. In this
// iteration actors are never removed from the anchor list (bounded leak
// for benchmark workloads; a future pass adds idle-detection removal).
// ---------------------------------------------------------------------------
namespace {

// The per-band ready queue. Destroyed with Impl, after the workers are joined.
using ActorReadyStack = ReadyStack<const proto::ProtoObject*>;
} // namespace

struct STRuntime::Impl {
    // The space protoST runs in: its own (ownedSpace), or the space of the
    // runtime that hosts it (STRuntime(proto::ProtoSpace&); one ProtoSpace per
    // process, protoCore docs/GLOBAL_MUTABLE_TABLE.md).
    std::unique_ptr<proto::ProtoSpace> ownedSpace;
    proto::ProtoSpace&   space;
    // In a host's space, protoST's own root context (the host keeps the
    // space's), deleted with the runtime.
    std::unique_ptr<proto::ProtoContext> ownRootCtx;
    proto::ProtoContext* rootCtx    = nullptr;
    proto::ProtoRootSet* asyncRoots = nullptr;
    Bootstrap            bootstrap;
    DebuggerRuntime      debugger;
    // F4-U1: mutable globals namespace, used by PUSH_GLOBAL / STORE_GLOBAL.
    // A mutable child of objectProto so setAttribute updates this object in
    // place (rather than producing a COW copy that the engine would not see).
    proto::ProtoObject*  globals     = nullptr;

    // F6 scheduler — lock-free. The ready queue and the per-actor
    // "scheduled" state live in protoCore objects mutated by compare-and-swap,
    // not in C++ containers — so there is no scheduler mutex and no condition
    // variable. The ready queue is the ProtoList under `liveRegistry.__ready__`;
    // the per-actor turn-ownership flag is the `__sched__` attribute (3-state:
    // 0 idle / 1 active / 2 active+wakeup-pending). See STRuntime.h
    // (enqueueReady / dequeueReady / schedState) and workerLoop.

    // F6 v3 E2b: single live-registry GC root for all transient liveness.
    //
    // protoCore's tracing GC is designed so that to keep transient objects
    // alive you hang them off ONE already-pinned structure — a single root
    // reference is enough, since the collector traverses everything reachable
    // from that root during marking. We therefore do NOT mint a ProtoRootSet
    // handle per object. Instead `liveRegistry` is a single mutable
    // ProtoObject pinned once in asyncRoots for the runtime's whole lifetime;
    // every transient object that must survive GC is added as an attribute of
    // it (keyed by the object's pointer) and removed when it no longer needs
    // pinning.
    //
    // It anchors:
    //  - scheduled actors. The ready queue (`liveRegistry.__ready__`) is a
    //    protoCore ProtoList and is itself traced, so a queued actor is
    //    reachable through it; the per-pointer registry entry keeps it
    //    anchored across the brief schedule()..enqueue window too;
    //  - cooperatively-suspended actors, parked on an awaited future's
    //    __waiters__ list between yield and resume. In a deep dependency
    //    chain EVERY actor can be suspended at once with no live readyQueue
    //    entry anchoring any of them; keeping each one in the registry from
    //    its first schedule() until final completion bridges that gap.
    //  - the module-level captured-locals dict during runTopLevel;
    //  - the runtime-wide permanent prototypes + globals.
    //
    // Registry mutations are plain setAttribute / removeAttribute on this
    // mutable object — protoCore's per-attribute CAS makes concurrent
    // mutations atomic with no external lock (see registryAdd / registryRemove).
    //
    // `workers` holds N managed ProtoThreads spawned in the STRuntime
    // constructor (F6 v2 T7). Each gets its own root ProtoContext chain and
    // independently drains the shared lock-free ready queue. The pool
    // size is hardware_concurrency() (defaulted to 2, capped at 8); the
    // PROTOST_WORKERS env var overrides it for tests + experimentation.
    // `shutdown` is set by ~STRuntime; each worker observes it on its next
    // poll iteration (within the backoff interval) and exits.
    const proto::ProtoObject* liveRegistry = nullptr;

    std::vector<const proto::ProtoThread*> workers;
    std::atomic<bool> shutdown { false };
    // Guards `workers` once the pool can grow after construction (blocking
    // I/O, enterBlockingIO). `baseWorkers` is the configured pool size;
    // `blockedInIO` counts workers currently blocked in I/O.
    // `spawning` counts workers being created: newThread runs without the
    // mutex (it allocates, so it can park for a collection, and a thread
    // waiting on a plain mutex cannot), and the count keeps their slots
    // reserved meanwhile. The mutex is never held across an allocation.
    std::mutex workersMutex;
    size_t spawning = 0;
    unsigned baseWorkers = 0;
    std::atomic<int> blockedInIO { 0 };
    // S40: the workers among `blockedInIO` that are in a wait at the helping
    // cap (enterCappedWait), not in I/O; one per thread.
    std::atomic<int> cappedThreads { 0 };
    // S40: `workers.size() + spawning`, mirrored for reads without the
    // mutex (deadlockPossible polls it); `poolCannotGrow` is set when a
    // worker could not be created, so the pool's real ceiling is below
    // kMaxWorkers.
    std::atomic<size_t> poolSize { 0 };
    std::atomic<bool> poolCannotGrow { false };
    // S40: the quiescence round (see STRuntime.h, confirmStuck): the epoch
    // in the high bits, the capped threads that confirmed it in the low
    // kConfirmBits.
    std::atomic<std::uint64_t> quiesce { 0 };
    // S40: tasks popped by runOneTask and not finished (minus those whose
    // thread waits inside them, pauseRunningTasks).
    std::atomic<int> runningTasks { 0 };
    // S40: a caller that is not this runtime's program thread or a worker
    // (noteForeignCaller), and the first non-worker thread that entered
    // through atEmbedderBoundary (identified by a thread_local's address).
    std::atomic<bool> foreignCaller { false };
    std::atomic<const void*> programThread { nullptr };

    // F6 v4 (2026-05-23): the actual scheduling queue. The previous
    // ProtoList-under-__ready__ scheme is gone; this is the lock-free
    // ReadyStack (src/runtime/ReadyStack.h). GC liveness of queued actors
    // is provided by the ProtoList anchor under liveRegistry.__live_actors__,
    // populated idempotently on first enqueue via the per-actor __live__
    // CAS flag (see enqueueReady).
    // One ReadyStack per priority band. The 3-band split is the only
    // change at the scheduler level; everything else (the lock-free
    // intrusive stack, the workerSem-based wake, the per-actor 3-state
    // __sched__ flag, the live-actor anchor) is unchanged. Workers
    // pop High first, then Medium, then Low — strict priority, no
    // weighted scheduling. See 2026-06-15-actor-priority-spec.md.
    ActorReadyStack readyStack[kNumPriorityBands];

    // F6 v4 (2026-05-23): event-driven worker wakeup. The classical
    // "queue of free workers" pattern: workers that find the ready stack
    // empty block on `workerSem.acquire()`; every enqueueReady issues a
    // `workerSem.release()` after the push, which wakes exactly one
    // sleeping worker (or, if all workers are busy, the next acquire
    // returns immediately because the counter was non-zero). Eliminates
    // the sleep-poll tradeoff: idle workers consume zero CPU, busy
    // workers see new work within a context-switch of a push (~3 us on
    // modern Linux), and there is no fixed-latency floor like the
    // previous 1 ms backoff.
    //
    // LeastMaxValue is set high enough to absorb the absolute worst-case
    // burst-write throughput without saturating the counter. At 100K
    // sends in ~5 s we are far below this ceiling per worker.
    Semaphore workerSem;

    // S50: the exit gate. A worker that leaves workerLoop waits on `exitSem`
    // for ~STRuntime to let it go (one permit at a time), names itself in
    // `leavingWorker` and releases `leftSem`, so that ~STRuntime joins exactly
    // that thread before it lets the next one go. A thread's exit runs
    // protoCore's teardown (~ProtoContext submits the young generation under a
    // spin lock), and up to 256 workers leaving at once spun on that lock.
    // Both waits are Semaphores (a futex on an int, every release notifies;
    // S19), not std::atomic<pointer>::wait.
    Semaphore exitSem;
    Semaphore leftSem;
    std::atomic<const proto::ProtoThread*> leavingWorker{nullptr};

    // F6 v6 (2026-05-23 night): pool-pause gate. Set true by
    // `STRuntime::stopProcessing`; checked at the top of every worker
    // iteration BEFORE drainOne. When true the worker blocks on
    // pauseCV until startProcessing flips it back and notify_all
    // releases everyone. The workerSem wake path is untouched —
    // enqueues during a pause accumulate normally; the gate just
    // delays the consumer.
    std::atomic<bool> processingPaused{false};
    // S46: PROTOST_TEST_HOLD_MAIN_PARK=1 (holdMainParkForTest); read once.
    const bool testHoldMainPark = [] {
        const char* v = std::getenv("PROTOST_TEST_HOLD_MAIN_PARK");
        return v != nullptr && v[0] == '1';
    }();
    std::mutex pauseMutex;
    std::condition_variable pauseCV;

    // F6 v4 (2026-05-23): event-driven main-thread wait for Future
    // settlement. The non-actor path of `prim_Future_wait` parks on
    // `mainWaitSem.acquire()` instead of sleep-polling; the settler of
    // the SPECIFIC future the main is waiting on calls `notifyMainWaiter()`,
    // which releases the semaphore. No sleep, no spin, no polling.
    //
    // The waited-for future pointer is stored in `mainWaitingOn`; settlers
    // of any OTHER future check this pointer (single atomic load) and
    // skip the release — eliminates the spurious-wake storm that the
    // "release on every settle" naive design suffers in multi-actor
    // benchmarks (every unrelated settle would wake the main once).
    //
    // Race-free under the seq_cst pairing:
    //   * waiter: store mainWaitingOn=X (seq_cst), then check state(X)
    //   * settler of X: store state(X)=settled (seq_cst), then load mainWaitingOn
    // Either the settler sees mainWaitingOn=X (releases) or the waiter
    // sees state(X)=settled (breaks the loop without parking). Both
    // outcomes are safe.
    std::atomic<const proto::ProtoObject*> mainWaitingOn{nullptr};
    // S40 (review R1-I1): the future whose settle last released the program
    // thread's wait (notifyMainWaiterIfFor). mainWaitingOn stays set until
    // the released thread runs again, so "parked" is mainWaitingOn set and
    // not equal to this. Compared as a pointer only, never dereferenced.
    std::atomic<const proto::ProtoObject*> mainReleasedFor{nullptr};
    // S40 (review R2-I1): the program thread is inside acquireMainWait, which
    // it enters only after reading its future pending (prim_Future_wait's
    // slow path). A wait that finds its future already settled announces it
    // in mainWaitingOn but never blocks, and must not count as parked.
    std::atomic<bool> mainBlocked{false};
    Semaphore                               mainWaitSem;

    // Tasks published on `liveRegistry.__tasks__` and not yet taken
    // (enqueueTask / runOneTask). Raised after the append, lowered after the
    // take, so every drainOne pays one atomic load when there is none; it may
    // read 0 for a task whose append is still in flight, whose enqueueTask
    // then releases a worker permit after raising it.
    std::atomic<long> queuedTasks{0};

    // S43: where waits at the helping cap park (beginCappedPark). One slot
    // per worker thread that ever parked, claimed once (parkSlotsUsed); a
    // parked thread publishes the Future it waits for in `awaited` and
    // sleeps on `word` (a futex, std::atomic::wait; never
    // std::counting_semaphore, S19). A waker changes `word` and notifies.
    // `parkedCapped` counts the registered slots, so that a settle, a task
    // or an epoch end pays one atomic load while no capped wait is parked.
    // The pool never exceeds kMaxWorkers + 1 threads, so the slots never run
    // out; if they did, a wait would poll as before S43.
    struct ParkSlot {
        std::atomic<const proto::ProtoObject*> awaited{nullptr};
        std::atomic<std::uint32_t> word{0};
    };
    static constexpr int kParkSlots = 2 * static_cast<int>(kMaxWorkers);
    ParkSlot parkSlots[kParkSlots];
    std::atomic<int> parkSlotsUsed{0};
    std::atomic<int> parkedCapped{0};

    // The timer service (TimerService.h). Created by construct(); its thread
    // starts on first use and is joined by ~STRuntime after the workers.
    std::unique_ptr<TimerService> timers;

    // F5-M2 module cache: canonical absolute path -> module object.
    std::unordered_map<std::string, const proto::ProtoObject*> moduleCache;
    // This runtime's UMD provider (K1); owned by protoCore's ProviderRegistry.
    STModuleProvider* moduleProvider = nullptr;

    // F5-M3: Keep compiled BytecodeModules alive for the lifetime of the
    // runtime. Block method wrappers borrow pointers into a module's
    // `block(idx)` storage via __bc_ptr__ (external pointers, BlockCode.h); if the BytecodeModule were
    // destroyed at the end of loadModuleFromFile those pointers would
    // dangle and any subsequent send on a module-resident class would
    // segfault.
    std::vector<std::unique_ptr<BytecodeModule>> loadedModules;

    // D26: guards `moduleCache` and `loadedModules`. loadModuleFromFile and
    // loadModule take the caller's context and may be called from any thread
    // that owns one. The lock covers only the container operations — never an
    // allocation on the protoCore heap, a safepoint or module execution — so a
    // thread blocked on it waits at most for one container operation and
    // cannot stall a stop-the-world collection.
    std::mutex modulesMu;

    // S6: once-only module loading. `modulesLoading` maps a module (keyed like
    // `moduleCache`) whose top level is running right now to the thread
    // running it; `modulesWaiting` maps a thread to the module it is waiting
    // for. Both are guarded by `modulesMu`. A second importer of a module that
    // is still loading waits on `modulesCv` instead of running the top level
    // again; the two maps let it detect an import cycle — which would
    // otherwise wait forever — and fail with an error instead.
    std::unordered_map<std::string, std::thread::id> modulesLoading;
    std::unordered_map<std::thread::id, std::string> modulesWaiting;
    std::condition_variable modulesCv;

    // Track Y: the thread that constructed this runtime, and therefore the
    // only thread that may allocate on `rootCtx` (D26: a context's allocator
    // is not thread-safe). A caller from ANOTHER runtime's ProtoSpace has no
    // context of its own in this space, so the provider has to use `rootCtx`;
    // the check makes the unsupported case a clear error instead of a race.
    const std::thread::id ownerThread = std::this_thread::get_id();

    // The context a guest's root context is chained onto: the calling thread's
    // current context when it is the space's main thread (protoPython's
    // rootContextParent, PythonEnvironment.cpp), so the context the host had
    // current stays on the chain the collector walks.
    static proto::ProtoContext* hostContextParent(proto::ProtoSpace& sp) {
        if (sp.rootContext && sp.rootContext->thread
                && sp.mainThreadId == std::this_thread::get_id())
            return sp.rootContext->thread->getCurrentContext();
        return nullptr;
    }

    Impl() : ownedSpace(std::make_unique<proto::ProtoSpace>()), space(*ownedSpace) {
        // protoCore exposes the root context as a public field on ProtoSpace
        // (see protoCore/headers/protoCore.h:1234 and protoJS/src/JSContext.cpp:100).
        rootCtx = space.rootContext;
        init(/*ownsSpace=*/true);
    }

    explicit Impl(proto::ProtoSpace& host)
        : space(host),
          ownRootCtx(std::make_unique<proto::ProtoContext>(&host, hostContextParent(host))) {
        rootCtx = ownRootCtx.get();
        init(/*ownsSpace=*/false);
    }

    bool ownsSpace() const { return ownedSpace != nullptr; }

    void init(bool ownsSpace) {
        asyncRoots = space.createRootSet("protoST-async");
        bootstrapPrototypes(space, rootCtx, bootstrap, /*bindSpaceSlots=*/ownsSpace);

        // Allocate the globals namespace as a mutable child of objectProto so
        // setAttribute updates it in place. Pre-register "Object" so that
        // `Object subclass: #Foo ...` patterns (F4-U2) can look it up.
        globals = const_cast<proto::ProtoObject*>(
            bootstrap.objectProto->newChild(rootCtx, /*isMutable=*/true));
        auto* objKey = proto::ProtoString::createSymbol(rootCtx, "Object");
        globals->setAttribute(rootCtx, objKey, bootstrap.objectProto);

        // F6: register Actor and Future in globals so user code can refer to
        // them via PUSH_GLOBAL (e.g. `Actor subclass: ...`, `Future new`).
        auto* actorKey = proto::ProtoString::createSymbol(rootCtx, "Actor");
        globals->setAttribute(rootCtx, actorKey, bootstrap.actorProto);

        auto* futureKey = proto::ProtoString::createSymbol(rootCtx, "Future");
        globals->setAttribute(rootCtx, futureKey, bootstrap.futureProto);

        // Atom — the shared mutable cell with optimistic-concurrency CAS.
        auto* atomKey = proto::ProtoString::createSymbol(rootCtx, "Atom");
        globals->setAttribute(rootCtx, atomKey, bootstrap.atomProto);

        // ScopedValue — a value bound for the dynamic extent of a block.
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "ScopedValue"), bootstrap.scopedValueProto);

        // Track 1 slice 2 (EXC-a): register the exception class hierarchy in
        // globals so user code can name `Exception`, `Error`, `Warning` and
        // do `Exception subclass: #MyError`.
        // Class globals for the kernel types a Smalltalker names directly.
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "Integer"), bootstrap.integerProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "Symbol"), bootstrap.symbolProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "UndefinedObject"), bootstrap.nilProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "Character"), bootstrap.characterProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "BlockClosure"), bootstrap.blockProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "Block"), bootstrap.blockProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "ZeroDivide"), bootstrap.zeroDivideProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "ArithmeticError"), bootstrap.arithmeticErrorProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "Message"), bootstrap.messageProto);
        auto* exceptionKey = proto::ProtoString::createSymbol(rootCtx, "Exception");
        globals->setAttribute(rootCtx, exceptionKey, bootstrap.exceptionProto);
        auto* errorKey = proto::ProtoString::createSymbol(rootCtx, "Error");
        globals->setAttribute(rootCtx, errorKey, bootstrap.errorProto);
        auto* warningKey = proto::ProtoString::createSymbol(rootCtx, "Warning");
        globals->setAttribute(rootCtx, warningKey, bootstrap.warningProto);
        // MNT-b2 (D3 / D8): the two runtime-signalled Error subclasses are
        // nameable so a script can guard on them specifically
        // (`on: MessageNotUnderstood do:`), not only via the `Error` base.
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "MessageNotUnderstood"),
            bootstrap.messageNotUnderstoodProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "BlockCannotReturn"),
            bootstrap.blockCannotReturnProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "NonBooleanReceiver"),
            bootstrap.nonBooleanReceiverProto);

        // Track 2 slice a (COL-a): register the collection class hierarchy in
        // globals so user code can name `Collection`, `Array`, etc. and do
        // `Array new: 3` / `Array withAll: ...`.
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "Collection"),
            bootstrap.collectionProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "SequenceableCollection"),
            bootstrap.sequenceableCollectionProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "HashedCollection"),
            bootstrap.hashedCollectionProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "Array"),
            bootstrap.arrayProto);
        // Track 2 slice b (COL-b): the growable sequenceable collection.
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "OrderedCollection"),
            bootstrap.orderedCollectionProto);
        // Track 2 slice e (COL-e): the lazy interval collection.
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "Interval"),
            bootstrap.intervalProto);
        // Track 2 slice c (COL-c): the hashed collections.
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "Set"),
            bootstrap.setProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "Bag"),
            bootstrap.bagProto);
        // Track 2 slice d (COL-d): the key->value map and the key->value pair.
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "Dictionary"),
            bootstrap.dictionaryProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "Association"),
            bootstrap.associationProto);
        // Explicit state II (addendum §4.2): the immutable sequence.
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "ValueSequence"),
            bootstrap.valueSequenceProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "ValueMap"),
            bootstrap.valueMapProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "ValueSet"),
            bootstrap.valueSetProto);

        // Track 4 slice b (T4-b): register the numeric class hierarchy in
        // globals so user code can name `Number`, `SmallInteger`,
        // `LargeInteger` and `Float`. `Float` in particular carries the
        // class-side math constants — `Float pi`, `Float e`, `Float infinity`,
        // `Float nan` — bound by installMathPrimitives.
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "Number"),
            bootstrap.numberProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "SmallInteger"),
            bootstrap.smallIntegerProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "LargeInteger"),
            bootstrap.largeIntegerProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "Float"),
            bootstrap.floatProto);

        // Register `String` and `Boolean` in globals so user code (and stdlib
        // modules) can name them — to extend them with `String >> selector`
        // double-dispatch methods, the same way `Number` is nameable. Their
        // prototypes already exist; only the global binding was missing.
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "String"),
            bootstrap.stringProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "Boolean"),
            bootstrap.booleanProto);
        // ByteArray: the class of protoCore ProtoByteBuffer values.
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "ByteArray"),
            bootstrap.byteArrayProto);
        // K14, D52: the class protocol, nameable to extend it
        // (`Behavior >> selector`).
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "Behavior"), bootstrap.behaviorProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "Class"), bootstrap.classProto);
        globals->setAttribute(rootCtx,
            proto::ProtoString::createSymbol(rootCtx, "Metaclass"), bootstrap.metaclassProto);

        // F6 v3 E2b: create the single live-registry GC root and pin it.
        //
        // This is the ONLY object ever handed to asyncRoots->add(). Every
        // other liveness need — transient actors and the permanent
        // prototypes/globals below — is expressed as an attribute of this
        // mutable ProtoObject, so the tracing collector reaches them all from
        // this one root. The pin is never released before ~Impl destroys the
        // whole root set.
        if (asyncRoots) {
            liveRegistry = bootstrap.objectProto->newChild(rootCtx, /*isMutable=*/true);
            asyncRoots->add(liveRegistry);
            // F6 v4 (2026-05-23): scheduling moved off `__ready__` into the
            // intrusive C++ ReadyStack. We initialise `__live_actors__` here
            // as an empty ProtoList; first-time enqueues CAS-append actors
            // to it so the tracing GC reaches them via the registry root.
            // `__ready__` is no longer used; left absent so a stray reader
            // (legacy code, tests) gets PROTO_NONE rather than a stale list.
            const_cast<proto::ProtoObject*>(liveRegistry)->setAttribute(
                rootCtx, bootstrap.sym.liveActors,
                rootCtx->newList()->asObject(rootCtx));
            // F6 v5: the new global task list (ProtoList of task ProtoObjects).
            // GC trivially reaches every in-flight task and transitively every
            // actor / future / args via this anchor. CAS-appended by senders,
            // CAS-popped (getSlice(1,n)) by workers — both O(log n) AVL.
            const_cast<proto::ProtoObject*>(liveRegistry)->setAttribute(
                rootCtx, bootstrap.sym.tasks,
                rootCtx->newList()->asObject(rootCtx));
            // Every pending timer's Future, keyed by entry id (TimerService):
            // one structure for all timers, never a root per timer.
            const_cast<proto::ProtoObject*>(liveRegistry)->setAttribute(
                rootCtx, bootstrap.sym.timers,
                rootCtx->newSparseList()->asObject(rootCtx));
        }

        // F6 v3 E2: anchor the runtime-wide GC roots in the live registry.
        //
        // protoCore's tracing GC marks from a fixed set of roots: the
        // built-in `space->*Prototype` slots, registered ProtoRootSets, and
        // live thread contexts. protoST builds its own Smalltalk prototype
        // tree (objectProto, actorProto, futureProto, numberProto, ...) as
        // children of the protoCore prototypes, and a `globals` namespace
        // holding every user-declared class. bootstrapPrototypes re-points a
        // FEW protoCore slots at protoST protos (smallInteger, string, ...),
        // so those are transitively rooted — but `objectProto`, `numberProto`,
        // `symbolProto`, `blockProto`, `actorProto`, `futureProto` and
        // `globals` are reachable from NO root. Tracing runs parent→reference,
        // never parent→child, so a protoCore prototype does not keep its
        // protoST child alive.
        //
        // As long as GC never ran (it is deferred until allocation pressure
        // builds) this was invisible. Once a deep workload triggers a cycle,
        // the collector reclaims these unrooted prototypes and the method
        // bindings installed on them — observed as spurious `doesNotUnderstand`
        // (e.g. `+` on an integer, `linkTo:`/`compute` on an actor) after the
        // first GC cycle. Adding them to the live registry for the runtime's
        // whole lifetime closes that gap. These entries are never removed —
        // they are live for exactly as long as the runtime is.
        if (liveRegistry) {
            auto pinPermanent = [this](const proto::ProtoObject* o) {
                if (o && o != PROTO_NONE) {
                    const_cast<proto::ProtoObject*>(liveRegistry)
                        ->setAttribute(rootCtx, ptrRegistryKey(rootCtx, o), o);
                }
            };
            pinPermanent(globals);
            pinPermanent(bootstrap.objectProto);
            pinPermanent(bootstrap.numberProto);
            pinPermanent(bootstrap.smallIntegerProto);
            pinPermanent(bootstrap.largeIntegerProto);
            pinPermanent(bootstrap.floatProto);
            pinPermanent(bootstrap.booleanProto);
            pinPermanent(bootstrap.stringProto);
            pinPermanent(bootstrap.symbolProto);
            pinPermanent(bootstrap.byteArrayProto);
            pinPermanent(bootstrap.blockProto);
            pinPermanent(bootstrap.actorProto);
            pinPermanent(bootstrap.futureProto);
            pinPermanent(bootstrap.nilProto);
            // Track 1 slice 2 (EXC-a): the exception prototypes carry the
            // signal / on:do: / return: bindings — pin them for the runtime's
            // whole lifetime, exactly like the other built-in classes.
            pinPermanent(bootstrap.exceptionProto);
            pinPermanent(bootstrap.errorProto);
            pinPermanent(bootstrap.warningProto);
            // MNT-b2 (D3 / D8): the runtime-signalled Error subclasses carry
            // method bindings inherited from Error — pin them for the
            // runtime's whole lifetime, like every other built-in class.
            pinPermanent(bootstrap.messageNotUnderstoodProto);
            pinPermanent(bootstrap.blockCannotReturnProto);
            pinPermanent(bootstrap.nonBooleanReceiverProto);
            // Not a class: the prototype of de-optimisation forwards, which
            // only the engine creates and recognises.
            pinPermanent(bootstrap.deoptForwardProto);
            pinPermanent(bootstrap.closureTemplate);
            pinPermanent(bootstrap.arrayTemplate);
            pinPermanent(bootstrap.associationTemplate);
            pinPermanent(bootstrap.valueSequenceTemplate);
            pinPermanent(bootstrap.valueMapTemplate);
            pinPermanent(bootstrap.valueSetTemplate);
            // Track 2 slice a (COL-a): the collection prototypes carry the
            // iteration protocol + Array base operations — pin them for the
            // runtime's whole lifetime, exactly like the other built-in classes.
            pinPermanent(bootstrap.collectionProto);
            pinPermanent(bootstrap.sequenceableCollectionProto);
            pinPermanent(bootstrap.hashedCollectionProto);
            pinPermanent(bootstrap.arrayProto);
            // Track 2 slice b (COL-b): the growable sequenceable collection.
            pinPermanent(bootstrap.orderedCollectionProto);
            // Track 2 slice e (COL-e): the lazy `Interval` carries its base
            // operations and `Number>>to:` builds instances — pin it for the
            // runtime's whole lifetime, like every other built-in class.
            pinPermanent(bootstrap.intervalProto);
            // Track 2 slice c (COL-c): the hashed collections — Set / Bag carry
            // their base operations; pin them for the runtime's whole lifetime.
            pinPermanent(bootstrap.setProto);
            pinPermanent(bootstrap.bagProto);
            // Track 2 slice d (COL-d): the Dictionary carries its base
            // operations, Association the key->value accessors — pin both for
            // the runtime's whole lifetime, like every other built-in class.
            pinPermanent(bootstrap.dictionaryProto);
            pinPermanent(bootstrap.associationProto);
            // Explicit state II: the value collections carry their update
            // protocol, like every other built-in class.
            pinPermanent(bootstrap.valueSequenceProto);
            pinPermanent(bootstrap.valueMapProto);
            pinPermanent(bootstrap.valueSetProto);
        }
    }

    ~Impl() {
        if (asyncRoots) {
            space.destroyRootSet(asyncRoots);
            asyncRoots = nullptr;
        }
    }
};

// F6 v2 T2: trampoline entered by the managed worker ProtoThread. protoCore
// gives this thread its own root ProtoContext chain (passed as the first
// argument). We decode the STRuntime* from args[0] (an ExternalPointer that
// the constructor wrapped this pointer into) and delegate to workerLoop().
static const proto::ProtoObject* st_worker_main(
    proto::ProtoContext* ctx,
    const proto::ProtoObject* /*self*/,
    const proto::ParentLink* /*parentLink*/,
    const proto::ProtoArguments* args,
    const proto::ProtoKeywordArguments* /*kwargs*/) {
    if (!args || args->getSize(ctx) < 1) return PROTO_NONE;
    const proto::ProtoObject* first = args->getAt(ctx, 0);
    const proto::ProtoExternalPointer* ep =
        first ? first->asExternalPointer(ctx) : nullptr;
    if (!ep) return PROTO_NONE;
    STRuntime* rt = static_cast<STRuntime*>(ep->getPointer(ctx));
    if (!rt) return PROTO_NONE;
    rt->workerLoop(ctx);
    return PROTO_NONE;
}

STRuntime::STRuntime() : impl_(std::make_unique<Impl>()) {
    configureHeap(impl_->space);
    construct();
}

// A runtime in the host's space (see STRuntime.h): the host's heap policy,
// its out-of-memory callback, its primitive prototype slots and its resolution
// chain stay; protoST adds its provider to the chain.
STRuntime::STRuntime(proto::ProtoSpace& hostSpace) : impl_(std::make_unique<Impl>(hostSpace)) {
    construct();
}

bool STRuntime::ownsSpace() const { return impl_->ownsSpace(); }

void STRuntime::construct() {
    // S6: associate this runtime with its ProtoSpace, in two steps
    // (STModuleProvider.h). First the space's entry is reserved: a primitive
    // finds its runtime by its context's space (primitives.h, runtimeOf), so
    // a space hosts one protoST runtime and a second one is refused here,
    // before anything is installed in the space. Until it is published below,
    // only this thread, inside `constructing`, finds the runtime, which its
    // kernel loading needs; every other thread finds nothing, so none reaches
    // a runtime whose primitives, provider or kernel are not in place. The
    // entry is removed again if construction fails, since the destructor will
    // not run.
    //
    // K1: the runtime's own module provider, numbered by the runtime's serial,
    // is handed to protoCore's ProviderRegistry, which keeps it for the life
    // of the process, only once the space is reserved, so a refused runtime
    // leaves no provider behind; a construction that fails later retires it,
    // as the destructor would. The registry entry gets the provider when the
    // runtime is published, by which time protoCore owns it.
    //
    // F5 v2, K1: first, once per process, the dispatcher foreign callers reach
    // as `provider:st`. protoCore's ProviderRegistry files a provider under the
    // GUID it answers when it is registered, and the dispatcher answers the
    // sole live runtime's GUID: registered after this runtime, it would take
    // the place of the runtime's own provider under that GUID. Registered
    // before any runtime, it answers a GUID no other call ever answers.
    static std::once_flag s_dispatcherRegistered;
    std::call_once(s_dispatcherRegistered, []() {
        proto::ProviderRegistry::instance().registerProvider(
            std::make_unique<STDispatchProvider>());
    });
    ConstructingSTRuntimeScope constructing(this);
    auto ownProvider = std::make_unique<STModuleProvider>(serial());
    impl_->moduleProvider = ownProvider.get();
    reserveSTRuntime(&impl_->space, this);
    struct RegistrationGuard {
        const proto::ProtoSpace* space;
        STRuntime* rt;
        STModuleProvider* provider = nullptr;   // set once protoCore owns it
        bool committed = false;
        ~RegistrationGuard() {
            if (committed) return;
            if (provider) provider->retire();
            unregisterSTRuntime(space, rt);
        }
    } registration{&impl_->space, this};
    proto::ProviderRegistry::instance().registerProvider(std::move(ownProvider));
    registration.provider = impl_->moduleProvider;

    installIntPrimitives(*this);
    installMathPrimitives(*this);
    installFractionPrimitives(*this);
    installTimePrimitives(*this);
    installBoolPrimitives(*this);
    installStringPrimitives(*this);
    installBlockPrimitives(*this);
    installDebuggerPrimitives(*this);
    installObjectPrimitives(*this);
    installFuturePrimitives(*this);
    installAtomPrimitives(*this);
    installScopedValuePrimitives(*this);
    installStatePrimitives(*this);
    installExceptionPrimitives(*this);
    installIoPrimitives(*this);
    installBytesPrimitives(*this);
    installBinaryFilePrimitives(*this);
    installMessagePackPrimitives(*this);
    installTimerPrimitives(*this);
    installCollectionPrimitives(*this);
    // After the collection primitives: the value collections bind their own
    // protocol and asValueSequence on Collection (value_collection_prims.cpp).
    installValueCollectionPrimitives(*this);
    installImportGlobal(*this);
    installWorkerPoolGlobal(*this);
    // The entry another runtime sends Smalltalk messages through
    // (modules/STForeignSend.h): a protoCore method on Object.
    installForeignSendEntry(*this);

    // The timer service; its thread starts with the first timer.
    impl_->timers = std::make_unique<TimerService>(
        *this, impl_->liveRegistry, impl_->bootstrap.sym.timers);


    // Set the resolution chain on this space: protoST's source provider only,
    // named by its GUID so the cache entries of this runtime's imports are
    // its own (K1). In a host's space the host's chain stays, and protoST's
    // provider is added to it.
    const std::string ownSpec = impl_->moduleProvider->chainSpec();
    if (!impl_->ownsSpace()) {
        addModuleProviderToChain(ownSpec);
    } else {
        auto* ctx = impl_->rootCtx;
        auto* chain = ctx->newList();
        chain = chain->appendLast(
            ctx, ctx->fromUTF8String(ownSpec.c_str()));
        impl_->space.setResolutionChain(chain->asObject(ctx));
    }

    // S37: the classes built in C++ so far (Object, Error, Collection, ...)
    // end a class chain the compiler knows: they declare no variable a method
    // could name. A method of a class whose chain reaches anything else the
    // compiler has not seen resolves its unknown names when installed.
    publishNativeClasses();

    // The protocol written in protoST itself. Loaded before the worker pool
    // starts, so a broken kernel file fails construction with no thread left
    // to join.
    loadKernel();

    // F6 v2 T7: spawn N managed worker ProtoThreads that drain the scheduler
    // queue in parallel with the foreground (Future>>wait) drain. Each worker
    // gets its own root ProtoContext from protoCore.
    //
    // Pool sizing:
    //   * default = std::thread::hardware_concurrency() (clamped to >=2 when
    //     the runtime cannot determine it, which would defeat the purpose of
    //     having a pool at all),
    //   * overridable via the PROTOST_WORKERS environment variable (>=1) for
    //     tests + benchmarking,
    //   * capped at 8 to keep the per-runtime resource footprint bounded.
    //
    // The first argument passed to st_worker_main is an ExternalPointer
    // wrapping `this`; the trampoline decodes it and delegates to
    // workerLoop(). If newThread returns nullptr (e.g. resource exhaustion)
    // we silently skip that slot — the remaining workers (and the main-thread
    // Future>>wait drain) keep correctness intact, the pool just runs with
    // fewer effective workers.
    {
        auto* ctx = impl_->rootCtx;
        unsigned numWorkers = std::thread::hardware_concurrency();
        if (numWorkers == 0) numWorkers = 2;
        if (const char* env = std::getenv("PROTOST_WORKERS")) {
            try {
                int parsed = std::stoi(env);
                if (parsed >= 1) numWorkers = static_cast<unsigned>(parsed);
            } catch (...) {
                // Malformed env var: keep the hardware-derived default rather
                // than refusing to start; logging would be the only thing we
                // could do here and STRuntime construction is meant to be
                // silent.
            }
        }
        if (numWorkers > 8u) numWorkers = 8u;

        impl_->baseWorkers = numWorkers;
        // Published now: the workers are the first code on another thread
        // that needs the runtime, and everything else is in place.
        publishSTRuntime(&impl_->space, this, impl_->moduleProvider);
        for (unsigned i = 0; i < numWorkers; ++i) spawnWorker(ctx);
    }
    registration.committed = true;
}

// Starts one more pool worker. Called at construction and by
// enterBlockingIO; the allocation runs on the caller's context. Creating a
// thread from a worker needs protoCore 2.6.1: before it, newThread left
// space->mainContext on its temporary context and the main program's
// variables stopped being scanned.
bool STRuntime::spawnWorker(proto::ProtoContext* ctx) {
    size_t index;
    {
        std::lock_guard<std::mutex> lock(impl_->workersMutex);
        if (impl_->shutdown.load(std::memory_order_acquire)) return false;
        index = impl_->workers.size() + impl_->spawning++;
        impl_->poolSize.store(impl_->workers.size() + impl_->spawning, std::memory_order_seq_cst);
    }
    // The reserved slot is released on every exit, an exception included
    // (an allocation below can throw): registered when the thread exists,
    // given back otherwise.
    struct Reservation {
        STRuntime& rt; Impl& impl; const proto::ProtoThread* thread = nullptr;
        ~Reservation() {
            {
                std::lock_guard<std::mutex> lock(impl.workersMutex);
                // Registered even when shutdown began meanwhile: the destructor
                // waits for `spawning` to drain and joins every registered worker.
                if (thread) impl.workers.push_back(thread);
                --impl.spawning;
                impl.poolSize.store(impl.workers.size() + impl.spawning, std::memory_order_seq_cst);
                // S40: a pool that cannot grow has its ceiling here.
                if (!thread) impl.poolCannotGrow.store(true, std::memory_order_seq_cst);
            }
            // S43: the pool's size or ceiling changed (deadlockPossible).
            rt.wakeCappedIfJudgeable();
        }
    } reservation{*this, *impl_};
    const proto::ProtoList* argsForThread = ctx->newList();
    argsForThread = argsForThread->appendLast(
        ctx, ctx->fromExternalPointer(this, nullptr));
    std::string nameStr = "protoST-worker-" + std::to_string(index);
    const proto::ProtoString* threadName =
        proto::ProtoString::createSymbol(ctx, nameStr.c_str());
    reservation.thread = impl_->space.newThread(
        ctx, threadName, st_worker_main, argsForThread, nullptr);
    return reservation.thread != nullptr;
}

namespace { thread_local const STRuntime* t_workerOf = nullptr; }

bool STRuntime::enterBlockingIO(proto::ProtoContext* ctx) {
    if (t_workerOf != this) return false;
    const int blocked = impl_->blockedInIO.fetch_add(1, std::memory_order_acq_rel) + 1;
    const size_t total = impl_->poolSize.load(std::memory_order_acquire);
    // Fewer free workers than configured: add one. `blocked` can exceed
    // `total` only transiently (a worker being registered), and then no
    // worker is free.
    const size_t free = static_cast<size_t>(blocked) >= total ? 0 : total - static_cast<size_t>(blocked);
    if (total < kMaxWorkers && free < impl_->baseWorkers) {
        try {
            spawnWorker(ctx);
        } catch (...) {
            impl_->blockedInIO.fetch_sub(1, std::memory_order_acq_rel);
            throw;
        }
    }
    return true;
}

bool STRuntime::isWorkerThread() const { return t_workerOf == this; }

void STRuntime::leaveBlockingIO() {
    impl_->blockedInIO.fetch_sub(1, std::memory_order_acq_rel);
}

namespace {
// S40: the quiescence word (Impl::quiesce): epoch << kConfirmBits | confirmations.
constexpr unsigned kConfirmBits = 20;
constexpr std::uint64_t kConfirmMask = (std::uint64_t{1} << kConfirmBits) - 1;
// The epoch this thread last confirmed, per runtime.
thread_local const STRuntime* t_confirmedFor = nullptr;
thread_local std::uint64_t t_confirmedEpoch = ~std::uint64_t{0};
// Tasks this thread is running (runOneTask) and not waiting inside.
thread_local int t_runningTasks = 0;
// Identity of this thread for programThread.
thread_local char t_threadMarker = 0;
// S43: this thread's park slot, per runtime (beginCappedPark).
thread_local const STRuntime* t_parkSlotFor = nullptr;
thread_local int t_parkSlot = -1;
}

// Ends the current epoch: the confirmations gathered so far no longer count.
static void bumpEpoch(std::atomic<std::uint64_t>& q) {
    std::uint64_t w = q.load(std::memory_order_seq_cst);
    while (!q.compare_exchange_weak(w, ((w >> kConfirmBits) + 1) << kConfirmBits,
                                    std::memory_order_seq_cst)) {}
}

void STRuntime::noteProgress() {
    // Only while some thread is capped: before that no confirmation exists,
    // and a thread entering the capped state ends the epoch itself.
    if (impl_->cappedThreads.load(std::memory_order_seq_cst) > 0) {
        bumpEpoch(impl_->quiesce);
        wakeCappedIfJudgeable();
    }
}

std::uint64_t STRuntime::quiescenceEpoch() const {
    return impl_->quiesce.load(std::memory_order_seq_cst) >> kConfirmBits;
}

bool STRuntime::enterCappedWait(proto::ProtoContext* ctx) {
    if (t_workerOf != this) return false;
    // The epoch ends before this thread counts as capped: whatever it did
    // before (a settle, a turn) is behind every confirmation that counts.
    bumpEpoch(impl_->quiesce);
    impl_->cappedThreads.fetch_add(1, std::memory_order_seq_cst);
    try {
        enterBlockingIO(ctx);
    } catch (...) {
        impl_->cappedThreads.fetch_sub(1, std::memory_order_seq_cst);
        throw;
    }
    // S43: this thread may complete the pool's capped state.
    wakeCappedIfJudgeable();
    return true;
}

void STRuntime::leaveCappedWait() {
    bumpEpoch(impl_->quiesce);
    leaveBlockingIO();
    const int left = impl_->cappedThreads.fetch_sub(1, std::memory_order_seq_cst) - 1;
    // S43: at shutdown the workers park on workerSem while a capped wait
    // remains (workerLoop); the last one to leave releases them all. Either
    // a worker reads the count after this decrement (and exits), or this
    // read of `shutdown` follows that worker's and the release reaches it.
    if (left == 0 && impl_->shutdown.load(std::memory_order_seq_cst))
        impl_->workerSem.release(static_cast<int>(
            impl_->poolSize.load(std::memory_order_seq_cst)));
}

bool STRuntime::deadlockPossible() const {
    // Sequentially consistent (S43): a thread that changes one of these
    // inputs reads the others after its change (wakeCappedIfJudgeable), so
    // the last change to them always sees the final state.
    const size_t total = impl_->poolSize.load(std::memory_order_seq_cst);
    const bool ceiling = total >= kMaxWorkers || impl_->poolCannotGrow.load(std::memory_order_seq_cst)
        || impl_->shutdown.load(std::memory_order_seq_cst);   // no worker is added at shutdown
    return ceiling && total > 0
        && static_cast<size_t>(impl_->cappedThreads.load(std::memory_order_seq_cst)) >= total;
}

std::string STRuntime::poolCeilingReason() const {
    const size_t total = impl_->poolSize.load(std::memory_order_acquire);
    const std::string n = std::to_string(total) + (total == 1 ? " worker" : " workers");
    if (impl_->shutdown.load(std::memory_order_acquire))
        return "the program is ending, so the pool (" + n + ") adds no worker";
    if (total >= kMaxWorkers)   // two growths racing can pass kMaxWorkers by one
        return "the pool has reached its maximum (" + n + ")";
    return "the pool has " + n + " and could not create another";
}

void STRuntime::noteForeignCaller() {
    impl_->foreignCaller.store(true, std::memory_order_seq_cst);
    noteProgress();
}

int STRuntime::pauseRunningTasks() {
    const int n = t_runningTasks;
    if (n > 0) {
        noteProgress();
        impl_->runningTasks.fetch_sub(n, std::memory_order_seq_cst);
        t_runningTasks = 0;
    }
    return n;
}

void STRuntime::resumeRunningTasks(int n) {
    if (n <= 0) return;
    impl_->runningTasks.fetch_add(n, std::memory_order_seq_cst);
    t_runningTasks = n;
}

bool STRuntime::confirmStuck(proto::ProtoContext* ctx, std::uint64_t epoch) {
    if (t_confirmedFor == this && t_confirmedEpoch == epoch) return false;
    std::uint64_t w = impl_->quiesce.load(std::memory_order_seq_cst);
    std::uint64_t count;
    for (;;) {
        if ((w >> kConfirmBits) != epoch) return false;      // something happened
        count = (w & kConfirmMask) + 1;
        if (impl_->quiesce.compare_exchange_weak(w, w + 1, std::memory_order_seq_cst)) break;
    }
    t_confirmedFor = this;
    t_confirmedEpoch = epoch;
    // Only the confirmation that completes the round goes on.
    const size_t total = impl_->poolSize.load(std::memory_order_seq_cst);
    if (count < total || !deadlockPossible()) return false;
    // Nothing outside the pool can still release a wait. Read in this order:
    // a timer stays pending until its settle task is queued, and a task
    // counts as running before it leaves the queue.
    if (impl_->foreignCaller.load(std::memory_order_seq_cst)) return false;
    if (!ownsSpace() || debugger().attached()) return false;
    // The program thread is parked in its wait, or only joins the workers
    // (shutdown).
    // A program thread released by a settle but not yet running is not
    // parked (mainReleasedFor; review R1-I1). A stale record for an earlier
    // future never matches a later one, except when the later future reuses
    // the earlier one's address, which only withholds the error.
    // It must also be blocked (mainBlocked, review R2-I1): a wait whose
    // future was already settled announces itself but runs on.
    const bool blocked = impl_->mainBlocked.load(std::memory_order_seq_cst);
    const proto::ProtoObject* waitingOn = impl_->mainWaitingOn.load(std::memory_order_seq_cst);
    const bool parked = blocked && waitingOn != nullptr
        && impl_->mainReleasedFor.load(std::memory_order_seq_cst) != waitingOn;
    if (!parked && !impl_->shutdown.load(std::memory_order_seq_cst)) return false;
    if (impl_->timers && impl_->timers->pendingCount(ctx) != 0) return false;
    if (impl_->queuedTasks.load(std::memory_order_seq_cst) > 0) return false;
    if (impl_->runningTasks.load(std::memory_order_seq_cst) > 0) return false;
    // Still the same round, complete: end it and signal.
    std::uint64_t expected = (epoch << kConfirmBits) | count;
    if (!impl_->quiesce.compare_exchange_strong(
            expected, (epoch + 1) << kConfirmBits, std::memory_order_seq_cst))
        return false;
    wakeCappedIfJudgeable();   // S43: the epoch ended; the others judge again
    return true;
}

STRuntime::CappedPark STRuntime::beginCappedPark(const proto::ProtoObject* awaited) {
    if (t_parkSlotFor != this) {
        t_parkSlotFor = this;
        t_parkSlot = impl_->parkSlotsUsed.fetch_add(1, std::memory_order_seq_cst);
    }
    CappedPark park;
    if (t_parkSlot < 0 || t_parkSlot >= Impl::kParkSlots) return park;   // no slot: poll
    Impl::ParkSlot& slot = impl_->parkSlots[t_parkSlot];
    slot.awaited.store(awaited, std::memory_order_seq_cst);
    impl_->parkedCapped.fetch_add(1, std::memory_order_seq_cst);
    // The Future's state is a protoCore attribute, not one of these atomics:
    // the fence orders this registration before the caller's re-read of it,
    // as the one in wakeCappedWaitersFor orders the settle's write before
    // that waker's read of the registrations.
    std::atomic_thread_fence(std::memory_order_seq_cst);
    park.rt = this;
    park.slot = t_parkSlot;
    park.word = slot.word.load(std::memory_order_seq_cst);
    return park;
}

void STRuntime::endCappedPark(proto::ProtoContext* ctx, CappedPark& park, bool sleep) {
    if (park.slot < 0) {
        // No slot (cannot happen within kMaxWorkers): the pre-S43 back-off.
        if (sleep) proto::ProtoThread::sleepFor(ctx, 200);
        return;
    }
    Impl::ParkSlot& slot = impl_->parkSlots[park.slot];
    if (sleep) {
        if (ctx && ctx->criticalSectionDepth > 0) {
            // A thread inside a critical section may not leave the quorum;
            // ProtoThread::sleepFor waits holding it (and says so once).
            proto::ProtoThread::sleepFor(ctx, 200);
        } else {
            // Off the stop-the-world quorum while it sleeps, as the worker's
            // idle wait on workerSem is; the caller pins what it still needs.
            proto::ProtoContext::UnmanagedScope unmanaged(ctx);
            slot.word.wait(park.word, std::memory_order_seq_cst);
        }
    }
    impl_->parkedCapped.fetch_sub(1, std::memory_order_seq_cst);
    slot.awaited.store(nullptr, std::memory_order_seq_cst);
    park.slot = -1;   // ended: the destructor has nothing to undo
}

// S46 test hook (PROTOST_TEST_HOLD_MAIN_PARK=1): holds the program thread
// just before it marks itself blocked until the program thread's park is the
// only event left: a deadlock verdict is possible, every worker has confirmed
// the current round (and so refused it, the program thread not being blocked
// yet) and every worker is registered for a park. It returns at once when the
// awaited Future has already released this thread. It counts events and
// never sleeps for a time; the caller is in an unmanaged region, so a
// collection does not wait for it.
void STRuntime::holdMainParkForTest() {
    for (;;) {
        const proto::ProtoObject* w = impl_->mainWaitingOn.load(std::memory_order_seq_cst);
        if (w == nullptr || impl_->mainReleasedFor.load(std::memory_order_seq_cst) == w) return;
        const std::uint64_t q = impl_->quiesce.load(std::memory_order_seq_cst);
        const std::size_t total = impl_->poolSize.load(std::memory_order_seq_cst);
        if (deadlockPossible() && (q & kConfirmMask) >= total
            && static_cast<std::size_t>(impl_->parkedCapped.load(std::memory_order_seq_cst)) >= total)
            return;
#if defined(__x86_64__) || defined(__i386__)
        __builtin_ia32_pause();
#endif
    }
}

int STRuntime::parkedCappedWaits() const {
    return impl_->parkedCapped.load(std::memory_order_seq_cst);
}

bool STRuntime::hasQueuedTasks() const {
    return impl_->queuedTasks.load(std::memory_order_seq_cst) > 0;
}

namespace {
// Wakes the parked slots that `match` selects (S43).
template <typename Slot, typename Match>
void wakeParkedSlots(std::atomic<int>& parked, std::atomic<int>& used,
                     Slot* slots, int max, Match match) {
    if (parked.load(std::memory_order_seq_cst) == 0) return;
    const int n = std::min(used.load(std::memory_order_seq_cst), max);
    for (int i = 0; i < n; ++i) {
        const proto::ProtoObject* a = slots[i].awaited.load(std::memory_order_seq_cst);
        if (a && match(a)) {
            slots[i].word.fetch_add(1, std::memory_order_seq_cst);
            slots[i].word.notify_one();
        }
    }
}
}

void STRuntime::wakeCappedWaitersFor(const proto::ProtoObject* future) {
    std::atomic_thread_fence(std::memory_order_seq_cst);   // see beginCappedPark
    wakeParkedSlots(impl_->parkedCapped, impl_->parkSlotsUsed, impl_->parkSlots,
                    Impl::kParkSlots, [future](const proto::ProtoObject* a) { return a == future; });
}

void STRuntime::wakeCappedIfJudgeable() {
    // A parked wait judges its chain again only when a verdict is possible
    // (its loop's condition): waking every parked wait on every epoch end
    // would be a wake storm while the chain unwinds, when settles are many and
    // no verdict is possible. A change that makes a verdict possible calls
    // this too, after the change, so the last change sees it.
    if (!deadlockPossible()) return;
    wakeParkedSlots(impl_->parkedCapped, impl_->parkSlotsUsed, impl_->parkSlots,
                    Impl::kParkSlots, [](const proto::ProtoObject*) { return true; });
}
// Forward-declared: defined down by workerLoop alongside the
// per-worker stats globals.
namespace { void printWorkerStatsAtExit(); }

namespace {
// S50: workers out of workerLoop and not yet joined, and the most of them at
// once during the last ~STRuntime (STRuntime::maxWorkersLeavingAtOnce).
std::atomic<int> g_workersLeaving{0};
std::atomic<int> g_maxWorkersLeaving{0};
}

int STRuntime::maxWorkersLeavingAtOnce() {
    return g_maxWorkersLeaving.load(std::memory_order_seq_cst);
}

STRuntime::~STRuntime() {
    // Errors raised by actors for sends nobody observed (see future_prims).
    reportUnobservedActorErrors();
    // Print per-worker drain/park stats if PROTOST_WORKER_STATS=1. Done
    // BEFORE joining the workers so a runtime that destructs without ever
    // shutting cleanly still emits something useful — even an empty table
    // is a signal that no worker ever entered drainOne.
    printWorkerStatsAtExit();
    // S45 (review I1): end a pause (WorkerPool stopProcessing) the program
    // left in place: nobody can start processing again, and the workers must
    // run the turns that a pending wait still needs before the join below
    // can return. A worker held in the pause gate is woken here (its
    // predicate also checks `shutdown`, but nothing notified pauseCV for
    // that), and from now on enqueueReady releases workerSem again; a
    // release it skipped while paused is covered by the release of one
    // permit per worker below, which follows this store.
    {
        std::lock_guard<std::mutex> lk(impl_->pauseMutex);
        impl_->processingPaused.store(false, std::memory_order_seq_cst);
    }
    impl_->pauseCV.notify_all();
    // F6 v2 T7: signal every worker to exit, then join them. workerLoop's
    // cv predicate checks `shutdown` before the queue, so a single
    // notify_all wakes the whole pool even if some workers were inside the
    // cv.wait predicate window. We then join each in turn on the main
    // thread's root context. join() is sequential but cheap because every
    // worker exits its loop in parallel as soon as it observes the flag.
    std::vector<const proto::ProtoThread*> pool;
    {
        // A worker being created elsewhere (enterBlockingIO) may be parked
        // for a collection; wait for it unmanaged, so that collection is not
        // held up by this thread.
        proto::ProtoContext::UnmanagedScope unmanaged(impl_->rootCtx);
        for (;;) {
            {
                // S40: the program thread stops acting here (it only joins);
                // the quiescence epoch ends before that is visible.
                bumpEpoch(impl_->quiesce);
                std::lock_guard<std::mutex> lock(impl_->workersMutex);
                impl_->shutdown.store(true, std::memory_order_seq_cst);
                if (impl_->spawning == 0) { pool = impl_->workers; break; }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    // S43: shutdown is the pool's ceiling for a verdict (deadlockPossible).
    wakeCappedIfJudgeable();
    if (!pool.empty()) {
        // F6 v4 (2026-05-23): wake every worker once. The new event-driven
        // workerLoop blocks on `workerSem.acquire()` when the queue is
        // empty; without a release here every blocked worker would sleep
        // forever and join() would deadlock. One release per worker —
        // each blocked worker wakes, observes `shutdown == true`, drains
        // any final pushes, and exits the loop.
        impl_->workerSem.release(static_cast<int>(pool.size()));
        // join() blocks this thread in pthread_join while a worker still
        // draining may request a collection and park. A thread blocked in the
        // kernel cannot reach a safepoint, so the join runs in a protoCore
        // unmanaged region: the thread is counted as parked for its duration
        // and the stop-the-world quorum does not wait for it (F6 v3 E5 found
        // the deadlock an unbracketed join causes). The region touches no
        // ProtoObject. It nests harmlessly if ProtoThread::join opens one too.
        //
        // S50: the workers leave one at a time. Each worker that is done
        // waits at the exit gate (workerLoop's LeaveInTurn); this loop lets
        // one go, takes the thread it names and joins it, so the next one
        // leaves only after the previous thread has ended. A thread's end
        // runs protoCore's teardown, whose young-generation submit takes a
        // process-wide spin lock: released together, up to 256 workers spun
        // on it, and under ThreadSanitizer on four CPUs that took longer than
        // the test's 900 s bound (CI 45420985532). Every worker of `pool`
        // reaches the gate exactly once, so the loop ends.
        {
            proto::ProtoContext::UnmanagedScope unmanaged(impl_->rootCtx);
            g_workersLeaving.store(0, std::memory_order_seq_cst);
            g_maxWorkersLeaving.store(0, std::memory_order_seq_cst);
            for (std::size_t i = 0; i < pool.size(); ++i) {
                impl_->exitSem.release();
                impl_->leftSem.acquire();
                const proto::ProtoThread* t =
                    impl_->leavingWorker.exchange(nullptr, std::memory_order_seq_cst);
                // newThread returns const ProtoThread*; join is non-const.
                const_cast<proto::ProtoThread*>(t)->join(impl_->rootCtx);
                g_workersLeaving.fetch_sub(1, std::memory_order_seq_cst);
            }
        }
        impl_->workers.clear();
    }

    // The timer thread, after the workers: until they are joined a worker can
    // still wait for a deadline (a wait nested in a block blocks its worker,
    // waitHelping), and no worker can schedule a timer once they are gone.
    // Pending timers are dropped here; the service never keeps the process
    // alive.
    if (impl_->timers) impl_->timers->stop(impl_->rootCtx);

    // S6: drop the space -> runtime association, so a late provider lookup
    // after destruction does not dereference a dead runtime. Done after the
    // workers are joined: none of them can still be importing.
    unregisterSTRuntime(&impl_->space, this);
    // K1: and retire this runtime's module provider, so no later import, by
    // a later runtime or a foreign caller, reaches a module of this one.
    if (impl_->moduleProvider) impl_->moduleProvider->retire();

    // F6 v3 C: clear the thread-local current-actor pointer if it still
    // refers to an actor of this (now-dying) runtime. Without this a stale
    // pointer from a worker thread that is being reused across STRuntime
    // instances could make a subsequent Future>>wait misfire FutureYield.
    // The main thread is the common case (each test constructs a fresh
    // STRuntime on the same thread); worker threads are freshly spawned
    // per runtime so their slots start clean anyway.
    if (currentActor() != nullptr) setCurrentActor(nullptr);
}

// F6 v6 (2026-05-23 night): per-worker stats for the scaling
// investigation. PROTOST_WORKER_STATS=1 makes workerLoop count its
// drainOne hits and parks; the destructor prints the per-worker
// totals. Lets us see whether the pool is actually parallelising —
// if one worker drains 90 % of the work while the others sit idle,
// it's a scheduling-fairness problem, not a throughput-of-one
// problem.
//
// 16 slots is bigger than any current worker count. Atomic adds
// (relaxed: we only print after join). Each workerLoop captures its
// slot once via a fetch_add on `nextWorkerStatsId`.
namespace {
constexpr int kMaxWorkerStatsSlots = 16;
std::atomic<long long> g_drainHits[kMaxWorkerStatsSlots]   = {};
std::atomic<long long> g_parkCount[kMaxWorkerStatsSlots]   = {};
std::atomic<int>       g_nextWorkerStatsId{0};
thread_local int       t_workerStatsId = -1;
// S43: idle rounds of waits at the helping cap (STRuntime::noteCappedIdleRound).
std::atomic<long long> g_cappedIdleRounds{0};

void printWorkerStatsAtExit() {
    if (!std::getenv("PROTOST_WORKER_STATS")) return;
    std::fprintf(stderr, "[worker-stats] capped idle rounds %lld\n",
                 g_cappedIdleRounds.load(std::memory_order_relaxed));
    bool any = false;
    for (int i = 0; i < kMaxWorkerStatsSlots; ++i) {
        long long d = g_drainHits[i].load();
        long long p = g_parkCount[i].load();
        if (d || p) {
            if (!any) {
                std::fprintf(stderr, "[worker-stats] id drains parks\n");
                any = true;
            }
            std::fprintf(stderr, "[worker-stats]  %d %lld %lld\n", i, d, p);
        }
    }
}
} // anon

void STRuntime::noteCappedIdleRound() {
    g_cappedIdleRounds.fetch_add(1, std::memory_order_relaxed);
}

void STRuntime::workerLoop(proto::ProtoContext* ctx) {
    // F6 v4 (2026-05-23): event-driven worker pool. Workers loop draining
    // the ready stack until empty, then block on the semaphore until a
    // sender wakes them with `workerSem.release()`. No poll, no sleep
    // backoff, no fixed-latency floor. An idle worker consumes zero CPU;
    // a wake-up takes one context-switch (~3 us) instead of the previous
    // 1-16 ms sleep.
    //
    // GC safety: every blocking wait here (the pause gate and the idle
    // semaphore) runs in a protoCore unmanaged region on this worker's own
    // context, so a blocked worker counts as parked and never stalls a
    // stop-the-world phase. The region is opened before any std::mutex is
    // taken, so the lock is released before returnFromUnmanaged can park.
    //
    // Shutdown: ~STRuntime sets `shutdown` then issues one `release()`
    // per worker so every blocked worker wakes, observes the flag, drains
    // whatever is left, and exits.
    t_workerOf = this;
    // S50: however this function is left, the thread waits at the exit gate
    // until ~STRuntime lets it go, then names itself for its join (see the
    // destructor). The wait is unmanaged: a collection does not wait for it.
    struct LeaveInTurn {
        Impl& impl;
        proto::ProtoContext* ctx;
        ~LeaveInTurn() {
            const proto::ProtoThread* self = proto::ProtoThread::getCurrentThread(ctx);
            proto::ProtoContext::UnmanagedScope unmanaged(ctx);
            impl.exitSem.acquire();
            const int leaving = g_workersLeaving.fetch_add(1, std::memory_order_seq_cst) + 1;
            int most = g_maxWorkersLeaving.load(std::memory_order_seq_cst);
            while (leaving > most
                   && !g_maxWorkersLeaving.compare_exchange_weak(most, leaving, std::memory_order_seq_cst)) {}
            impl.leavingWorker.store(self, std::memory_order_seq_cst);
            impl.leftSem.release();
        }
    } leaveInTurn{*impl_, ctx};
    if (t_workerStatsId < 0) {
        t_workerStatsId = g_nextWorkerStatsId.fetch_add(
            1, std::memory_order_relaxed) % kMaxWorkerStatsSlots;
    }
    const int wid = t_workerStatsId;
    // The name the debugger shows for this thread, when it runs script code.
    DebuggerRuntime::setThreadBaseName("worker " + std::to_string(wid + 1));
    while (true) {
        // F6 v6 (2026-05-23 night): pool-pause gate. When
        // STRuntime::stopProcessing has flipped `processingPaused`, no
        // worker should start a new drain — that is what makes the
        // "load everything then measure pure drain" benchmark pattern
        // possible. We park on pauseCV (NOT workerSem) so the
        // semaphore wake path stays untouched: senders during a pause
        // accumulate permits as usual, and startProcessing's
        // notify_all releases everyone in one shot.
        //
        // The check is one relaxed-ish atomic load on the common (no
        // pause) path, then the slow path on a hit. A paused worker waits in
        // an unmanaged region, so it counts as parked for any concurrent
        // stop-the-world phase; the predicate reads atomics only.
        if (impl_->processingPaused.load(std::memory_order_acquire) &&
            !impl_->shutdown.load(std::memory_order_acquire)) {
            proto::ProtoContext::UnmanagedScope unmanaged(ctx);
            std::unique_lock<std::mutex> lk(impl_->pauseMutex);
            impl_->pauseCV.wait(lk, [&]{
                return !impl_->processingPaused.load(
                           std::memory_order_acquire)
                    || impl_->shutdown.load(std::memory_order_acquire);
            });
        }

        // Drain everything currently in the queue.
        while (drainOneReporting(*this, ctx)) {
            g_drainHits[wid].fetch_add(1, std::memory_order_relaxed);
        }

        if (impl_->shutdown.load(std::memory_order_acquire)) {
            // Final drain in case a sender pushed after our last pop.
            while (drainOneReporting(*this, ctx)) {
                g_drainHits[wid].fetch_add(1, std::memory_order_relaxed);
            }
            // S40: a worker in a wait at the helping cap runs no actor turn
            // itself, so while one is, the others keep running the turns its
            // wait needs; otherwise it never returns and the join below
            // waits for ever. A wait that can never end is still reported
            // (confirmStuck counts shutdown as the pool's ceiling and the
            // program thread as parked).
            // S43: the worker parks on workerSem meanwhile, as an idle
            // worker does: an enqueue releases it, and so does the last
            // leaveCappedWait (it reads `shutdown` after its decrement, and
            // this loop reads the count after reading `shutdown`).
            // Review M4: this loop also uses up spare permits, the
            // destructor's one-per-worker release included, so while a
            // capped wait remains the workers are released only by an
            // enqueue or by that last leaveCappedWait, which releases
            // poolSize permits. It cannot miss them: this thread's load of
            // `shutdown` saw the destructor's seq_cst store, and its seq_cst
            // read of the count follows; if that read sees the count above
            // zero, it precedes the leaver's decrement in the single total
            // order, so the leaver's later seq_cst read of `shutdown` sees
            // true and releases.
            while (impl_->cappedThreads.load(std::memory_order_seq_cst) > 0) {
                if (drainOneReporting(*this, ctx)) {
                    g_drainHits[wid].fetch_add(1, std::memory_order_relaxed);
                    continue;
                }
                proto::ProtoContext::UnmanagedScope unmanaged(ctx);
                impl_->workerSem.acquire();
            }
            return;
        }

        // Spin briefly before parking. Workloads like mt100a hammer 1
        // SEND per msg from a single main thread; each SEND wakes a
        // worker that drains 1 msg, finds the mailbox empty, and parks
        // again — paying a full futex park/wake cycle (~ 10-15 µs) per
        // message. Spinning a couple of microseconds checking the ready
        // stack lets us catch the next SEND in-flight and skip the
        // futex entirely. On a CPU-bound workload that is genuinely
        // idle this costs a handful of µs before we park anyway.
        //
        // 256 PAUSE iterations ~ 250-500 ns on Zen2; 8 outer rounds ~
        // 2-4 µs total spin budget. drainOne does CAS pop on the ready
        // stack (cheap), so the inner cost is just the failed pop.
        bool gotWork = false;
        for (int outer = 0; outer < 8 && !gotWork; ++outer) {
            for (int inner = 0; inner < 256; ++inner) {
#if defined(__x86_64__) || defined(__i386__)
                __builtin_ia32_pause();
#elif defined(_M_X64) || defined(_M_IX86)
                _mm_pause();
#endif
            }
            if (drainOneReporting(*this, ctx)) {
                g_drainHits[wid].fetch_add(1, std::memory_order_relaxed);
                gotWork = true;
            }
        }
        if (gotWork) continue;  // back to the drain-all loop

        // Queue empty — block on the semaphore. A sender's release() or
        // a shutdown release will wake us.
        //
        // Quiescent point: no engine frame is live and no TransientPin is
        // held on this thread, so every live cell this worker allocated is
        // reachable from a real root. This is where a worker submits its
        // young generation (safepoint() does so past the per-context
        // threshold), before sleeping, so its garbage can be reclaimed while
        // it is idle. The wait itself is an unmanaged region.
        ctx->safepoint();
        g_parkCount[wid].fetch_add(1, std::memory_order_relaxed);
        {
            proto::ProtoContext::UnmanagedScope unmanaged(ctx);
            impl_->workerSem.acquire();
        }
    }
}

// F6 v6 (2026-05-23 night): pool-pause public API. See the header for
// the contract and the workerLoop gate above for the consumer side.
//
// stopProcessing only sets the flag — workers in flight finish their
// current drainOne. For the intended benchmark pattern that is fine:
// the caller pauses BEFORE any work is loaded, so there is nothing to
// drain at the moment of the flip.
void STRuntime::stopProcessing() {
    impl_->processingPaused.store(true, std::memory_order_release);
}

void STRuntime::startProcessing() {
    {
        std::unique_lock<std::mutex> lk(impl_->pauseMutex);
        impl_->processingPaused.store(false, std::memory_order_release);
    }
    impl_->pauseCV.notify_all();
    // F6 v6 (2026-05-23 night): release one workerSem permit per worker
    // to cover the case where a worker had already parked on
    // workerSem.acquire() BEFORE stopProcessing was called (its queue
    // was empty at the time). Schedules issued during the pause skip
    // the release entirely (see enqueueReady) — without these makeup
    // permits, such a worker would stay parked despite the queue now
    // being full.
    for (size_t i = 0; i < impl_->workers.size(); ++i) {
        impl_->workerSem.release();
    }
}

bool STRuntime::isProcessingPaused() const {
    return impl_->processingPaused.load(std::memory_order_acquire);
}

bool STRuntime::isOwnerThread() const {
    return std::this_thread::get_id() == impl_->ownerThread;
}

proto::ProtoSpace*   STRuntime::space()         const { return &impl_->space; }
proto::ProtoContext* STRuntime::rootCtx()       const { return impl_->rootCtx; }
proto::ProtoRootSet* STRuntime::asyncRootSet()  const { return impl_->asyncRoots; }
std::uint64_t STRuntime::nextSerial() noexcept {
    static std::atomic<std::uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

constinit thread_local BlockCodeCacheEntry t_blockCodeCache[kBlockCodeCacheSize] = {};

namespace detail {
std::atomic<std::uint64_t> g_sharedCodeCellsFinalized{0};
} // namespace detail

// Stamp the method's body (and its blocks) with the identity of the class it
// is installed on, for `super` (BytecodeModule::definingClassId). The class
// gets its `__class_id__`, a process-unique integer, on its first install;
// `addBehavior:` copies it to the rebuilt class, which stands for the same
// class. A method object without bytecode (a primitive) is left alone.
void stampDefiningClass(STRuntime& rt, proto::ProtoContext* ctx,
                        const proto::ProtoObject* cls,
                        const proto::ProtoObject* methodObj) {
    const BytecodeModule* code =
        blockCodeOf(ctx, methodObj->getOwnAttributeDirect(ctx, rt.bootstrap().sym.bcPtr));
    if (!code) return;
    static std::atomic<std::int64_t> nextClassId{1};
    const proto::ProtoString* idKey = rt.bootstrap().sym.classId;
    std::int64_t id = 0;
    const proto::ProtoObject* idObj = cls->getOwnAttributeDirect(ctx, idKey);
    if (idObj && idObj != PROTO_NONE && idObj->isInteger(ctx)) {
        id = idObj->asLong(ctx);
    } else {
        id = nextClassId.fetch_add(1, std::memory_order_relaxed);
        cls->setAttribute(ctx, idKey, ctx->fromLong(id));
    }
    code->setDefiningClassId(id);
}

namespace {
// The finalizer of a cell made to be shared (blockCodeRefSlow).
void noteSharedCodeCellFinalized(void*) {
    detail::g_sharedCodeCellsFinalized.fetch_add(1, std::memory_order_relaxed);
}
} // namespace

const proto::ProtoObject* blockCodeRefSlow(STRuntime& rt, proto::ProtoContext* ctx,
                                           const BytecodeModule& module) {
    // Another runtime created closures over this module first and owns its
    // cache: this closure gets a cell of its own, rooted by the closure.
    if (module.hasCodeRef()) return blockCodeRef(ctx, &module);
    const proto::ProtoObject* cell = ctx->fromExternalPointer(
        const_cast<BytecodeModule*>(&module), &noteSharedCodeCellFinalized);
    TransientPin pin(ctx, cell);
    // Anchored in the runtime's single pinned root before another thread can
    // read it from the module, for as long as the runtime lives.
    rt.registryAdd(ctx, cell);
    if (module.publishCodeRef(rt.serial(), cell)) return cell;
    // Another thread published first.
    rt.registryRemove(ctx, cell);
    if (const proto::ProtoObject* published = module.codeRefFor(rt.serial())) return published;
    return cell;
}
const Bootstrap&     STRuntime::bootstrap()     const { return impl_->bootstrap; }
DebuggerRuntime&     STRuntime::debugger()            { return impl_->debugger; }
proto::ProtoObject*  STRuntime::globals()       const { return impl_->globals; }

// F6 v3 C: thread-local current-actor accessors. Implementation is a flat
// thread_local pointer (see anonymous namespace above); the STRuntime methods
// only proxy to it so callers can keep using the STRuntime handle they
// already have, without depending on a free function.
void STRuntime::setCurrentActor(const proto::ProtoObject* actor) {
    g_currentActor = actor;
}
const proto::ProtoObject* STRuntime::currentActor() const {
    return g_currentActor;
}

// D26: `ctx` is the calling thread's context. PUSH_CONST runs on every thread
// (main, actor workers, nested engines), and a heap literal — a string longer
// than six bytes, a Float, a large integer — is a fresh cell taken from the
// context's thread-local free list, which is not synchronised. Allocating on
// the main thread's root context from a worker handed the same cell to two
// threads and corrupted memory on every run.
//
// Lifetime: nothing materialised here is cached or shared by this function.
// Every call builds a new, immutable value owned by the caller's context; the
// engine pushes it straight onto the frame's operand stack, which the GC
// scans as a root, so there is no allocation or safepoint between creation
// and rooting. If the value later reaches another thread (a message argument,
// a stored instance variable) it does so through ordinary traced heap
// references. The shared results are all perpetual or rooted: interned
// symbols (never collected), the tagged nil/true/false/SmallInteger values
// (no cell) and the bootstrap unset marker (rooted by the runtime).
// The first code point of a UTF-8 string (a character literal's text).
static unsigned int decodeFirstCodepoint(const std::string& s) {
    if (s.empty()) return 0;
    const auto b0 = static_cast<unsigned char>(s[0]);
    auto cont = [&](size_t i) { return i < s.size() ? (static_cast<unsigned char>(s[i]) & 0x3Fu) : 0u; };
    if (b0 < 0x80) return b0;
    if ((b0 & 0xE0) == 0xC0) return ((b0 & 0x1Fu) << 6) | cont(1);
    if ((b0 & 0xF0) == 0xE0) return ((b0 & 0x0Fu) << 12) | (cont(1) << 6) | cont(2);
    return ((b0 & 0x07u) << 18) | (cont(1) << 12) | (cont(2) << 6) | cont(3);
}

const proto::ProtoObject*
STRuntime::materialize(proto::ProtoContext* ctx, const BytecodeModule& m,
                       size_t i) const {
    using K = BytecodeModule::ConstKind;
    switch (m.constKind(i)) {
        case K::Integer:
            return ctx->fromLong(m.constInteger(i));
        case K::Float:
            return ctx->fromDouble(m.constFloat(i));
        case K::LargeInteger:
            return ctx->fromString(m.constString(i).c_str(),
                                   static_cast<int>(m.constInteger(i)));
        case K::String:
            return makeString(ctx, m.constString(i));
        case K::Symbol: {
            // F6 v3 E5: a Smalltalk symbol literal (`#foo`) is interned as a
            // STRONG SYMBOL via createSymbol — eternal, recorded in
            // protoCore's process-wide symbol table, never GC-reclaimed. This matters because
            // these materialised symbols are used as attribute KEYS (notably
            // the selector argument of `__installMethod:as:`); an ordinary
            // heap ProtoString key would be reachable from no GC root once it
            // left the operand stack and could be reclaimed mid-program.
            // The module caches the interned symbol (constSym), so a literal
            // in a loop does not repeat the symbol-table lookup (a lock-free,
            // process-wide table) each time.
            return reinterpret_cast<const proto::ProtoObject*>(m.constSym(ctx, i));
        }
        case K::Char:
            // A character literal is a Character: protoCore's embedded
            // unicode-char value, decoded from the literal's UTF-8 text.
            return ctx->fromUnicodeChar(decodeFirstCodepoint(m.constString(i)));
        case K::Bytes:
            // A `#[...]` literal: a fresh ByteArray each time, as a string
            // literal is a fresh String. A ByteArray is immutable, so the
            // difference is visible only to ==.
            return makeBytes(ctx, m.constString(i));
        case K::UnsetMarker:
            // Call-form "this named arg was omitted by the caller" sentinel.
            // The method-decl prologue emits a PUSH_CONST of this kind so it
            // can `==`-compare each declared named slot against the marker
            // and substitute the declared default expression.
            return impl_->bootstrap.unsetMarker;
    }
    return PROTO_NONE;
}

const proto::ProtoObject*
STRuntime::runTopLevel(const BytecodeModule& m) {
    return runTopLevel(m, impl_->rootCtx);
}

// K20: run `body`, an embedder entry point, and when this call is the
// embedder boundary of a runtime that owns its space -- protoST's own context,
// no protoST code running on the thread -- replace a ProtoException leaving
// it with a self-contained STUncaughtError (include/protoST/STUncaughtError.h).
// The ProtoException pins its value in the runtime's space, and the embedder
// may destroy the runtime, and the space, before the exception is destroyed.
// The description is read here, while the space is alive, and the exception
// is thrown after the catch clause has ended, so the ProtoException (and its
// pin) is released first. Anywhere else the ProtoException leaves unchanged.
template <class Body>
const proto::ProtoObject* STRuntime::atEmbedderBoundary(proto::ProtoContext* ctx, Body&& body) {
    const bool boundary = ownsSpace() && ExecutionEngine::liveEnginesOnThisThread() == 0
        && EntryContext::isProtoSTContext(*this, ctx);
    // S40: a second thread outside the pool running protoST code could settle
    // any Future; the nested-wait deadlock is then never signalled.
    if (t_workerOf != this) {
        const void* expected = nullptr;
        if (!impl_->programThread.compare_exchange_strong(expected, &t_threadMarker)
            && expected != &t_threadMarker)
            noteForeignCaller();
    }
    if (!boundary) return body();
    std::string description, report, trace;
    std::vector<std::string> classNames;
    try {
        return body();
    } catch (const proto::ProtoException& e) {
        description = describeProtoException(ctx, e);
        report = describeUncaught(ctx, e);
        if (const auto* u = dynamic_cast<const UnhandledSTException*>(&e)) trace = u->trace();
        const proto::ProtoString* nameKey = bootstrap().sym.className;
        const proto::ProtoObject* v = e.value();
        // The classes of every ancestor in resolution order -- superclasses
        // and `uses:` mixins alike, the set `on: aClass do:` selects by
        // (HandlerStack.cpp matchesGuard), so isKindOf() answers as a
        // handler would (review round 3, R3-L2).
        // getParents answers an empty list for a value that is not an object.
        if (v && v != PROTO_NONE) {
            if (const proto::ProtoList* chain = v->getParents(ctx)) {
                TransientPin pinChain(ctx, reinterpret_cast<const proto::ProtoObject*>(chain));
                const proto::proto_ulong n = chain->getSize(ctx);
                for (proto::proto_ulong i = 0; i < n; ++i) {
                    const proto::ProtoObject* p = chain->getAt(ctx, listIndex(i));
                    if (!p || p == PROTO_NONE) continue;
                    const proto::ProtoObject* name = p->getOwnAttributeDirect(ctx, nameKey);
                    if (name && name != PROTO_NONE)
                        if (const proto::ProtoString* s = name->asString(ctx))
                            classNames.push_back(s->toStdString(ctx));
                }
            }
        }
    }
    throw STUncaughtError(std::move(description), std::move(report), std::move(trace),
                          std::move(classNames));
}

// The outermost entry point for a script, `-e` expression, REPL input or
// debuggee: runs the module's top level, then converts any control-flow
// signal that escapes it into a std::runtime_error. Nothing outside this run
// can own the frame such a signal targets, so reaching here is a bug and the
// callers report it like any other runtime fault.
const proto::ProtoObject*
STRuntime::runTopLevel(const BytecodeModule& m, proto::ProtoContext* ctx) {
    return atEmbedderBoundary(ctx, [&] { return runTopLevelEntry(m, ctx); });
}

const proto::ProtoObject*
STRuntime::runTopLevelEntry(const BytecodeModule& m, proto::ProtoContext* ctx) {
    // Track 1 slice 1: a NonLocalReturn that escapes the top-level engine has
    // no live home frame anywhere — the block's home method already returned
    // (a "dead home"). Convert it to a std::runtime_error so the REPL / `-e`
    // / script callers render it the same way as any other runtime fault.
    // A foreign exception no handler took leaves as the ProtoException the
    // module raised (UnhandledSTException::original), re-thrown after the
    // catch clause.
    // K18: a context that is not protoST's own (an embedder's, another
    // runtime's frame) is never run on directly; see EntryContext.
    EntryContext entry(*this, ctx);
    ctx = entry.ctx();
    std::exception_ptr foreignOriginal;
    try {
        return entry.leave(runModuleTopLevel(m, ctx));
    } catch (const UnhandledSTException& u) {
        if (!u.original()) throw;
        foreignOriginal = u.original();
    } catch (const NonLocalReturn&) {
        throw NativeError(kBlockCannotReturnText);
    } catch (const UnwindToHandler&) {
        // Track 1 slice 2 (EXC-a): an UnwindToHandler reached the top level
        // with no `on:do:` to catch it. A balanced `on:do:` always catches
        // its own id, so this is a bug (an exception handler ran but its
        // owning `on:do:` was already gone). Surface it as a runtime error.
        throw NativeError(
            "exception unwind: no matching on:do: handler activation");
    } catch (const RetrySignal&) {
        // EXC-b: a `retry` reached the top level with no `on:do:` to re-enter
        // — same bug class as a stray UnwindToHandler.
        throw NativeError(
            "exception retry: no matching on:do: handler activation");
    } catch (const NestingLimitUnwind&) {
        // S23: the on:do: that was to run its handler on the nesting limit's
        // Error is gone -- the same bug class as a stray UnwindToHandler.
        throw NativeError(
            "nesting limit unwind: no matching on:do: handler activation");
    } catch (const ResumeSignal&) {
        // EXC-b: a `resume:` escaped its `signal` loop — a bug; `signal`
        // always consumes the ResumeSignal for its own id.
        throw NativeError(
            "exception resume: no active signal to resume");
    }
    std::rethrow_exception(foreignOriginal);
}

// Runs a module's top level with no conversion of control-flow signals, so
// they propagate to the C++ caller. An imported module's top level runs here
// (D28): it executes nested inside the importer's frames — the importer's
// `on:do:` handlers are on this thread's handler stack and a handler block may
// belong to an importer method — so an UnwindToHandler, RetrySignal or
// NonLocalReturn thrown while it runs targets a frame outside the module and
// must reach it untouched. Converting it here, as runTopLevel does, turned
// the unwind into a new native error that the importer's handler then caught a
// second time.
//
// `ctx` is the calling thread's context (D26): every allocation below — the
// captured-locals dict, the live-registry entry, and every literal and object
// the module's code creates — comes from its thread-local allocator.
const proto::ProtoObject*
STRuntime::runModuleTopLevel(const BytecodeModule& m, proto::ProtoContext* ctx) {
    ExecutionEngine eng(*this);
    // F3: pre-allocate a mutable dict for module-level captured locals.
    // A mutable child of objectProto behaves as a per-name attribute store —
    // setAttribute mutates this object directly and getAttribute reads it back.
    // Block creation (F3-C5) will inherit this same dict so inner blocks can
    // observe and mutate top-level captured names.
    auto* capturedDict = const_cast<proto::ProtoObject*>(impl_->bootstrap.objectProto)
        ->newChild(ctx, /*isMutable=*/true);
    // F6 v3 E5: `capturedDict` is unrooted between this newChild and the
    // registryAdd below — and registryAdd itself allocates (ptrRegistryKey +
    // setAttribute) before `capturedDict` lands in liveRegistry. Pin it for
    // the brief pre-anchor window; once registryAdd returns, the liveRegistry
    // entry roots it and this pin is redundant but harmless.
    TransientPin pinCapturedDict(ctx, capturedDict);

    // F6 v3 E2b: anchor the module-level captured-locals dict in the live
    // registry for the whole top-level run.
    //
    // `capturedDict` holds every module-level variable — including, for the
    // cooperative-chain workloads, all N actor objects. While the top-level
    // script blocks in Future>>wait, the only C++-side reference to
    // `capturedDict` is this ExecutionEngine's `frames_` vector, which is a
    // plain std::vector the tracing GC cannot see. A GC cycle that fires
    // while the main thread is parked in `wait` (now reachable since the
    // GC-starvation deadlock is fixed) would otherwise reclaim `capturedDict`
    // and every actor/class hanging off it — observed as `doesNotUnderstand`
    // once the chain is deep enough to trigger a cycle mid-run. Adding it to
    // the live registry for the lifetime of runTopLevel closes that window;
    // the RAII guard below removes the entry on every exit path (exceptions
    // included).
    registryAdd(ctx, capturedDict);
    struct CapturedAnchorGuard {
        STRuntime* self;
        proto::ProtoContext* ctx;
        const proto::ProtoObject* dict;
        ~CapturedAnchorGuard() { self->registryRemove(ctx, dict); }
    } capturedAnchorGuard{this, ctx, capturedDict};

    return eng.runWithArgs(ctx, m, /*self=*/PROTO_NONE,
                           /*args=*/nullptr, /*argc=*/0, capturedDict);
}

// F6 v3 E2b: anchor `o` in the live registry so the tracing GC reaches it
// from the single pinned root. Idempotent — setAttribute with the same
// pointer-derived key simply overwrites. Serialized under schedMu, the same
// lock guarding readyQueue / scheduledSet, so concurrent schedule / drain
// callers never race on the registry. Callers MUST NOT already hold schedMu.
void STRuntime::registryAdd(proto::ProtoContext* ctx, const proto::ProtoObject* o) {
    if (!o || o == PROTO_NONE) return;
    // The registry is created with the runtime, before any caller can reach
    // here. Without it the object would be rooted by nothing, silently (the
    // shape of K15), so its absence is an error, not a no-op.
    if (!impl_->liveRegistry)
        throw std::logic_error("protoST: registryAdd before the live registry exists");
    // No lock: setAttribute on a mutable object is internally atomic
    // (protoCore's per-attribute shard CAS), so concurrent registryAdd /
    // registryRemove / enqueueReady calls on liveRegistry never corrupt it.
    // The key is a perennial symbol (ptrRegistryKey), so holding it across
    // setAttribute's allocation needs no pin. `o` is the object being
    // anchored — it is the caller's already-live value and gets permanently
    // rooted by the setAttribute itself.
    auto* key = ptrRegistryKey(ctx, o);
    const_cast<proto::ProtoObject*>(impl_->liveRegistry)
        ->setAttribute(ctx, key, o);
}

// F6 v3 E2b: drop `o` from the live registry. Balanced against registryAdd;
// safe to call for an object that was never added (removeAttribute of a
// missing key is a no-op). Callers MUST NOT already hold schedMu.
void STRuntime::registryRemove(proto::ProtoContext* ctx, const proto::ProtoObject* o) {
    if (!o || o == PROTO_NONE || !impl_->liveRegistry) return;
    // No lock — see registryAdd (per-attribute CAS makes this atomic).
    // removeAttribute allocates too (a new sparse-list node for the smaller
    // tree); the key is a perennial symbol, so it needs no pin.
    auto* key = ptrRegistryKey(ctx, o);
    const_cast<proto::ProtoObject*>(impl_->liveRegistry)
        ->removeAttribute(ctx, key);
}

// Anchor an actor in the live registry — only ever called for a genuinely
// suspended actor (finishDrain's parked path). Gated by the per-actor
// `__anchored__` flag so a repeated call is a cheap no-op. The expensive
// part (ptrRegistryKey building a hex-string key, then interning it) thus
// runs at most once per suspension, never on the common non-suspending
// message path — which is the whole point of the gate.
void STRuntime::anchorActor(proto::ProtoContext* ctx,
                            const proto::ProtoObject* actor) {
    if (!actor) return;
    const proto::ProtoObject* a =
        actor->getOwnAttributeDirect(ctx, impl_->bootstrap.sym.anchored);
    if (a == PROTO_TRUE) return;  // already anchored — no string built
    registryAdd(ctx, actor);
    const_cast<proto::ProtoObject*>(actor)->setAttribute(
        ctx, impl_->bootstrap.sym.anchored, PROTO_TRUE);
}

// Drop an actor's live-registry anchor. For an actor that was never anchored
// (the common case — it never suspended) this is a single cheap attribute
// read that returns immediately: NO hex-string key is built, no registry
// mutation happens.
void STRuntime::unanchorActor(proto::ProtoContext* ctx,
                              const proto::ProtoObject* actor) {
    if (!actor) return;
    const proto::ProtoObject* a =
        actor->getOwnAttributeDirect(ctx, impl_->bootstrap.sym.anchored);
    if (a != PROTO_TRUE) return;  // not anchored — nothing to do
    registryRemove(ctx, actor);
    const_cast<proto::ProtoObject*>(actor)->setAttribute(
        ctx, impl_->bootstrap.sym.anchored, PROTO_FALSE);
}

// ---------------------------------------------------------------------------
// Lock-free scheduler primitives. The ready queue is the ProtoList under
// liveRegistry.__ready__; each op is a CAS-retry over that one attribute —
// the same lock-free pattern as the actor mailbox. The per-actor `__sched__`
// flag is a SmallInteger CAS'd via setAttributeIfEqual.
// ---------------------------------------------------------------------------

void STRuntime::enqueueReady(proto::ProtoContext* ctx,
                             const proto::ProtoObject* actor) {
    if (!actor || !impl_->liveRegistry) return;

    // 1. First-enqueue anchor. The intrusive ReadyStack (below) is a C++
    //    struct invisible to protoCore's tracing GC; an actor reached only
    //    through it would dangle. We anchor every newly-queued actor in
    //    `liveRegistry.__live_actors__` (a ProtoList) idempotently, using a
    //    per-actor `__live__` flag CAS'd from absent/FALSE to TRUE — the
    //    CAS winner is the unique thread that performs the append, so the
    //    actor lands in the anchor exactly once across its lifetime.
    auto* a = const_cast<proto::ProtoObject*>(actor);
    const proto::ProtoString* liveKey = impl_->bootstrap.sym.live;
    const proto::ProtoObject* live = actor->getOwnAttributeDirect(ctx, liveKey);
    if (live != PROTO_TRUE) {
        if (a->setAttributeIfEqual(ctx, liveKey, live, PROTO_TRUE)) {
            // We won the anchor race — append to __live_actors__ now. This
            // is the only path that rebuilds a ProtoList in enqueueReady;
            // it runs at most once per actor lifetime, so it adds O(1)
            // amortised cost to the per-message hot path.
            auto* reg = const_cast<proto::ProtoObject*>(impl_->liveRegistry);
            const proto::ProtoString* listKey = impl_->bootstrap.sym.liveActors;
            for (;;) {
                const proto::ProtoObject* cur = reg->getOwnAttributeDirect(ctx, listKey);
                const proto::ProtoList* curList =
                    (cur && cur != PROTO_NONE) ? cur->asList(ctx) : ctx->newList();
                const proto::ProtoList* nextList = curList->appendLast(ctx, actor);
                TransientPin pinNext(
                    ctx, reinterpret_cast<const proto::ProtoObject*>(nextList));
                const proto::ProtoObject* nextObj = nextList->asObject(ctx);
                TransientPin pinNextObj(ctx, nextObj);
                if (reg->setAttributeIfEqual(ctx, listKey, cur, nextObj)) break;
            }
        }
        // CAS loser: another thread is performing (or just performed) the
        // anchor on this same actor. No-op — the actor is anchored either
        // way before we push it.
    }

    // 2. Push onto the lock-free intrusive stack for the actor's priority
    //    band. O(1), no allocation in steady state, no attribute access beyond the
    //    one priority read below, no ProtoList rebuild. Per-message hot
    //    path — cheap and contention-friendly. Priority absent (or out
    //    of range) means Medium so every pre-2026-06-15 actor still
    //    enqueues exactly where it used to.
    int band = static_cast<int>(ActorPriorityBand::Medium);
    const proto::ProtoObject* prio =
        actor->getOwnAttributeDirect(ctx, impl_->bootstrap.sym.priority);
    if (prio && prio != PROTO_NONE && prio->isInteger(ctx)) {
        long long v = prio->asLong(ctx);
        if (v >= 0 && v < kNumPriorityBands) band = static_cast<int>(v);
    }
    impl_->readyStack[band].push(actor);

    // 3. Wake exactly one sleeping worker. If all workers are busy, this
    //    just increments the semaphore — the next worker to finish its
    //    current turn will acquire immediately and re-enter the drain
    //    loop. Event-driven: no sleep-poll, no fixed-latency floor.
    //
    // F6 v6 (2026-05-23 night): skip the release when the pool is paused.
    // Pre-fix, a benchmark calling stopProcessing then enqueuing 16K
    // messages would call release() 16K times — past the semaphore's
    // 8192 LeastMaxValue, which is undefined behaviour and observed to
    // hang the runtime. startProcessing releases a fresh batch of
    // permits to wake any workers that parked on workerSem BEFORE the
    // pause was set.
    if (!impl_->processingPaused.load(std::memory_order_acquire)) {
        impl_->workerSem.release();
    }
}

const proto::ProtoObject* STRuntime::dequeueReady(proto::ProtoContext* ctx) {
    (void)ctx;
    // Strict priority: drain High first, then Medium, then Low. Each pop
    // is an O(1) CAS on the chosen band; the empty-band check is one
    // relaxed load. Workers calling this on an empty all-bands scheduler
    // see nullptr and back off (same contract as the single-stack
    // version).
    for (int band = 0; band < kNumPriorityBands; ++band) {
        if (const proto::ProtoObject* a = impl_->readyStack[band].pop()) {
            return a;
        }
    }
    return nullptr;
}

void STRuntime::markMainWaitingOn(const proto::ProtoObject* future) {
    // S40: the program thread parking is an event of the quiescence round
    // (whatever it did before parking is behind every confirmation that
    // counts); it ends the epoch before the park is visible.
    if (future) { bumpEpoch(impl_->quiesce); wakeCappedIfJudgeable(); }
    // seq_cst so the settler's load is ordered against its prior store
    // of the Future's state attribute. See the comment block on
    // `mainWaitingOn` in Impl for the full pairing argument.
    impl_->mainWaitingOn.store(future, std::memory_order_seq_cst);
}

void STRuntime::acquireMainWait(proto::ProtoContext* ctx) {
    // The wait runs in an unmanaged region on the waiting thread's own
    // context: the thread counts as parked, so a stop-the-world phase never
    // waits for it. The semaphore is a futex; no ProtoObject is touched.
    // Returning from the region parks if a phase is in progress; it never
    // submits the young generation (see prim_Future_wait for where the
    // waiting thread does).
    proto::ProtoContext::UnmanagedScope unmanaged(ctx);
    // S40 (review R2-I1): blocked only here. Set after the caller read its
    // future pending, which it did after storing mainWaitingOn: any settle of
    // that future publishes after that read, so its load of mainWaitingOn
    // matches and it records mainReleasedFor and ends the epoch before
    // releasing this thread. It is cleared on waking (a spurious wake from a
    // leftover permit then counts as not parked until the caller blocks
    // again: no error, never a false one).
    // S46 (review I2): setting the flag is itself an event of the round. A
    // worker that confirmed the round after markMainWaitingOn's bump but
    // before this store found the program thread not blocked, refused the
    // verdict and parked; if no other event follows, nothing would judge
    // the round again and the program would hang instead of reporting the
    // deadlock. noteProgress after the store ends the epoch and wakes the
    // parked waits, so the next round sees the thread blocked.
    if (impl_->testHoldMainPark) holdMainParkForTest();
    impl_->mainBlocked.store(true, std::memory_order_seq_cst);
    noteProgress();
    impl_->mainWaitSem.acquire();
    impl_->mainBlocked.store(false, std::memory_order_seq_cst);
}

void STRuntime::enqueueResumeTask(proto::ProtoContext* ctx,
                                  const proto::ProtoObject* actor) {
    if (!actor) return;
    // Build a minimal resume-task ProtoObject. Two attributes: __actor__
    // (target) and __resume__ (TRUE marker). The worker that pops it will
    // restore the actor's __suspended_frame__ and continue from there.
    auto* task = const_cast<proto::ProtoObject*>(impl_->bootstrap.objectProto)
        ->newChild(ctx, /*isMutable=*/true);
    TransientPin pinTask(ctx, task);
    task->setAttribute(ctx, impl_->bootstrap.sym.actor, actor);
    task->setAttribute(ctx, impl_->bootstrap.sym.resume, PROTO_TRUE);
    enqueueTask(ctx, task);
}

void STRuntime::enqueueTask(proto::ProtoContext* ctx,
                            const proto::ProtoObject* task) {
    if (!task || !impl_->liveRegistry) return;
    auto* reg = const_cast<proto::ProtoObject*>(impl_->liveRegistry);
    const proto::ProtoString* tasksKey = impl_->bootstrap.sym.tasks;
    noteProgress();   // S40: before the task is visible
    // CAS-append to the global FIFO task list. ProtoList::appendLast is
    // O(log n) AVL — for the typical short list (≤ N_workers under load)
    // this is ~3-5 micro-ops; the rebuilt list takes one extra small
    // allocation per push. No second indirection: the task itself carries
    // every field a worker needs to dispatch (actor / selector / args /
    // future), and the tracing GC reaches all of them through this list.
    for (;;) {
        const proto::ProtoObject* cur = reg->getOwnAttributeDirect(ctx, tasksKey);
        const proto::ProtoList* curList =
            (cur && cur != PROTO_NONE) ? cur->asList(ctx) : ctx->newList();
        const proto::ProtoList* nextList = curList->appendLast(ctx, task);
        TransientPin pinNext(
            ctx, reinterpret_cast<const proto::ProtoObject*>(nextList));
        const proto::ProtoObject* nextObj = nextList->asObject(ctx);
        TransientPin pinNextObj(ctx, nextObj);
        if (reg->setAttributeIfEqual(ctx, tasksKey, cur, nextObj)) break;
    }
    impl_->queuedTasks.fetch_add(1, std::memory_order_seq_cst);
    // S43: a parked capped wait runs queued tasks (waitHelping); tasks are
    // timer settles and resumptions, rare beside actor turns.
    wakeParkedSlots(impl_->parkedCapped, impl_->parkSlotsUsed, impl_->parkSlots,
                    Impl::kParkSlots, [](const proto::ProtoObject*) { return true; });
    // Wake exactly one worker. If all busy, the counter accumulates and
    // the next worker to come back from drainOne will see the queue
    // non-empty (or, equivalently, acquire returns immediately).
    impl_->workerSem.release();
}

TimerService& STRuntime::timerService() { return *impl_->timers; }

bool STRuntime::runOneTask(proto::ProtoContext* ctx) {
    if (impl_->queuedTasks.load(std::memory_order_acquire) <= 0 || !impl_->liveRegistry)
        return false;
    auto* reg = const_cast<proto::ProtoObject*>(impl_->liveRegistry);
    const proto::ProtoString* tasksKey = impl_->bootstrap.sym.tasks;
    // CAS-take the head of the FIFO task list. The candidate head is pinned
    // before the compare-and-swap that removes it from the list, so it is
    // rooted at every point.
    const proto::ProtoObject* task = nullptr;
    TransientPin pinTask(ctx, PROTO_NONE);
    for (;;) {
        const proto::ProtoObject* cur = reg->getOwnAttributeDirect(ctx, tasksKey);
        const proto::ProtoList* curList =
            (cur && cur != PROTO_NONE) ? cur->asList(ctx) : nullptr;
        if (!curList || curList->getSize(ctx) == 0) return false;
        TransientPin pinCur(ctx, cur);
        const proto::ProtoObject* head = curList->getAt(ctx, 0);
        pinTask.reset(head);
        const proto::ProtoList* rest = curList->removeFirst(ctx);
        TransientPin pinRest(ctx, reinterpret_cast<const proto::ProtoObject*>(rest));
        const proto::ProtoObject* restObj = rest->asObject(ctx);
        TransientPin pinRestObj(ctx, restObj);
        if (reg->setAttributeIfEqual(ctx, tasksKey, cur, restObj)) { task = head; break; }
    }
    // S40: the task counts as running before it stops counting as queued,
    // and stops running only after it finished (and ended the quiescence
    // epoch, noteProgress), so confirmStuck never sees it in neither.
    struct Running {
        STRuntime& rt; Impl& impl;
        Running(STRuntime& r, Impl& i) : rt(r), impl(i) {
            impl.runningTasks.fetch_add(1, std::memory_order_seq_cst);
            ++t_runningTasks;
        }
        ~Running() {
            rt.noteProgress();
            impl.runningTasks.fetch_sub(1, std::memory_order_seq_cst);
            --t_runningTasks;
        }
    } running{*this, *impl_};
    impl_->queuedTasks.fetch_sub(1, std::memory_order_acq_rel);
    if (!task || task == PROTO_NONE) return true;

    // A task is not actor code: whatever it runs (a settle's callbacks) runs
    // with no current actor, also when this drain helps from inside an
    // actor's wait (waitHelping), which restores its own actor afterwards.
    struct ActorScope {
        STRuntime* rt;
        const proto::ProtoObject* saved;
        ~ActorScope() { rt->setCurrentActor(saved); }
    } actorScope{this, currentActor()};
    setCurrentActor(nullptr);

    const Bootstrap& b = impl_->bootstrap;
    if (task->getOwnAttributeDirect(ctx, b.sym.resume) == PROTO_TRUE) {
        const proto::ProtoObject* actor = task->getOwnAttributeDirect(ctx, b.sym.actor);
        if (actor && actor != PROTO_NONE) schedule(ctx, actor);
        return true;
    }
    const proto::ProtoObject* timeout = task->getOwnAttributeDirect(ctx, b.sym.timeout);
    if (timeout == PROTO_TRUE || timeout == PROTO_FALSE) {
        runTimerTask(*this, ctx, task);
        return true;
    }
    throw NativeError("internal error: a worker task of no known kind was dropped");
}

void STRuntime::notifyMainWaiterIfFor(const proto::ProtoObject* future) {
    // Cheap fast path: one atomic load. Skip the release unless the main
    // thread is parked specifically on THIS future — eliminates the
    // spurious-wake storm an "always release" design suffers in
    // multi-actor benchmarks (every unrelated settle would wake the
    // main once for nothing).
    if (impl_->mainWaitingOn.load(std::memory_order_seq_cst) == future) {
        // S40 (review R1-I1): the program thread is runnable from here on,
        // though mainWaitingOn stays set until it runs. Recorded, and the
        // quiescence epoch ended, before the release: a round that completes
        // either reads the record (the thread does not count as parked) or
        // started before this bump (its final compare-and-swap fails).
        impl_->mainReleasedFor.store(future, std::memory_order_seq_cst);
        noteProgress();
        impl_->mainWaitSem.release();
    }
}

long long STRuntime::schedState(proto::ProtoContext* ctx,
                                const proto::ProtoObject* actor) {
    const proto::ProtoObject* s =
        actor->getOwnAttributeDirect(ctx, impl_->bootstrap.sym.sched);
    return (s && s != PROTO_NONE) ? s->asLong(ctx) : 0;
}

bool STRuntime::casSchedState(proto::ProtoContext* ctx,
                              const proto::ProtoObject* actor,
                              long long from, long long to) {
    auto* a = const_cast<proto::ProtoObject*>(actor);
    const proto::ProtoString* k = impl_->bootstrap.sym.sched;
    if (from == 0) {
        // "idle" is either an explicit SmallInteger 0 or the `__sched__`
        // attribute being ABSENT — an actor not built through the asActor
        // primitive (e.g. a unit-test fixture) starts without it. Accept
        // both: if currently absent, CAS against nullptr (= "absent"); the
        // CAS itself is the atomic check, so a racing writer is handled by
        // the caller's retry loop.
        const proto::ProtoObject* cur = actor->getOwnAttributeDirect(ctx, k);
        if (!cur || cur == PROTO_NONE)
            return a->setAttributeIfEqual(ctx, k, nullptr, ctx->fromLong(to));
    }
    return a->setAttributeIfEqual(ctx, k, ctx->fromLong(from), ctx->fromLong(to));
}

const proto::ProtoMPSCQueue* STRuntime::actorMailbox(
        proto::ProtoContext* ctx, const proto::ProtoObject* actor) {
    if (!actor) return nullptr;
    const proto::ProtoString* k = impl_->bootstrap.sym.mailbox;
    for (;;) {
        const proto::ProtoObject* mb = actor->getOwnAttributeDirect(ctx, k);
        if (mb && mb != PROTO_NONE) {
            if (const proto::ProtoMPSCQueue* q = mb->asMPSCQueue(ctx)) return q;
            // An attribute that is not a queue can only come from a fixture
            // that built the actor by hand. Replace it rather than push into
            // nothing, using the same CAS so a racing sender cannot lose a
            // queue another thread has already installed.
        }
        const proto::ProtoMPSCQueue* fresh = ctx->newMPSCQueue();
        TransientPin pinFresh(
            ctx, reinterpret_cast<const proto::ProtoObject*>(fresh));
        const proto::ProtoObject* freshObj = fresh->asObject(ctx);
        TransientPin pinFreshObj(ctx, freshObj);
        const proto::ProtoObject* expected =
            (mb && mb != PROTO_NONE) ? mb : nullptr;
        if (const_cast<proto::ProtoObject*>(actor)
                ->setAttributeIfEqual(ctx, k, expected, freshObj))
            return fresh;
        // Lost the race: another thread installed one. Re-read and use it.
    }
}

bool STRuntime::mailboxHasWork(proto::ProtoContext* ctx,
                               const proto::ProtoObject* actor) {
    // The tail of a batch a previous turn did not finish counts as work, and
    // is checked first because it is ahead of the queue in FIFO order.
    const proto::ProtoObject* pend =
        actor->getOwnAttributeDirect(ctx, impl_->bootstrap.sym.pending);
    if (pend && pend != PROTO_NONE) {
        const proto::ProtoList* tail = pend->asList(ctx);
        if (tail && tail->getSize(ctx) > 0) return true;
    }
    const proto::ProtoObject* mb =
        actor->getOwnAttributeDirect(ctx, impl_->bootstrap.sym.mailbox);
    if (!mb || mb == PROTO_NONE) return false;
    const proto::ProtoMPSCQueue* q = mb->asMPSCQueue(ctx);
    // isEmpty is a snapshot that may be stale the moment it is read. That is
    // exactly what this predicate needs: a message that arrives after the read
    // is covered by the sender's own schedule() call, which the __sched__
    // flag's 1->2 transition cannot lose.
    return q && !q->isEmpty(ctx);
}

void STRuntime::schedule(proto::ProtoContext* ctx, const proto::ProtoObject* actor) {
    if (!actor) return;
    // No registryAdd here. A queued actor is rooted by the `__ready__`
    // ProtoList it lands in (a traced protoCore object); a running one by
    // drainOne's TransientPin. Only a *suspended* actor — off the queue,
    // parked on a future — needs the live registry, and finishDrain anchors
    // it there (anchorActor) on exactly that path. This removes the
    // per-message hex-string-key churn the profile flagged as the #1 cost.
    // Drive the 3-state __sched__ flag:
    //   0 -> 1  we claim the actor and enqueue it;
    //   1 -> 2  the actor is mid-turn — mark a pending wakeup, finishDrain
    //           will re-queue it;
    //   2       a wakeup is already marked — nothing to do.
    //
    // S51: the state-2 case returns on a plain read, with no compare-and-swap,
    // so it does not take part in the flag's modification order. The caller
    // made its work visible first (the mailbox push, or the registration of a
    // Future waiter), and finishDrain reads the mailbox after its own CAS on
    // the flag: a store-buffering pair (each thread writes one location, then
    // reads the other). Release and acquire do not order a store before a
    // later load (on arm64 the acquire load is an LDAPR that may complete
    // before the earlier store is visible), so without a full fence on both
    // sides the sender could read the stale 2 while finishDrain read the stale
    // empty mailbox and released the actor: the message stayed queued with
    // the flag at 0 and nothing scheduled. This fence pairs with the two in
    // finishDrain; with a seq_cst fence on each side, at least one of the two
    // reads sees the other thread's write.
    std::atomic_thread_fence(std::memory_order_seq_cst);
    for (;;) {
        long long s = schedState(ctx, actor);
        if (s == 2) {
            SCHED_DIAG("schedule actor=" << actor << " already marked (2)");
            return;
        }
        if (s == 1) {
            if (casSchedState(ctx, actor, 1, 2)) {
                SCHED_DIAG("schedule actor=" << actor << " marked wakeup (1->2)");
                return;
            }
            continue;  // flag changed under us — retry
        }
        // s == 0
        if (casSchedState(ctx, actor, 0, 1)) {
            enqueueReady(ctx, actor);
            SCHED_DIAG("schedule actor=" << actor << " enqueued (0->1)");
            return;
        }
        continue;  // flag changed under us — retry
    }
}

// MailboxCursor — one turn's view of an actor's mailbox.
//
// ProtoMPSCQueue hands over a whole batch at a time (`takeAll`), not one
// message at a time, which is what makes a send O(1): the consumer pays for
// the ordering once per batch instead of the producer paying for it on every
// push. A turn, though, still processes messages one by one and can end in the
// middle of a batch, because a FutureYield parks the actor. So the cursor owns
// two things:
//
//   * the batch it is walking, pinned for the whole turn. This is the turn's
//     ONLY reference to those messages: `takeAll` has already removed them
//     from the queue, and the ProtoList it returns lives in a C++ local, which
//     the collector does not trace. The turn runs arbitrary user code that
//     allocates, so without the pin a collection mid-turn would reclaim every
//     message still ahead of the cursor. `ProtoMPSCQueueMailboxGC` in
//     tests/unit/test_actor_mailbox_gc.cpp fails if this pin is removed.
//
//   * the unprocessed tail at turn end, which it writes to the actor's
//     `__pending__` attribute. That makes the tail reachable across turns
//     (an attribute is traced; a C++ local is not) and keeps FIFO order: the
//     next turn reads `__pending__` before it touches the queue again.
//
// Single-consumer is guaranteed by the caller: drainOne owns the actor for the
// turn through the `__sched__` flag, so no other thread calls takeAll on this
// queue at the same time.
namespace {

class MailboxCursor {
public:
    MailboxCursor(STRuntime& rt, proto::ProtoContext* ctx,
                  const proto::ProtoObject* actor)
        : rt_(rt), ctx_(ctx), actor_(actor),
          pendingKey_(rt.bootstrap().sym.pending),
          // S16: ONE pin, claimed here for the cursor's whole lifetime and
          // re-pointed by `adopt`. It is seeded with PROTO_NONE rather than
          // left unclaimed because a pin built on a null object is inert, and
          // an inert pin's `reset` does nothing.
          pin_(ctx, PROTO_NONE) {}

    // The next message in FIFO order, or nullptr when the actor has none left.
    const proto::ProtoObject* next() {
        for (;;) {
            if (batch_ && index_ < size_)
                return batch_->getAt(ctx_, index_++);
            if (!loadPending() && !loadQueueBatch()) return nullptr;
        }
    }

    ~MailboxCursor() { spill(); }

    MailboxCursor(const MailboxCursor&) = delete;
    MailboxCursor& operator=(const MailboxCursor&) = delete;

private:
    // The tail a previous turn parked, consumed before anything in the queue.
    bool loadPending() {
        if (pendingLoaded_) return false;
        pendingLoaded_ = true;
        const proto::ProtoObject* raw =
            actor_->getOwnAttributeDirect(ctx_, pendingKey_);
        if (!raw || raw == PROTO_NONE) return false;
        const proto::ProtoList* tail = raw->asList(ctx_);
        if (!tail || tail->getSize(ctx_) == 0) return false;
        // The attribute has to be cleared even if this turn consumes the whole
        // tail, so record that a write is owed.
        pendingDirty_ = true;
        adopt(tail);
        return true;
    }

    // One `takeAll` batch. An empty batch ends the turn: any message pushed
    // after it is covered by that sender's own schedule() call.
    bool loadQueueBatch() {
        const proto::ProtoMPSCQueue* queue = rt_.actorMailbox(ctx_, actor_);
        if (!queue) return false;
        const proto::ProtoList* batch = queue->takeAll(ctx_);
        if (!batch || batch->getSize(ctx_) == 0) return false;
        adopt(batch);
        return true;
    }

    void adopt(const proto::ProtoList* batch) {
        // Counted before the cursor changes: a batch no int can index throws
        // here and leaves the cursor (and its pin) on the previous batch.
        const int size = listIndex(batch->getSize(ctx_));
        batch_ = batch;
        index_ = 0;
        size_ = size;
        // S16: re-point the cursor's own pin at the new batch. This used to
        // be `pin_.reset(new TransientPin(...))` on a `unique_ptr`, which
        // constructs the replacement BEFORE destroying the pin it replaces —
        // so a second adopt in one turn (a `__pending__` tail followed by a
        // queue batch, or two non-empty `takeAll`s) released a scratch slot
        // above one still in use. `g_scratchCursor` then pointed AT the live
        // pin's slot, the next `TransientPin` on the thread claimed that slot
        // and overwrote the batch, and the batch lost its only root: a
        // collection mid-turn freed the messages the turn had not reached and
        // `next()` read a freed cell. `TransientPin::reset` exists for exactly
        // this and claims no new slot.
        pin_.reset(reinterpret_cast<const proto::ProtoObject*>(batch));
    }

    // Park whatever the turn did not reach, and clear a stale `__pending__`.
    void spill() {
        const bool haveTail = batch_ && index_ < size_;
        if (!haveTail && !pendingDirty_) return;
        if (!haveTail) {
            const_cast<proto::ProtoObject*>(actor_)
                ->setAttribute(ctx_, pendingKey_, PROTO_NONE);
            return;
        }
        const proto::ProtoList* tail = batch_->getSlice(ctx_, index_, size_);
        TransientPin pinTail(
            ctx_, reinterpret_cast<const proto::ProtoObject*>(tail));
        const proto::ProtoObject* tailObj = tail->asObject(ctx_);
        TransientPin pinTailObj(ctx_, tailObj);
        const_cast<proto::ProtoObject*>(actor_)
            ->setAttribute(ctx_, pendingKey_, tailObj);
    }

    STRuntime& rt_;
    proto::ProtoContext* ctx_;
    const proto::ProtoObject* actor_;
    const proto::ProtoString* pendingKey_;
    const proto::ProtoList* batch_ = nullptr;
    int index_ = 0;
    int size_ = 0;
    bool pendingLoaded_ = false;
    bool pendingDirty_ = false;
    // Declared last: destroyed after every pin `spill()` makes, so the
    // scratch region is released in LIFO order.
    TransientPin pin_;
};

} // namespace

bool STRuntime::drainOne(proto::ProtoContext* ctx) { return drainTurn(ctx, false); }

bool STRuntime::helpOne(proto::ProtoContext* ctx) { return drainTurn(ctx, true); }

// One turn. `oneMessage` (helpOne, S48) ends the turn after one message, or
// after the resumption of a suspended method: a waiter that helps (waitHelping)
// checks its own Future only between turns, and a turn that drained the whole
// mailbox never ended while the actor kept sending itself messages, which
// buried the waiter for good (and, with one worker, stopped the program,
// timers included). The messages the turn leaves stay in FIFO order: the
// cursor parks the rest of its batch in `__pending__`, which the next turn
// reads before the queue, and finishDrain re-queues the actor (mailboxHasWork
// counts `__pending__`).
bool STRuntime::drainTurn(proto::ProtoContext* ctx, bool oneMessage) {
    // A queued task (a timer settle, a resume) first: it is short, and a
    // deadline should not wait behind actor turns.
    if (runOneTask(ctx)) return true;

    // CAS-pop the head of the lock-free ready queue. If two drainers race,
    // exactly one wins the head; the loser re-reads and gets the next actor
    // or an empty queue.
    const proto::ProtoObject* actor = dequeueReady(ctx);
    if (!actor) return false;
    SCHED_DIAG("drainOne POP actor=" << actor);

    // GC-root the popped actor for the whole turn. dequeueReady removed it
    // from the ready queue, so it is no longer reachable through the queue,
    // and a raw C++ local is not traced. TransientPin hangs it off the
    // context's pin set.
    TransientPin pinActor(ctx, actor);

    // Turn lifecycle guard: on EVERY exit path it runs finishDrain, which
    // drives the 3-state __sched__ flag — re-queueing the actor or
    // releasing it. A FutureYield sets `suspended = true`; finishDrain then
    // anchors the parked actor in the live registry.
    struct DrainGuard {
        STRuntime* self;
        proto::ProtoContext* ctx;
        const proto::ProtoObject* actor;
        bool suspended = false;
        ~DrainGuard() { self->finishDrain(ctx, actor, suspended); }
    } drainGuard{this, ctx, actor};

    const proto::ProtoString* wrappedKey   = impl_->bootstrap.sym.wrapped;
    const proto::ProtoString* selKey       = impl_->bootstrap.sym.selector;
    const proto::ProtoString* argsKey      = impl_->bootstrap.sym.args;
    const proto::ProtoString* futKey       = impl_->bootstrap.sym.future;
    // F6 v3 C+D: per-actor yield/resume bookkeeping. These three are
    // freshly interned ProtoStrings (per-space interning forbids static
    // caching) — held across the entire drainOne body which runs a full
    // ExecutionEngine. Pin them for the function scope.
    const proto::ProtoString* suspKey       = impl_->bootstrap.sym.suspendedFrame;
    const proto::ProtoString* waitingOnKey  = impl_->bootstrap.sym.waitingOn;
    const proto::ProtoString* suspFutKey    = impl_->bootstrap.sym.suspendedFuture;
    const proto::ProtoString* fValueKey     = impl_->bootstrap.sym.value;
    const proto::ProtoString* fErrorKey     = impl_->bootstrap.sym.error;
    const proto::ProtoString* fStateKey     = impl_->bootstrap.sym.state;
    TransientPin pinSuspKey(ctx, reinterpret_cast<const proto::ProtoObject*>(suspKey));
    TransientPin pinWaitKey(ctx, reinterpret_cast<const proto::ProtoObject*>(waitingOnKey));
    TransientPin pinSuspFutKey(ctx, reinterpret_cast<const proto::ProtoObject*>(suspFutKey));
    TransientPin pinFValKey(ctx, reinterpret_cast<const proto::ProtoObject*>(fValueKey));
    TransientPin pinFErrKey(ctx, reinterpret_cast<const proto::ProtoObject*>(fErrorKey));
    TransientPin pinFStKey(ctx, reinterpret_cast<const proto::ProtoObject*>(fStateKey));

    // F6 v3 C+D: check for a suspended-frame snapshot BEFORE looking at the
    // mailbox. If present, this drainOne tick is a resume of a previously
    // yielded message rather than a fresh pop.
    {
        auto* snapAttr = actor->getAttribute(ctx, suspKey);
        SCHED_DIAG("drainOne actor=" << actor << " mode="
                   << ((snapAttr && snapAttr != PROTO_NONE) ? "RESUME"
                                                            : "FRESH-POP"));
        if (snapAttr && snapAttr != PROTO_NONE) {
            // Resume path. Pull the message-level future the original drainOne
            // would have resolved on synchronous completion.
            auto* msgFut = actor->getAttribute(ctx, suspFutKey);
            // Pull the awaited future and read its settled value/error.
            auto* awaited = actor->getAttribute(ctx, waitingOnKey);
            const proto::ProtoObject* resumeValue = PROTO_NONE;
            const proto::ProtoObject* resumeError = nullptr;
            if (awaited && awaited != PROTO_NONE) {
                auto* st = awaited->getAttribute(ctx, fStateKey);
                long long s = st ? st->asLong(ctx) : 0;
                if (s == 0) {
                    // S13: the awaited future is still pending, so this pop
                    // is not the settle's wakeup. A scheduler wakeup does not
                    // say why it was raised: a SEND to the suspended actor, or
                    // one that arrived during the turn that suspended it (the
                    // drain loop already consumed that message, but
                    // finishDrain re-queues a suspended turn whose flag is 2),
                    // also lands here. Resuming would push nil as the value
                    // of `wait`. Leave the actor suspended instead: the
                    // snapshot, __waiting_on__ and the waiter registration on
                    // the future are untouched, queued messages wait for the
                    // suspended method to finish, and the settle's schedule()
                    // re-queues the actor (the 3-state __sched__ flag covers a
                    // settle racing this turn).
                    SCHED_DIAG("drainOne RESUME-DEFERRED actor=" << actor
                               << " awaited=" << awaited << " (pending)");
                    drainGuard.suspended = true;
                    return true;
                }
                if (s == 1) {
                    auto* v = awaited->getAttribute(ctx, fValueKey);
                    resumeValue = v ? v : PROTO_NONE;
                } else if (s == 2) {
                    auto* e = awaited->getAttribute(ctx, fErrorKey);
                    resumeError = e ? e : PROTO_NONE;
                }
            }

            // Once the attributes below are cleared, the message's future and
            // the awaited future are held only in these C++ locals (the sender
            // may have dropped its future) until resolveFutureFromDrain, across
            // a whole engine run that allocates and may park. Pin both.
            TransientPin pinMsgFut(ctx, msgFut);
            TransientPin pinAwaited(ctx, awaited);

            // Clear suspended-state attributes BEFORE running so a re-yield
            // installs a fresh snapshot rather than racing with this one.
            const_cast<proto::ProtoObject*>(actor)->setAttribute(ctx, suspKey, PROTO_NONE);
            const_cast<proto::ProtoObject*>(actor)->setAttribute(ctx, waitingOnKey, PROTO_NONE);
            const_cast<proto::ProtoObject*>(actor)->setAttribute(ctx, suspFutKey, PROTO_NONE);

            setCurrentActor(actor);
            ExecutionEngine eng(*this);
            try {
                eng.restoreFrames(ctx, snapAttr);
                eng.resumeWith(ctx, resumeValue, resumeError);
                const proto::ProtoObject* result = eng.continueRun(ctx);
                setCurrentActor(nullptr);
                SCHED_DIAG("drainOne RESUME-COMPLETE actor=" << actor
                           << " msgFut=" << msgFut << " result=" << result);
                if (msgFut && msgFut != PROTO_NONE) {
                    const proto::ProtoObject* rv =
                        result ? result : PROTO_NONE;
                    TransientPin pinResumeResult(ctx, rv);
                    resolveFutureFromDrain(*this, ctx, msgFut, rv);
                }
                // Resume completed (didn't re-yield). FALL THROUGH to the
                // per-turn drain loop below — process any accumulated
                // mailbox messages in the same turn instead of re-enqueueing.
            } catch (const FutureYield&) {
                SCHED_DIAG("drainOne RESUME-REYIELD actor=" << actor);
                setCurrentActor(nullptr);
                if (msgFut && msgFut != PROTO_NONE) {
                    const_cast<proto::ProtoObject*>(actor)->setAttribute(
                        ctx, suspFutKey, msgFut);
                }
                drainGuard.suspended = true;
                return true;
            } catch (const NonLocalReturn&) {
                SCHED_DIAG("drainOne RESUME DEAD-HOME actor=" << actor);
                setCurrentActor(nullptr);
                if (msgFut && msgFut != PROTO_NONE) {
                    auto* err = ctx->fromUTF8String(
                        kBlockCannotReturnText);
                    TransientPin pinErr(ctx, err);
                    rejectFutureFromDrain(*this, ctx, msgFut, err);
                }
                // Fall through to drain loop.
            } catch (const UnwindToHandler&) {
                SCHED_DIAG("drainOne RESUME STRAY exception-unwind actor=" << actor);
                setCurrentActor(nullptr);
                if (msgFut && msgFut != PROTO_NONE) {
                    auto* err = ctx->fromUTF8String(
                        "exception unwind: no matching on:do: handler activation");
                    TransientPin pinErr(ctx, err);
                    rejectFutureFromDrain(*this, ctx, msgFut, err);
                }
            } catch (const RetrySignal&) {
                SCHED_DIAG("drainOne RESUME STRAY exception-retry actor=" << actor);
                setCurrentActor(nullptr);
                if (msgFut && msgFut != PROTO_NONE) {
                    auto* err = ctx->fromUTF8String(
                        "exception retry: no matching on:do: handler activation");
                    TransientPin pinErr(ctx, err);
                    rejectFutureFromDrain(*this, ctx, msgFut, err);
                }
            } catch (const NestingLimitUnwind&) {
                SCHED_DIAG("drainOne RESUME STRAY nesting-limit-unwind actor=" << actor);
                setCurrentActor(nullptr);
                if (msgFut && msgFut != PROTO_NONE) {
                    auto* err = ctx->fromUTF8String(
                        "nesting limit unwind: no matching on:do: handler activation");
                    TransientPin pinErr(ctx, err);
                    rejectFutureFromDrain(*this, ctx, msgFut, err);
                }
            } catch (const ResumeSignal&) {
                SCHED_DIAG("drainOne RESUME STRAY exception-resume actor=" << actor);
                setCurrentActor(nullptr);
                if (msgFut && msgFut != PROTO_NONE) {
                    auto* err = ctx->fromUTF8String(
                        "exception resume: no active signal to resume");
                    TransientPin pinErr(ctx, err);
                    rejectFutureFromDrain(*this, ctx, msgFut, err);
                }
            } catch (const proto::ProtoException& e) {
                // An unhandled protoST exception, a module's error, another
                // language's exception: the Future is rejected with its value.
                setCurrentActor(nullptr);
                if (msgFut && msgFut != PROTO_NONE) {
                    auto* err = rejectionFor(ctx, e);
                    TransientPin pinErr(ctx, err);
                    rejectFutureFromDrain(*this, ctx, msgFut, err);
                }
            } catch (const std::exception& e) {
                setCurrentActor(nullptr);
                if (msgFut && msgFut != PROTO_NONE) {
                    auto* err = rejectionFor(ctx, e);
                    TransientPin pinErr(ctx, err);
                    rejectFutureFromDrain(*this, ctx, msgFut, err);
                }
            } catch (...) {
                setCurrentActor(nullptr);
                if (msgFut && msgFut != PROTO_NONE) {
                    auto* err = ctx->fromUTF8String("an unknown exception left the actor method");
                    TransientPin pinErr(ctx, err);
                    rejectFutureFromDrain(*this, ctx, msgFut, err);
                }
            }
            // Fall through to per-turn drain loop, unless the turn is bounded
            // (helpOne): the resumed method was its one message.
            if (oneMessage) return true;
        }
    }

    // F6 v5 (2026-05-23): per-turn drain loop. Process ALL pending messages
    // for this actor in one turn, instead of one-message-per-turn with
    // re-enqueue churn; a bounded turn (helpOne, S48) stops after one. Per-actor FIFO is trivially preserved — we own the
    // actor (popped from ready queue, __sched__ marked), one worker per actor
    // at a time, and the mailbox itself is FIFO ProtoList. Only FutureYield
    // breaks the loop (actor stays suspended); other exceptions reject the
    // current message's future and continue to the next.
    const proto::ProtoString* bcKey  = impl_->bootstrap.sym.bcPtr;
    const proto::ProtoString* capKey = impl_->bootstrap.sym.captured;

    // Declared after `drainGuard`, so it is destroyed BEFORE finishDrain runs:
    // the unprocessed tail reaches `__pending__` before finishDrain asks
    // mailboxHasWork whether the actor should be re-queued.
    MailboxCursor cursor(*this, ctx, actor);

    for (bool first = true;; first = false) {
        // A bounded turn (helpOne) takes one message. Checked before
        // cursor.next(), which consumes the message it answers.
        if (oneMessage && !first) break;
        // The next FIFO message; exit the drain when there is none.
        const proto::ProtoObject* msg = cursor.next();
        if (!msg) break;

        TransientPin pinMsg(ctx, msg);

        auto* selector = msg->getAttribute(ctx, selKey);
        auto* argsList = msg->getAttribute(ctx, argsKey);
        auto* future   = msg->getAttribute(ctx, futKey);
        auto* wrapped  = actor->getOwnAttributeDirect(ctx, wrappedKey);

        auto* argsListAsList = argsList ? argsList->asList(ctx) : nullptr;
        // Collecting the arguments can fail (an argument list no int can
        // count, an allocation): that message's Future is rejected with the
        // failure and the drain goes on, as for a failure inside the method.
        int argc = 0;
        std::vector<const proto::ProtoObject*> args;
        try {
            argc = argsListAsList ? listIndex(argsListAsList->getSize(ctx)) : 0;
            args.reserve(static_cast<size_t>(argc));
            for (int i = 0; i < argc; ++i) {
                args.push_back(argsListAsList->getAt(ctx, i));
            }
        } catch (const std::exception& e) {
            if (future) {
                auto* err = rejectionFor(ctx, e);
                TransientPin pinErr(ctx, err);
                rejectFutureFromDrain(*this, ctx, future, err);
            }
            continue;
        }

        auto* selStr = selector ? selector->asString(ctx) : nullptr;
        if (!selStr) {
            if (future) {
                auto* err = ctx->fromUTF8String("invalid selector");
                TransientPin pinErr(ctx, err);
                rejectFutureFromDrain(*this, ctx, future, err);
            }
            continue;
        }

        // F6 v3 C: mark this thread as "inside an actor handler".
        setCurrentActor(actor);
        bool yielded = false;

        try {
            auto* method = wrapped
                ? methodHolder(bootstrap(), ctx, wrapped)->getAttribute(ctx, selStr)
                : nullptr;
            const proto::ProtoObject* result = nullptr;

            const BytecodeModule* sub =
                method ? blockCodeOf(ctx, method->getOwnAttributeDirect(ctx, bcKey)) : nullptr;
            if (sub) {
                std::vector<const proto::ProtoObject*> methodArgs;
                methodArgs.reserve(static_cast<size_t>(argc) + 1);
                methodArgs.push_back(wrapped);
                for (int i = 0; i < argc; ++i) methodArgs.push_back(args[i]);
                auto* capDict = method->getOwnAttributeDirect(ctx, capKey);
                if (capDict == PROTO_NONE) capDict = nullptr;
                SCHED_DIAG("drainOne USER-METHOD ENTER actor=" << actor);
                ExecutionEngine subEng(*this);
                result = subEng.runWithArgs(
                    ctx, *sub, /*self=*/wrapped,
                    methodArgs.data(),
                    static_cast<int>(methodArgs.size()),
                    capDict);
                SCHED_DIAG("drainOne USER-METHOD EXIT actor=" << actor
                           << " result=" << result);
            } else if (proto::ProtoMethod native = method ? method->asMethod(ctx) : nullptr) {
                // A primitive, or another runtime's exported method.
                const proto::ProtoArguments positional(args.data(),
                                                       static_cast<unsigned>(argc));
                result = translateNativeException(
                    *this, ctx,
                    [&] { return callMethodCell(native, ctx, wrapped, &positional, nullptr); });
            } else {
                // An absent selector answers PROTO_NONE, not null: report it
                // as the synchronous send path does. A value attribute is not
                // a method either.
                std::string msg = "doesNotUnderstand: " + selStr->toStdString(ctx);
                const proto::ProtoObject* cname = wrapped
                    ? wrapped->getAttribute(ctx, impl_->bootstrap.sym.className) : nullptr;
                const proto::ProtoString* cstr =
                    (cname && cname != PROTO_NONE) ? cname->asString(ctx) : nullptr;
                if (cstr) msg += " (receiver class: " + cstr->toStdString(ctx) + ")";
                throw ClassedErrorSignal("Error", msg);
            }

            if (future) {
                auto* v = result ? result : PROTO_NONE;
                TransientPin pinResult(ctx, v);
                resolveFutureFromDrain(*this, ctx, future, v);
            }
        } catch (const FutureYield&) {
            SCHED_DIAG("drainOne FRESH-YIELD actor=" << actor
                       << " msgFut=" << future);
            setCurrentActor(nullptr);
            if (future) {
                const_cast<proto::ProtoObject*>(actor)->setAttribute(
                    ctx, suspFutKey, future);
            }
            yielded = true;
        } catch (const NonLocalReturn&) {
            SCHED_DIAG("drainOne DEAD-HOME non-local return actor=" << actor);
            setCurrentActor(nullptr);
            if (future) {
                auto* err = ctx->fromUTF8String(
                    kBlockCannotReturnText);
                TransientPin pinErr(ctx, err);
                rejectFutureFromDrain(*this, ctx, future, err);
            }
        } catch (const UnwindToHandler&) {
            SCHED_DIAG("drainOne STRAY exception-unwind actor=" << actor);
            setCurrentActor(nullptr);
            if (future) {
                auto* err = ctx->fromUTF8String(
                    "exception unwind: no matching on:do: handler activation");
                TransientPin pinErr(ctx, err);
                rejectFutureFromDrain(*this, ctx, future, err);
            }
        } catch (const RetrySignal&) {
            SCHED_DIAG("drainOne STRAY exception-retry actor=" << actor);
            setCurrentActor(nullptr);
            if (future) {
                auto* err = ctx->fromUTF8String(
                    "exception retry: no matching on:do: handler activation");
                TransientPin pinErr(ctx, err);
                rejectFutureFromDrain(*this, ctx, future, err);
            }
        } catch (const NestingLimitUnwind&) {
            SCHED_DIAG("drainOne STRAY nesting-limit-unwind actor=" << actor);
            setCurrentActor(nullptr);
            if (future) {
                auto* err = ctx->fromUTF8String(
                    "nesting limit unwind: no matching on:do: handler activation");
                TransientPin pinErr(ctx, err);
                rejectFutureFromDrain(*this, ctx, future, err);
            }
        } catch (const ResumeSignal&) {
            SCHED_DIAG("drainOne STRAY exception-resume actor=" << actor);
            setCurrentActor(nullptr);
            if (future) {
                auto* err = ctx->fromUTF8String(
                    "exception resume: no active signal to resume");
                TransientPin pinErr(ctx, err);
                rejectFutureFromDrain(*this, ctx, future, err);
            }
        } catch (const proto::ProtoException& e) {
            // An unhandled protoST exception, a module's error, another
            // language's exception: the Future is rejected with its value.
            if (future) {
                auto* err = rejectionFor(ctx, e);
                TransientPin pinErr(ctx, err);
                rejectFutureFromDrain(*this, ctx, future, err);
            }
        } catch (const std::exception& e) {
            if (future) {
                auto* err = rejectionFor(ctx, e);
                TransientPin pinErr(ctx, err);
                rejectFutureFromDrain(*this, ctx, future, err);
            }
        } catch (...) {
            if (future) {
                auto* err = ctx->fromUTF8String("an unknown exception left the actor method");
                TransientPin pinErr(ctx, err);
                rejectFutureFromDrain(*this, ctx, future, err);
            }
        }

        setCurrentActor(nullptr);

        if (yielded) {
            // Actor parked on a future; suspended state already saved.
            // finishDrain (via DrainGuard) will keep the registry anchor.
            // Remaining mailbox messages (if any) stay queued — when the
            // future settles, schedule() re-enqueues the actor and we
            // resume + drain in the next turn.
            drainGuard.suspended = true;
            return true;
        }
        // Loop: try the next message in the mailbox.
    }
    return true;
}


void STRuntime::finishDrain(proto::ProtoContext* ctx,
                            const proto::ProtoObject* actor,
                            bool suspended) {
    if (!actor) return;

    // Drive the 3-state `__sched__` flag to its turn-end resolution. The flag
    // is 1 or 2 on entry (the actor was running this turn). There is no lock:
    // a concurrent SEND or future-settle calling schedule() either marks
    // 1->2 before our CAS 1->0 (so our CAS fails, we loop, see 2, re-queue)
    // or sees state 0 after our CAS and enqueues the actor itself.
    //
    // S51: the CAS alone is NOT the linearisation point. A sender that reads
    // state 2 returns without a CAS (schedule()), so nothing orders its
    // mailbox push against our CAS except fences: after each CAS that is
    // followed by a mailbox check (2->1 and 1->0 below) there is a seq_cst
    // fence, pairing with the one at the top of schedule(). Either the
    // sender's read sees our write (it CASes, and our next CAS fails or it
    // enqueues the actor itself), or our mailbox check sees its message.
    for (;;) {
        long long s = schedState(ctx, actor);
        if (s == 2) {
            // A wakeup arrived during the turn. Pre-fix this unconditionally
            // re-enqueued the actor, but the wakeup is just a flag — it does
            // NOT guarantee the mailbox has any unprocessed work. With the
            // F6 v5 drain-all-per-turn loop a single drainOne empties the
            // entire mailbox, so a 1->2 transition fired by a SEND that
            // happened BEFORE this drain even started is already covered
            // by the drain itself. Re-enqueuing then makes the worker pop
            // the actor again, popMailboxHead returns null, the drain loop
            // exits empty, and finishDrain runs a second time — pure
            // dispatch overhead with no work done.
            //
            // 2026-05-23 night: worker-stats on saturation_big revealed
            // EXACTLY this pattern (32 actors × 2 drains per actor =
            // 64 drains observed, half of them empty). The empty drain
            // also drives an extra workerSem.release inside enqueueReady
            // that wakes a parked worker for nothing.
            //
            // Fix: CAS 2 -> 1 first (claim exclusivity), THEN check the
            // mailbox. If a SEND races us with a new message, the SEND will
            // either see state 1 (and CAS 1 -> 2, which makes our 1 -> 0
            // transition fail and we loop back to handle the now-real
            // wakeup) or state 0 (after we release and the SEND enqueues
            // the actor itself). The check-then-CAS order is the
            // load-bearing invariant — checking the mailbox BEFORE
            // claiming exclusivity was a race that lost wakeups
            // (mt100k timed out at 30 s).
            if (casSchedState(ctx, actor, 2, 1)) {
                // S51: orders the 2->1 write before the mailbox check
                // (pairs with the fence at the top of schedule()).
                std::atomic_thread_fence(std::memory_order_seq_cst);
                // Won. Now safe to check the mailbox without racing the
                // OTHER SEND's mailbox-then-sched ordering: any concurrent
                // SEND that wins its 1 -> 2 transition will trap us at
                // the 1 -> 0 CAS below and force us back through the loop.
                //
                // 2026-05-24 bug fix: the original predicate was just
                // mailboxHasWork(actor) — releasing when empty. That LOST
                // WAKEUPS for a yielded actor whose awaited future had
                // ALREADY settled by the time the engine's FutureYield
                // handler tried to register the actor as a waiter:
                // appendFutureWaiter returns parked=0, the handler calls
                // schedule(actor) which marks state 1->2 ("please
                // re-schedule me to consume the value"), and the drain
                // exits suspended=true with mailbox still empty (it is the
                // FUTURE that has the value, not a new message). The empty
                // mailbox is a "stale" wakeup only when we are NOT in a
                // suspended state — a suspended drain whose state is 2 is
                // an explicit ask to re-enter (drainOne's resume path
                // observes __suspended_frame__ on the actor and reads the
                // settled value from __waiting_on__).
                //
                // Symptom of the lost wakeup: doYielding: in an actor
                // method, w >= 2, N >= 3 elements deadlocked because the
                // third iteration's settle-before-yield race lost the
                // re-schedule.
                if (mailboxHasWork(ctx, actor) || suspended) {
                    enqueueReady(ctx, actor);
                    SCHED_DIAG("finishDrain RE-QUEUE actor=" << actor
                        << (suspended ? " (suspended wakeup)" : " (mailbox)"));
                    return;
                }
                // Stale wakeup — try to release. If a SEND raced and
                // re-marked state to 2, the CAS fails and we loop back
                // to consume the now-real wakeup.
                if (casSchedState(ctx, actor, 1, 0)) {
                    unanchorActor(ctx, actor);
                    SCHED_DIAG("finishDrain RELEASE (stale wakeup) actor=" << actor);
                    return;
                }
                continue;  // raced — state went 1 -> 2, retry
            }
            continue;  // raced — state changed before our 2 -> 1
        }
        // s == 1 — turn owner, no wakeup marked yet. Release the flag.
        if (!casSchedState(ctx, actor, 1, 0)) continue;  // became 2 — loop
        // S51: orders the 1->0 write before the mailbox check (pairs with
        // the fence at the top of schedule()).
        std::atomic_thread_fence(std::memory_order_seq_cst);

        // Released (state 0). A SEND racing this CAS now sees 0 and enqueues
        // the actor itself; one that raced just before us marked 1->2 and the
        // CAS above would have failed. So from here we only need to handle
        // work this turn-owner already knows about: a completed turn whose
        // mailbox still holds messages (one turn drains one message).
        if (!suspended && mailboxHasWork(ctx, actor)) {
            // Re-claim and re-queue. If a concurrent schedule() already
            // re-claimed (0->1) and enqueued it, our CAS fails and we leave
            // it to them — enqueued exactly once either way.
            if (casSchedState(ctx, actor, 0, 1)) {
                enqueueReady(ctx, actor);
                SCHED_DIAG("finishDrain RE-QUEUE (backlog) actor=" << actor);
            }
            // Back on the ready queue (rooted by `__ready__`) — drop any
            // suspension anchor. A no-op for an actor that never suspended.
            unanchorActor(ctx, actor);
            return;
        }
        // Fully released.
        //   * suspended  — the actor is parked on a future, off the ready
        //     queue; anchor it in the live registry so it survives GC until
        //     the future's settle reschedules it (the 3-state flag turns
        //     that schedule() into an enqueue).
        //   * completed  — empty mailbox, nothing to run; drop any anchor.
        // anchorActor / unanchorActor are gated on the `__anchored__` flag,
        // so the common non-suspending turn pays only one cheap attribute
        // read here — no hex-string key, no registry mutation.
        if (suspended) anchorActor(ctx, actor);
        else           unanchorActor(ctx, actor);
        SCHED_DIAG("finishDrain RELEASE actor=" << actor
                   << (suspended ? " (suspended)" : ""));
        return;
    }
}

size_t STRuntime::scheduledCount() const {
    // Diagnostic / test accessor. Sum of all three priority-band
    // ReadyStack sizes — approximate only because each band's counter
    // is relaxed-atomic, but exact when no concurrent push/pop is in
    // flight (which is what every caller of this method assumes:
    // post-drain, single-thread).
    size_t n = 0;
    for (int band = 0; band < kNumPriorityBands; ++band) {
        n += impl_->readyStack[band].approxSize();
    }
    return n;
}

size_t STRuntime::workerCount() const {
    // The pool can grow while blocking I/O is in progress (enterBlockingIO).
    std::lock_guard<std::mutex> lock(impl_->workersMutex);
    return impl_->workers.size();
}

const proto::ProtoObject* STRuntime::newFuture(proto::ProtoContext* ctx) {
    auto* fut = const_cast<proto::ProtoObject*>(impl_->bootstrap.futureProto)
        ->newChild(ctx, /*isMutable=*/true);
    // F6 v3 E5: `fut` is a fresh mutable object held across one setAttribute
    // call. The sole caller (the engine actor SEND fast-path) runs on a sized
    // engine context, so the scratch region exists. Pin it.
    TransientPin pinFut(ctx, fut);

    // F6 v6 (2026-05-23 night): only stamp `__state__` here — that is the
    // attribute the settle-path CAS (setAttributeIfEqual) operates on, so
    // it has to live as an OWN attribute on the future before any settle
    // can find expected==0. `__value__` and `__error__` are set lazily by
    // the resolve/reject paths; while the future is pending, any read of
    // them falls through to the prototype chain and yields PROTO_NONE,
    // which is exactly the contract Future>>wait observes.
    //
    // Pre-fix newFuture did THREE setAttribute calls (state + value + error).
    // Each setAttribute on a mutable object COWs the attribute SparseList
    // tree, the ProtoObjectCell, and the shard root — three allocations per
    // call, nine per newFuture. With mt100a issuing 100 K SEND_* (one
    // newFuture each) that's 900 K extra cell allocs per run.
    // setAttribute on the freshly-built mutable saves two-thirds of that.
    const proto::ProtoString* stateKey =
        impl_->bootstrap.sym.state;
    fut->setAttribute(ctx, stateKey, ctx->fromLong(0));  // 0 = pending
    // No per-future mutex / condition_variable. The future state machine is
    // lock-free: resolve/reject claim the settlement with an attribute CAS
    // (ProtoObject::setAttributeIfEqual), and Future>>wait polls __state__
    // with a GC-safe bounded sleep. See future_prims.cpp.
    return fut;
}

namespace {
// Set (release) before the first actor proxy is built, never cleared. A
// thread that holds a proxy got its pointer through some synchronisation
// after that store (the proxy is published by protoCore or a queue), so its
// acquire load sees true: a proxy can never be taken for a plain object.
std::atomic<bool> g_actorsCreated{false};
} // namespace

void STRuntime::noteActorCreated() {
    g_actorsCreated.store(true, std::memory_order_release);
}

bool STRuntime::isActor(proto::ProtoContext* ctx,
                        const proto::ProtoObject* obj) const {
    if (!obj || obj == PROTO_NONE) return false;
    if (!g_actorsCreated.load(std::memory_order_acquire)) return false;
    const proto::ProtoString* wrappedKey =
        impl_->bootstrap.sym.wrapped;
    auto* w = obj->getOwnAttributeDirect(ctx, wrappedKey);
    return (w != nullptr && w != PROTO_NONE);
}

// Track 4 (T4-a): Locate the standard-library `lib/` directory holding the
// stdlib `.st` modules (lib/stream.st, lib/math.st, ...).
//
// Discovery scheme (first hit wins):
//   1. $PROTOST_LIB — an explicit override pointing straight at a `lib/` dir.
//   2. Derived from the executable's own location, on Linux, macOS and Windows:
//      probe <dir-of-exe>/lib, <dir-of-exe>/../lib, <dir-of-exe>/../../lib, and
//      the installed layouts <dir-of-exe>/../share/protoST/lib and
//      <dir-of-exe>/share/protoST/lib. A dev build runs `build/protost`, so
//      `../lib` resolves the project `lib/`; an installed `bin/protost` finds
//      `<prefix>/share/protoST/lib` (where the install rules place the stdlib
//      `.st` modules); the last candidate covers a flat Windows install
//      directory, which has no bin/ level.
//   3. <cwd>/lib — convenient when running from a project checkout.
// Returns "" if no `lib/` directory is found.

// Absolute path of the running executable, or "" when it cannot be determined.
//
// Ported from protoPython's getExecutablePath() (protoPython/src/runtime/
// main.cpp) with two corrections: a Linux readlink() that exactly fills the
// buffer may have truncated the path, so that result is rejected rather than
// returned as if it were complete; and _NSGetExecutablePath may hand back a
// path containing "." or ".." components or an unresolved symlink, so the
// caller normalises what it gets.
static std::string executablePath() {
#if defined(__linux__)
    char buffer[PATH_MAX];
    const ssize_t count = ::readlink("/proc/self/exe", buffer, sizeof(buffer));
    if (count > 0 && count < static_cast<ssize_t>(sizeof(buffer)))
        return std::string(buffer, static_cast<std::size_t>(count));
#elif defined(_WIN32)
    // The UTF-16 name, returned as UTF-8 like every other path in protoST.
    wchar_t buffer[32768];
    const DWORD count = ::GetModuleFileNameW(nullptr, buffer, 32768);
    if (count > 0 && count < 32768) {
        const int n = ::WideCharToMultiByte(CP_UTF8, 0, buffer, static_cast<int>(count),
                                            nullptr, 0, nullptr, nullptr);
        std::string out(static_cast<std::size_t>(n), '\0');
        ::WideCharToMultiByte(CP_UTF8, 0, buffer, static_cast<int>(count),
                              out.data(), n, nullptr, nullptr);
        return out;
    }
#elif defined(__APPLE__)
    char buffer[PATH_MAX];
    uint32_t size = sizeof(buffer);
    if (::_NSGetExecutablePath(buffer, &size) == 0)
        return std::string(buffer);
#endif
    return "";
}

static std::string discoverStdlibDir();

const BytecodeModule& STRuntime::adoptModule(std::unique_ptr<BytecodeModule> module) {
    if (!module) throw std::invalid_argument("protoST: adoptModule needs a module");
    const BytecodeModule& adopted = *module;
    std::lock_guard<std::mutex> lock(impl_->modulesMu);
    module->markRuntimeOwned();
    impl_->loadedModules.push_back(std::move(module));
    return adopted;
}

std::vector<const BytecodeModule*> STRuntime::loadedModules() const {
    std::lock_guard<std::mutex> lock(impl_->modulesMu);
    std::vector<const BytecodeModule*> out;
    out.reserve(impl_->loadedModules.size());
    for (const auto& m : impl_->loadedModules) out.push_back(m.get());
    return out;
}

std::string STRuntime::stdlibDirectory() const { return discoverStdlibDir(); }

static std::string discoverStdlibDir() {
    namespace fs = std::filesystem;

    // 1. Explicit override.
    if (const char* env = std::getenv("PROTOST_LIB")) {
        if (env[0] != '\0') {
            std::error_code ec;
            fs::path p(env);
            if (fs::is_directory(p, ec)) return p.string();
        }
    }

    // 2. Derived from the executable location (Linux, macOS and Windows).
    {
        const std::string exeString = executablePath();
        if (!exeString.empty()) {
            std::error_code ec;
            fs::path exe = fs::weakly_canonical(fs::path(exeString), ec);
            if (ec) exe = fs::path(exeString);
            const fs::path dir = exe.parent_path();
            // The installed layouts come first, and they must: in an install
            // <prefix>/lib is the *library* directory (it holds libprotoCore),
            // so the generic "../lib" candidate below matches it and returns a
            // directory with no .st module in it. `bin/protost` then failed
            // with "module not found: stream" although the stdlib was
            // installed two directories away.
            const fs::path candidates[] = {
                // Installed layout: <prefix>/bin/protost ->
                // <prefix>/share/protoST/lib.
                dir.parent_path() / "share" / "protoST" / "lib",
                // Flat install directory (the Windows NSIS/ZIP layout).
                dir / "share" / "protoST" / "lib",
                // Development trees: build/protost -> ../lib is the project's.
                dir / "lib",
                dir.parent_path() / "lib",
                dir.parent_path().parent_path() / "lib",
            };
            // A fresh error_code per probe: reusing one across the loop lets a
            // failed call leave a stale error behind for the calls after it.
            for (const auto& c : candidates) {
                std::error_code probe;
                if (fs::is_directory(c, probe)) return c.string();
            }
        }
    }

    // 3. <cwd>/lib.
    {
        std::error_code ec;
        fs::path p = fs::current_path(ec) / "lib";
        if (!ec && fs::is_directory(p, ec)) return p.string();
    }

    return "";
}

// F5-M1: Resolve a logical module path to a filesystem path.
// Search order: cwd, $STPATH (colon-separated), active venv modules dir,
// and finally the standard-library `lib/` directory (T4-a). The user's cwd
// and $STPATH take precedence, so a user module can shadow a stdlib module.
std::string STRuntime::findModuleFile(const std::string& logicalPath) const {
    namespace fs = std::filesystem;

    // Ensure .st suffix.
    std::string name = logicalPath;
    if (name.size() < 3 || name.substr(name.size() - 3) != ".st") {
        name += ".st";
    }

    // 1. Current working directory.
    {
        std::error_code ec;
        fs::path p = fs::current_path(ec) / name;
        if (!ec && fs::exists(p)) return p.string();
    }

    // 2. $STPATH (colon-separated list of directories).
    if (const char* env = std::getenv("STPATH")) {
        std::string paths = env;
        size_t start = 0;
        while (start <= paths.size()) {
            size_t end = paths.find(':', start);
            std::string entry = (end == std::string::npos)
                ? paths.substr(start)
                : paths.substr(start, end - start);
            if (!entry.empty()) {
                fs::path p = fs::path(entry) / name;
                if (fs::exists(p)) return p.string();
            }
            if (end == std::string::npos) break;
            start = end + 1;
        }
    }

    // 3. Active venv's lib/protoST/modules/. Prefer the existing venv
    // discovery helper (walks parents looking for .venv/stenv.cfg, falls back
    // to $STENV); also accept a bare $STENV pointing directly at a venv dir.
    {
        std::string venv = venvDiscover("");
        if (venv.empty()) {
            if (const char* env = std::getenv("STENV")) venv = env;
        }
        if (!venv.empty()) {
            fs::path p = fs::path(venv) / "lib" / "protoST" / "modules" / name;
            if (fs::exists(p)) return p.string();
        }
    }

    // 4. Standard-library `lib/` directory (T4-a). Lowest precedence — a
    // same-named module in the cwd, $STPATH or the venv shadows the stdlib.
    {
        std::string libDir = discoverStdlibDir();
        if (!libDir.empty()) {
            fs::path p = fs::path(libDir) / name;
            if (fs::exists(p)) return p.string();
        }
    }

    return "";
}

// Memory policy (since 0.6.2): protoCore's adaptive heap controller
// (protoCore docs/GarbageCollector.md, "Adaptive heap controller"), as in
// protoPython, protoScala and protoClojure. The heap budget is 75 % of the
// smaller of physical memory and the process memory limit (cgroup on Linux,
// job object on Windows); a soft limit inside it, 128 MB at start, triggers
// the collections and grows only while the program waits for the collector.
// Memory is never returned to the operating system. Measured on 2026-10-11
// and 2026-10-12 (benchmarks/reports/): against the fixed limit below, the
// actor workloads run 10-27 % faster with about a third of the memory, and
// fib.st is unchanged -- once call entry became a safepoint (0.6.1), so that
// a program that only recurses hands its garbage to the collector at all.
//
// Precedence, highest first (tests/unit/test_heap_policy.cpp):
//   1. PROTOCORE_ADAPTIVE_HEAP=1: the controller, which protoCore enables at
//      the space's creation; PROTOCORE_HEAP_LIMIT_CELLS, when set, is its
//      budget.
//   2. PROTOCORE_HEAP_LIMIT_CELLS=<hard> or <soft>,<hard>: a fixed limit of
//      that many cells, which protoCore has already applied (0: no limit).
//   3. PROTOCORE_ADAPTIVE_HEAP=0: the fixed limit that was protoST's default
//      up to 0.6.1, 10M cells (640 MB), capped at a quarter of physical
//      memory. Measured on 2026-09-29: an allocating 3M-iteration loop peaks
//      at 0.8 GB under it; a 32M-cell ceiling made saturation_big 17 % slower,
//      since a fixed limit collects only near the ceiling.
//   4. Otherwise: the controller with its automatic budget.
//
// A live set that itself fills the budget or the limit is reported by
// protoCore through outOfMemoryCallback, after which it aborts; protoST ends
// the process first, with a message and exit status 3, so running out of
// memory never leaves a core dump.
namespace {
constexpr long long kCellBytes = 64;
constexpr long long kFixedHardCells = 10'000'000;            // 640 MB of cells

bool envEquals(const char* name, const char* value) {
    const char* v = std::getenv(name);
    return v && std::strcmp(v, value) == 0;
}

// The limit the out-of-memory report names: the controller's budget, or the
// fixed limit in force (STRuntime::heapCeilingCells).
long long heapCeilingCellsOf(const proto::ProtoContext* ctx) {
    if (ctx && ctx->space) {
        const proto::AdaptiveHeapStats stats = ctx->space->adaptiveHeapStats();
        if (stats.enabled) return static_cast<long long>(stats.hardCells);
        if (ctx->space->maxHeapSize > 0) return ctx->space->maxHeapSize;
    }
    const char* env = std::getenv("PROTOCORE_HEAP_LIMIT_CELLS");
    return env ? std::atoll(env) : kFixedHardCells;
}

proto::ProtoObject* reportOutOfMemory(proto::ProtoContext* ctx) {
    std::fflush(stdout);
    // protoCore calls this only when the live set itself does not fit: the
    // last collections reclaimed nothing.
    const long long cells = heapCeilingCellsOf(ctx);
    std::fprintf(stderr, "error: out of memory: the live objects fill the heap limit of %lld cells "
                         "(%lld MB) and the last collections reclaimed nothing. To allow more, set "
                         "PROTOCORE_HEAP_LIMIT_CELLS (each cell is 64 bytes), e.g. "
                         "PROTOCORE_HEAP_LIMIT_CELLS=%lld for %lld MB.\n",
                 cells, cells * kCellBytes / 1000000, cells * 4, cells * 4 * kCellBytes / 1000000);
    std::fflush(stderr);
    std::_Exit(3);
}

int fixedHardCells() {
    // The fixed ceiling, or a quarter of physical memory if that is smaller.
    long long cells = kFixedHardCells;
#if defined(_SC_PHYS_PAGES) && defined(_SC_PAGESIZE)
    const long pages = ::sysconf(_SC_PHYS_PAGES);
    const long pageSize = ::sysconf(_SC_PAGESIZE);
    if (pages > 0 && pageSize > 0)
        cells = std::min(cells, static_cast<long long>(pages) * pageSize / 4 / kCellBytes);
#elif defined(_WIN32)
    MEMORYSTATUSEX status;
    status.dwLength = sizeof(status);
    if (::GlobalMemoryStatusEx(&status) && status.ullTotalPhys > 0)
        cells = std::min(cells, static_cast<long long>(status.ullTotalPhys / 4 / kCellBytes));
#endif
    return static_cast<int>(std::min<long long>(cells, INT_MAX));
}
} // namespace

long long STRuntime::heapCeilingCells(const proto::ProtoContext* ctx) {
    return heapCeilingCellsOf(ctx);
}

void STRuntime::configureHeap(proto::ProtoSpace& space) {
    space.outOfMemoryCallback = reportOutOfMemory;
    // 1. protoCore enabled the controller at the space's creation.
    if (envEquals("PROTOCORE_ADAPTIVE_HEAP", "1")) return;
    // 2. protoCore applied the explicit fixed limit at the space's creation.
    if (std::getenv("PROTOCORE_HEAP_LIMIT_CELLS")) return;
    // 3. The pre-0.6.2 fixed limit.
    if (envEquals("PROTOCORE_ADAPTIVE_HEAP", "0")) {
        space.setHeapLimits(0, fixedHardCells());
        return;
    }
    // 4. The default.
    space.enableAdaptiveHeap();
}

std::string STRuntime::kernelManifestPath(std::string* problem) {
    namespace fs = std::filesystem;
    const std::string libDir = discoverStdlibDir();
    if (libDir.empty()) {
        if (problem) {
            const std::string exe = executablePath();
            *problem = "no standard-library directory was found (searched share/protoST/lib "
                       "and lib next to " + (exe.empty() ? std::string("the executable") : exe)
                       + ", then ./lib)";
        }
        return "";
    }
    const fs::path manifest = fs::path(libDir) / "kernel" / "00-manifest.txt";
    std::error_code ec;
    if (fs::is_regular_file(manifest, ec)) return manifest.string();
    if (problem) {
        const char* env = std::getenv("PROTOST_LIB");
        const bool fromEnv = env && env[0] != '\0' && fs::path(env) == fs::path(libDir);
        *problem = manifest.string() + " does not exist (standard-library directory "
                   + (fromEnv ? "named by PROTOST_LIB" : "found next to the executable or in ./lib")
                   + ")";
    }
    return "";
}

void STRuntime::publishNativeClasses() {
    const proto::ProtoObject* g = globals();
    if (!g) return;
    struct Sink { const proto::ProtoString* nameKey; std::vector<std::string> names; };
    Sink sink{impl_->bootstrap.sym.className, {}};
    g->processOwnAttributes(rootCtx(), &sink,
        [](proto::ProtoContext* c, void* self, const proto::ProtoString* key,
           const proto::ProtoObject* value) {
            auto* k = static_cast<Sink*>(self);
            if (!value || value == PROTO_NONE || value->isInteger(c) || value->isFloat(c)
                || value->asString(c))
                return;
            const proto::ProtoObject* own = value->getOwnAttributeDirect(c, k->nameKey);
            if (own && own != PROTO_NONE) k->names.push_back(key->toStdString(c));
        });
    Compiler::publishNativeClasses(sink.names);
}

// The kernel: protocol implemented in protoST source (lib/kernel/*.st), run
// at top level so the classes and methods it defines are ordinary globals, in
// the order listed by lib/kernel/00-manifest.txt. A runtime without a stdlib
// directory (an embedder that ships none) runs with the primitives alone.
void STRuntime::loadKernel() {
    namespace fs = std::filesystem;
    const std::string libDir = discoverStdlibDir();
    if (libDir.empty()) return;
    const fs::path kernelDir = fs::path(libDir) / "kernel";
    std::ifstream manifest(kernelDir / "00-manifest.txt");
    if (!manifest) return;
    std::string name;
    while (std::getline(manifest, name)) {
        if (name.empty() || name[0] == '#') continue;
        const fs::path file = kernelDir / name;
        std::ifstream in(file, std::ios::binary);
        if (!in) throw NativeError("kernel: cannot open " + file.string());
        std::stringstream ss; ss << in.rdbuf();
        Parser P(ss.str());
        auto ast = P.parseModule();
        if (!P.errors().empty()) {
            const auto& e = P.errors().front();
            throw NativeError("kernel: " + file.string() + ":" + std::to_string(e.line)
                                     + ":" + std::to_string(e.column) + ": " + e.message);
        }
        Compiler C;
        auto bc = C.compileModule(*ast);
        bc->setSourceName(file.string());
        if (C.hasErrors())
            throw NativeError("kernel: " + file.string() + ": " + C.errors().front());
        const BytecodeModule& module = *bc;
        {
            std::lock_guard<std::mutex> lock(impl_->modulesMu);
            bc->markRuntimeOwned();
            impl_->loadedModules.push_back(std::move(bc));
        }
        if (impl_->debugger.attached()) impl_->debugger.onModuleLoaded(rootCtx(), &module);
        try {
            runTopLevelEntry(module, rootCtx());
        } catch (const proto::ProtoException& ex) {
            throw NativeError("kernel: " + file.string() + ": "
                                     + describeProtoException(rootCtx(), ex));
        } catch (const std::exception& ex) {
            throw NativeError("kernel: " + file.string() + ": " + nativeErrorText(ex));
        }
        if (name == "fraction.st") captureFraction();
        if (name == "collection.st") captureNumericInterval();
    }
    // From here on, classes are declared by user code (see __subclassNamed:).
    if (auto* g = globals()) {
        g->setAttribute(rootCtx(), proto::ProtoString::createSymbol(rootCtx(), "__kernel_loaded__"),
                        PROTO_TRUE);
    }
    // The kernel's Exception>>isResumable, before any user code can redefine
    // it (Bootstrap::kernelIsResumable). Pinned in the live registry, the
    // runtime's single GC root, for the runtime's whole lifetime: it stays
    // reachable after a redefinition replaces it on Exception, and no user
    // code can reach or unpin it. Without a registry (no root to pin it in)
    // it is not captured, and resume: always sends isResumable.
    Bootstrap& b = impl_->bootstrap;
    const proto::ProtoObject* m = b.exceptionProto
        ? b.exceptionProto->getAttribute(rootCtx(), b.sym.isResumable) : nullptr;
    if (m && m != PROTO_NONE && impl_->liveRegistry) {
        const_cast<proto::ProtoObject*>(impl_->liveRegistry)
            ->setAttribute(rootCtx(), ptrRegistryKey(rootCtx(), m), m);
        b.kernelIsResumable = m;
    }
    // The kernel's UnsetConstantError (Bootstrap::unsetConstantErrorClass),
    // pinned the same way. From here on M14 is signalled through it and the
    // reserved global cannot be rebound (explicit-state spec §6.9).
    const proto::ProtoObject* g = globals();
    const proto::ProtoObject* uce = (g && b.sym.unsetConstantErrorName)
        ? g->getOwnAttributeDirect(rootCtx(), b.sym.unsetConstantErrorName) : nullptr;
    if (uce && uce != PROTO_NONE && impl_->liveRegistry) {
        const_cast<proto::ProtoObject*>(impl_->liveRegistry)
            ->setAttribute(rootCtx(), ptrRegistryKey(rootCtx(), uce), uce);
        b.unsetConstantErrorClass = uce;
    }
}

// The kernel's NumericInterval (Bootstrap::numericIntervalClass), pinned in
// the live registry as the classes loadKernel captures are: the only receiver
// __immutableIntervalFrom:to:by: accepts, whatever the global is bound to
// later. Marked as a kernel class whose own instances are born immutable
// (S59). Called right after collection.st, which declares it, so a later
// kernel file may build a non-native range at load time (N5).
void STRuntime::captureNumericInterval() {
    Bootstrap& b = impl_->bootstrap;
    const proto::ProtoObject* g = globals();
    const proto::ProtoObject* ni = g
        ? g->getOwnAttributeDirect(rootCtx(), proto::ProtoString::createSymbol(rootCtx(), "NumericInterval"))
        : nullptr;
    if (!ni || ni == PROTO_NONE || !impl_->liveRegistry) return;
    const_cast<proto::ProtoObject*>(impl_->liveRegistry)
        ->setAttribute(rootCtx(), ptrRegistryKey(rootCtx(), ni), ni);
    b.numericIntervalClass = ni;
    markKernelValueClass(*this, rootCtx(), ni);
}

// The kernel's Fraction (Bootstrap::fractionClass), captured as
// captureNumericInterval captures NumericInterval: the class
// __immutableNumerator:denominator: builds, whatever the global is bound to
// later, marked as a kernel class whose own instances are born immutable
// (0.20.2). Called right after fraction.st, so every Fraction a later kernel
// file makes at load time is born immutable too.
void STRuntime::captureFraction() {
    Bootstrap& b = impl_->bootstrap;
    const proto::ProtoObject* g = globals();
    const proto::ProtoObject* fr = g
        ? g->getOwnAttributeDirect(rootCtx(), proto::ProtoString::createSymbol(rootCtx(), "Fraction"))
        : nullptr;
    if (!fr || fr == PROTO_NONE || !impl_->liveRegistry) return;
    const_cast<proto::ProtoObject*>(impl_->liveRegistry)
        ->setAttribute(rootCtx(), ptrRegistryKey(rootCtx(), fr), fr);
    b.fractionClass = fr;
    markKernelValueClass(*this, rootCtx(), fr);
}

// F5-M1: Read, parse, compile, and execute a module file. Wraps the classes
// the module declared as attributes of a fresh ProtoObject and returns it.
const proto::ProtoObject* STRuntime::loadModuleFromFile(
    proto::ProtoContext* ctx, const std::string& filePath, const std::string& logicalName) {
    return atEmbedderBoundary(ctx, [&] {
        // K18: see EntryContext (ExecutionEngine.h).
        EntryContext entry(*this, ctx);
        return entry.leave(loadModuleFromFileImpl(entry.ctx(), filePath, logicalName));
    });
}

const proto::ProtoObject* STRuntime::loadModuleFromFileImpl(
    proto::ProtoContext* ctx,
    const std::string& filePath,
    const std::string& logicalName)
{
    namespace fs = std::filesystem;
    if (!fs::exists(filePath)) {
        throw NativeError("module file not found: " + filePath);
    }

    // Read the file.
    std::ifstream f(filePath, std::ios::binary);
    if (!f) {
        throw NativeError("module open failed: " + filePath);
    }
    std::stringstream ss; ss << f.rdbuf();
    std::string src = ss.str();

    // Parse.
    Parser P(src);
    auto ast = P.parseModule();
    if (!P.errors().empty()) {
        std::string msg = "module parse errors in " + logicalName + ":";
        for (auto& e : P.errors()) {
            msg += "\n  " + std::to_string(e.line) + ":"
                 + std::to_string(e.column) + " " + e.message;
        }
        throw NativeError(msg);
    }

    // Compile.
    Compiler C;
    auto bc = C.compileModule(*ast);
    // F8-1: stamp the source file path so the debugger can map this
    // module (and its sub-blocks) back to a source file.
    bc->setSourceName(filePath);
    if (C.hasErrors()) {
        std::string msg = "module compile errors in " + logicalName + ":";
        for (auto& s : C.errors()) msg += "\n  " + s;
        throw NativeError(msg);
    }

    // F5-M3: Retain the compiled BytecodeModule for the runtime's lifetime so
    // method __bc_ptr__ pointers into its block storage remain valid across
    // subsequent sends. Without this the bc would be destroyed at function
    // return and any later send on a class declared by the module would
    // dereference freed memory.
    //
    // D28: retained BEFORE the top level runs. A top level that raises after
    // declaring a class or method has already published it in the globals,
    // and an importer that handles the error keeps running and may use it;
    // freeing the bytecode on that path left those methods dangling. The
    // unique_ptr moves into the list, the module itself does not, so the
    // reference stays valid.
    const BytecodeModule& module = *bc;
    {
        std::lock_guard<std::mutex> lock(impl_->modulesMu);
        bc->markRuntimeOwned();
        impl_->loadedModules.push_back(std::move(bc));
    }
    // The debugger arms the module's breakpoints before its top level runs.
    if (impl_->debugger.attached()) impl_->debugger.onModuleLoaded(ctx, &module);

    // Execute the module's top-level (registers classes/methods in globals).
    // D26: on the caller's context, not the root context — this may run on a
    // thread other than the one that owns the runtime.
    // D28: through runModuleTopLevel, not runTopLevel — an Error the module
    // raises may be handled by the importer, and the resulting unwind (or
    // retry, or non-local return) must reach the importer's frames unchanged.
    // It leaves this function before the module object is built, and
    // importModuleFile's guard then drops the loading entry uncached.
    runModuleTopLevel(module, ctx);

    // Build the module wrapper: a fresh mutable child of objectProto whose
    // attributes name the classes the module declared.
    auto* moduleObj = const_cast<proto::ProtoObject*>(impl_->bootstrap.objectProto)
        ->newChild(ctx, /*isMutable=*/true);
    // F6 v3 E5: `moduleObj` is held across the class-binding loop, which
    // interns a fresh symbol and runs getAttribute + setAttribute per class.
    // Pin it. The prior runModuleTopLevel run already sized `ctx`.
    TransientPin pinModuleObj(ctx, moduleObj);
    auto* g = globals();

    for (const auto& [className, info] : C.classes()) {
        (void)info;  // metadata; only the name is used here.
        if (className.empty() || className[0] == '_') continue;
        auto* classSym = proto::ProtoString::createSymbol(ctx, className.c_str());
        // F6 v3 E5: `classSym` is freshly interned and held across the
        // getAttribute + setAttribute below — pin it per iteration.
        TransientPin pinClassSym(
            ctx, reinterpret_cast<const proto::ProtoObject*>(classSym));
        auto* classObj = g->getAttribute(ctx, classSym);
        if (classObj && classObj != PROTO_NONE) {
            moduleObj->setAttribute(ctx, classSym, classObj);
        }
    }

    return moduleObj;
}

// F5-M2: cached module loader. Repeated calls for the same logical path
// return the same ProtoObject (keyed by the canonical absolute filesystem
// path so two distinct logical names that resolve to the same file share
// a single module instance — sys.modules-style).
const proto::ProtoObject* STRuntime::loadModule(proto::ProtoContext* ctx, const std::string& logicalPath) {
    auto path = findModuleFile(logicalPath);
    if (path.empty()) {
        throw NativeError("module not found: " + logicalPath);
    }
    return importModuleFile(ctx, path, logicalPath);
}

// S6: the single entry point that runs a module's top level. Both `Import
// from:` (through STModuleProvider) and loadModule come here, from any thread.
//
// Exactly-once: the first caller for a module records itself in
// `modulesLoading` and runs the top level with no lock held (it executes code
// and allocates). A caller arriving meanwhile waits on `modulesCv` until that
// entry disappears, then re-checks: normally the module is cached by then; if
// the load failed nothing was cached, and the waiter loads it itself (a failed
// import is not cached, so the error is reported to every importer). The cache
// insert and the removal of the loading entry happen in one critical section,
// so a woken waiter never sees "neither loaded nor loading" for a module that
// loaded successfully.
//
// Cycles: waiting for a module whose load is — directly or through a chain of
// other waiting threads — held by this very thread can never finish. Before
// waiting, the caller follows owner -> module it waits for -> that module's
// owner; reaching itself means an import cycle, reported as an error. All
// edges change under `modulesMu`, so the check sees a consistent graph and the
// thread that would close a cycle is the one that detects it.
//
// GC safety: the wait runs in a protoCore unmanaged region opened before
// `modulesMu` is taken, so a waiting thread counts as parked and never stalls
// a stop-the-world collection that the loading thread triggers, and the lock
// is released before the region's exit can park. Every other use of
// `modulesMu` covers container operations only. A cached module is
// anchored in the live registry before it is published, so a waiter that
// parks for a collection on its way out still receives a live object.
const proto::ProtoObject* STRuntime::importModuleFile(
    proto::ProtoContext* ctx, const std::string& filePath, const std::string& logicalName) {
    return atEmbedderBoundary(ctx, [&] {
        // K18: an import requested on a context that is not protoST's own (a
        // UMD import from another runtime's frame, a host's context in guest
        // mode) runs on a child context of it; see EntryContext
        // (ExecutionEngine.h).
        EntryContext entry(*this, ctx);
        return entry.leave(importModuleFileImpl(entry.ctx(), filePath, logicalName));
    });
}

const proto::ProtoObject* STRuntime::importModuleFileImpl(
    proto::ProtoContext* ctx,
    const std::string& filePath,
    const std::string& logicalName)
{
    // Use the absolute resolved path as cache key for canonical identity.
    namespace fs = std::filesystem;
    const std::string canonical = fs::absolute(filePath).string();
    const std::thread::id self = std::this_thread::get_id();

    while (true) {
        {
            std::lock_guard<std::mutex> lock(impl_->modulesMu);
            auto cached = impl_->moduleCache.find(canonical);
            if (cached != impl_->moduleCache.end()) return cached->second;

            auto loading = impl_->modulesLoading.find(canonical);
            if (loading == impl_->modulesLoading.end()) {
                impl_->modulesLoading.emplace(canonical, self);
                break;  // this thread runs the top level
            }

            for (std::thread::id owner = loading->second;;) {
                if (owner == self) {
                    throw NativeError(
                        "cyclic module import: " + logicalName);
                }
                auto waiting = impl_->modulesWaiting.find(owner);
                if (waiting == impl_->modulesWaiting.end()) break;
                auto next = impl_->modulesLoading.find(waiting->second);
                if (next == impl_->modulesLoading.end()) break;
                owner = next->second;
            }
            impl_->modulesWaiting[self] = canonical;
        }

        {
            proto::ProtoContext::UnmanagedScope unmanaged(ctx);
            std::unique_lock<std::mutex> lock(impl_->modulesMu);
            impl_->modulesCv.wait(lock, [&] {
                return impl_->modulesLoading.find(canonical)
                    == impl_->modulesLoading.end();
            });
            impl_->modulesWaiting.erase(self);
        }
    }

    // Releases the loading entry and wakes the waiters if the load does not
    // complete — a parse, compile or runtime error, or any control-flow unwind
    // (such as FutureYield) out of the module's top level.
    struct LoadingEntryGuard {
        Impl* impl;
        const std::string* key;
        bool active;
        ~LoadingEntryGuard() {
            if (!active) return;
            {
                std::lock_guard<std::mutex> lock(impl->modulesMu);
                impl->modulesLoading.erase(*key);
            }
            impl->modulesCv.notify_all();
        }
    } guard{impl_.get(), &canonical, true};

    const proto::ProtoObject* mod = loadModuleFromFileImpl(ctx, filePath, logicalName);
    // registryAdd allocates; hold `mod` across it.
    TransientPin pinMod(ctx, mod);
    registryAdd(ctx, mod);
    {
        std::lock_guard<std::mutex> lock(impl_->modulesMu);
        impl_->moduleCache.emplace(canonical, mod);
        impl_->modulesLoading.erase(canonical);
        guard.active = false;
    }
    impl_->modulesCv.notify_all();
    return mod;
}

// T5-a: consumer-side cross-language interop.
//
// protoST's constructor sets the space's resolution chain to just
// `["provider:<GUID>"]` — its own UMD provider (K1). protoCore's getImportModule walks
// that chain entry-by-entry; for a `provider:<key>` entry it looks the key up
// in the global ProviderRegistry. A foreign runtime's provider (protoJS,
// protoPython, or a test stand-in) may be *registered* with the registry, but
// it is never *reached* unless its spec is in this space's chain. This method
// closes that gap: it appends a foreign provider spec to the chain, leaving
// protoST's own first so a same-named protoST module still shadows a foreign
// one. The filesystem fallback that getImportModule applies after the chain is
// unchanged.
void STRuntime::addModuleProviderToChain(const std::string& providerSpec) {
    if (providerSpec.empty()) return;
    auto* ctx = impl_->rootCtx;

    // The current chain is a ProtoList of ProtoString specs. Read it back,
    // scan for an existing identical entry (idempotency), and append if absent.
    const proto::ProtoObject* chainObj = impl_->space.getResolutionChain();
    const proto::ProtoList* chain =
        (chainObj && chainObj != PROTO_NONE) ? chainObj->asList(ctx) : nullptr;
    if (!chain) chain = ctx->newList();

    proto::proto_ulong n = chain->getSize(ctx);
    for (proto::proto_ulong i = 0; i < n; ++i) {
        const proto::ProtoObject* e = chain->getAt(ctx, listIndex(i));
        const proto::ProtoString* es = e ? e->asString(ctx) : nullptr;
        if (es && es->toStdString(ctx) == providerSpec) {
            return;  // already present — nothing to do
        }
    }

    const proto::ProtoList* updated =
        chain->appendLast(ctx, ctx->fromUTF8String(providerSpec.c_str()));
    impl_->space.setResolutionChain(updated->asObject(ctx));
}

} // namespace protoST
