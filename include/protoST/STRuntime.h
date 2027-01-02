#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Set by CMake from project(VERSION); the fallback serves out-of-tree builds.
#ifndef PROTOST_VERSION
#define PROTOST_VERSION "0.4.0"
#endif
#include <cstddef>
#include <memory>
#include <string>

// Forward declarations to avoid dragging protoCore headers into the public include.
namespace proto {
    class ProtoSpace;
    class ProtoContext;
    class ProtoObject;
    class ProtoRootSet;
    class ProtoString;
    class ProtoMPSCQueue;
}

namespace protoST { class DebuggerRuntime; }

namespace protoST {

class BytecodeModule;
class ExecutionEngine;
class TimerService;
struct Bootstrap;

class STRuntime {
public:
    STRuntime();

    // A runtime that runs in another runtime's ProtoSpace instead of creating
    // its own: one ProtoSpace per process, protoCore's recommended model.  Use
    // it when protoST is loaded as a guest of a host runtime (a protoScala
    // program importing protoST modules, for example): values of both
    // runtimes are cells of one heap, collected by one collector.  The host's
    // heap policy, out-of-memory callback, primitive prototype slots and
    // resolution chain are left alone (protoST resolves its own sends to
    // primitive values through its own prototypes, Bootstrap.h methodHolder,
    // and adds `provider:st` to the chain).  Construct it on the host's main
    // thread after the host, and destroy it before the host's space.
    explicit STRuntime(proto::ProtoSpace& hostSpace);
    ~STRuntime();

    // True when this runtime created its ProtoSpace, false when it runs in a
    // host's (STRuntime(proto::ProtoSpace&)).
    bool ownsSpace() const;
    STRuntime(const STRuntime&) = delete;
    STRuntime& operator=(const STRuntime&) = delete;

    proto::ProtoSpace*   space()         const;
    proto::ProtoContext* rootCtx()       const;

    // True when the calling thread is the one that constructed this runtime,
    // which is the only thread that may allocate on `rootCtx` (D26). Track Y:
    // a cross-runtime import has no context of its own in this space, so
    // STModuleProvider runs the load on `rootCtx` and uses this to refuse,
    // with a clear message, a call from any other thread.
    bool isOwnerThread() const;

    // True on a thread of this runtime's worker pool. A wait there with no
    // current actor (in a callback a settle runs on the worker) must not use
    // the main-thread wait (markMainWaitingOn), whose one slot belongs to the
    // thread running the program.
    bool isWorkerThread() const;

    // The source modules loaded so far (the kernel files, imported modules),
    // in load order. They live as long as the runtime. For the debugger.
    std::vector<const BytecodeModule*> loadedModules() const;

    // Hands `module` to the runtime, which keeps it until it is destroyed, and
    // answers it, to run with runTopLevel. The classes and methods a module
    // defines run its code for as long as the runtime lives; a module the
    // runtime owns needs no care from the embedder, and the closures over it
    // share their code cell (src/runtime/BlockCode.h). The protost executable
    // and the REPL hand over every module they run.
    const BytecodeModule& adoptModule(std::unique_ptr<BytecodeModule> module);
    // The stdlib directory this runtime loads its kernel and library modules
    // from ("" when there is none).
    std::string stdlibDirectory() const;
    proto::ProtoRootSet* asyncRootSet()  const;
    // A number no other STRuntime of this process has had, for caches that
    // must tell runtimes apart (a runtime's address can be reused).
    std::uint64_t serial() const noexcept { return serial_; }

    // Mutable globals namespace (PUSH_GLOBAL / STORE_GLOBAL). Allocated at
    // STRuntime construction as a mutable child of objectProto, with "Object"
    // pre-registered so that `Object subclass: ...` compiles can resolve it.
    proto::ProtoObject*  globals()       const;

    // Access to the bootstrap prototype set (Object/Number/...).
    const Bootstrap& bootstrap() const;

    // Access to the debugger runtime (attach state + session entry).
    DebuggerRuntime& debugger();

    // Convert a BytecodeModule constant pool entry to a ProtoObject (lazy materialisation).
    // `ctx` must be the calling thread's own context: heap literals (strings
    // longer than six bytes, Floats, large integers) are allocated on it, and
    // a context's allocator is not thread-safe (D26).
    const proto::ProtoObject* materialize(proto::ProtoContext* ctx,
                                          const BytecodeModule& m,
                                          size_t constIdx) const;

    // Run a module against the runtime; returns the final value (top of stack at RETURN_TOP).
    // The one-argument form runs on the root context, so it must be called
    // from the thread that owns the runtime (the main thread). Code running
    // on another thread — an actor method that imports a module — passes its
    // own context to the two-argument form.
    //
    // The module stays the caller's, and must outlive this runtime: every
    // class and method it defines stays in the globals and runs the module's
    // code (closures borrow their module, src/runtime/BlockCode.h), on any
    // thread, until the runtime is destroyed. Keep it alive while the runtime
    // lives (the REPL retains each line's module), or load it from a file
    // (loadModuleFromFile), which keeps it for the runtime's lifetime.
    //
    // An unhandled exception leaves as the proto::ProtoException carrying it
    // (protoCore's unified exceptions), with one exception (KNOWN_ISSUES
    // K20): when this runtime owns its space (`STRuntime()`) and the call is
    // the embedder's -- on protoST's own context, with no protoST code
    // running on the thread -- it leaves as a self-contained
    // protoST::STUncaughtError (a std::runtime_error, STUncaughtError.h), so
    // it may outlive the runtime. loadModuleFromFile, importModuleFile and
    // loadModule follow the same rule.
    const proto::ProtoObject* runTopLevel(const BytecodeModule& m);
    const proto::ProtoObject* runTopLevel(const BytecodeModule& m,
                                          proto::ProtoContext* ctx);

    // F6 actor scheduler — single-thread MVP.
    // schedule() is idempotent for already-scheduled actors.
    //
    // F6 v3 E2b: `ctx` is the calling thread's context — used to anchor the
    // actor in the live-registry GC root (registryAdd) so it survives GC
    // while it sits in the readyQueue. Each worker / foreground caller passes
    // its own context, so the key-string allocation never races on a shared
    // per-thread allocation cache.
    void schedule(proto::ProtoContext* ctx, const proto::ProtoObject* actor);
    // K18: drainOne, runOneTask, workerLoop, spawnWorker and acquireMainWait
    // are protoST-INTERNAL entry points. They run protoST code (or block) on
    // `ctx` directly, WITHOUT the EntryContext guard that runTopLevel(m, ctx),
    // importModuleFile, loadModuleFromFile and __st_send__ apply to a context
    // that is not protoST's own, so `ctx` must be one protoST runs on: a
    // worker thread's root context (st_worker_main) or an engine context (the
    // Future wait primitive). Embedders must not call them; another runtime's
    // frame context passed here would have its locals overwritten by protoST's
    // frames and pins (KNOWN_ISSUES K18).
    bool drainOne(proto::ProtoContext* ctx);   // returns true if a message was processed
    // S48: the bounded form a wait that helps (waitHelping) runs: a queued
    // task, or ONE message of one ready actor (or the resumption of one
    // suspended method), then it returns, so the waiter checks its own Future
    // after every message. drainOne, run by a worker that waits for nothing,
    // runs the popped actor's whole mailbox in one turn, including messages
    // the actor sends itself meanwhile (F6 v5). Order and the single runner
    // are the same in both: the messages left go to `__pending__`, ahead of
    // the queue, and finishDrain re-queues the actor. Same K18 note.
    bool helpOne(proto::ProtoContext* ctx);
    size_t scheduledCount() const;              // size of ready queue (for testing)

    // F6 v2 T2: entry called by the managed worker ProtoThread spawned in the
    // constructor. Loops on the scheduler cv, calling drainOne() until shutdown
    // is requested by the destructor. Public for the C-style ProtoMethod
    // trampoline; embedders should not invoke this directly.
    // protoST-internal, no EntryContext: see the K18 note at drainOne.
    void workerLoop(proto::ProtoContext* ctx);
    bool spawnWorker(proto::ProtoContext* ctx);

    // F6 v4 (2026-05-23): event-driven main-thread Future-wait primitives.
    //
    // Replaces the previous sleep-poll / spin in `prim_Future_wait`. The
    // non-actor caller of Future>>wait calls (in order):
    //   markMainWaitingOn(future);   // tell settlers which future we wait for
    //   acquireMainWait(ctx);        // park until that future's settler releases
    //   ... loop until state observed non-pending ...
    //   markMainWaitingOn(nullptr);  // before returning
    //
    // The settler of every future calls `notifyMainWaiterIfFor(future)`
    // after publishing the new state; the check is one atomic load, the
    // release at most one futex syscall when the main is actually parked
    // ON THIS future. Unrelated settles incur zero cost — they read the
    // pointer, see it doesn't match, exit.
    //
    // `acquireMainWait` blocks in a protoCore unmanaged region on `ctx`, which
    // must be the calling thread's own context: the waiter counts as parked
    // for the stop-the-world quorum while it waits.
    void markMainWaitingOn(const proto::ProtoObject* future);
    // protoST-internal, no EntryContext: see the K18 note at drainOne.
    void acquireMainWait(proto::ProtoContext* ctx);
    void notifyMainWaiterIfFor(const proto::ProtoObject* future);

    // Publish a task for the worker pool: "run this on a worker". The task
    // list is `liveRegistry.__tasks__` (a ProtoList, FIFO, CAS-appended), so
    // the collector reaches every queued task; one worker semaphore permit is
    // released per task. Every drainOne runs a queued task before it looks
    // for an actor turn. A task is a ProtoObject of one of two kinds:
    //   * resume: `__resume__` = true and `__actor__` -- the actor is
    //     scheduled (its suspended turn resumes);
    //   * timer settle: `__timeout__` (true or false) and `__future__` -- the
    //     Future is rejected with a new TimeoutError (true: the kernel's
    //     Future>>__timedOutAfter: builds it, on the worker, from the task's
    //     `__ms__`) or resolved with nil
    //     (false), unless it settled first. Built by TimerService.
    // A task of any other shape is an internal error, reported by the worker.
    // `ctx` is the calling thread's own context. O(log N_tasks) per append.
    void enqueueTask(proto::ProtoContext* ctx, const proto::ProtoObject* task);

    // Take one task from `__tasks__` (enqueueTask) and run it on `ctx`, the
    // calling thread's own context. Answers false when there is none. Called
    // first by drainOne, and alone by a worker waiting past the helping cap
    // (waitHelping, future_prims.cpp), which must still let deadlines fire.
    // protoST-internal, no EntryContext: see the K18 note at drainOne.
    bool runOneTask(proto::ProtoContext* ctx);

    // The runtime's timer service (Future after: / within:), whose thread is
    // started on first use and joined by the destructor.
    TimerService& timerService();

    // Build and enqueue a resume-task (no selector / args / future-to-settle —
    // just `__actor__` = actor and `__resume__` = TRUE). Pushed by the settler
    // of a future that has one or more parked waiter actors; workers pick it
    // up, acquire the actor lock, and restore the suspended frame.
    void enqueueResumeTask(proto::ProtoContext* ctx, const proto::ProtoObject* actor);

    // F6 v2 T7: how many worker threads were actually spawned by the
    // constructor. Reflects PROTOST_WORKERS / hardware_concurrency selection
    // and is used by tests to skip the wall-clock parallelism proof when
    // running on a single-core CI.
    size_t workerCount() const;

    // Blocking I/O on a worker (lib/kernel/io.st, lib/net.st). A worker that
    // blocks in a read, an accept or a child process still occupies its
    // thread, so a pool of N workers with N actors waiting for replies could
    // not run the actors that would send them. enterBlockingIO adds a worker
    // when fewer than the configured number would remain free (up to a cap);
    // leaveBlockingIO ends the accounting. Called with the caller's context,
    // before its UnmanagedScope. Both are no-ops off the worker pool;
    // enterBlockingIO answers whether leaveBlockingIO must be called.
    bool enterBlockingIO(proto::ProtoContext* ctx);
    void leaveBlockingIO();

    // S40: a worker whose wait nested in a block reached the helping cap
    // (future_prims.cpp, waitHelping) runs no more actor turns on its stack,
    // so it is blocked for the pool as a worker in I/O is: enterCappedWait
    // adds a worker on the same terms as enterBlockingIO and counts the
    // thread as capped until leaveCappedWait. Called once per thread (the
    // outermost capped wait on it), never nested.
    bool enterCappedWait(proto::ProtoContext* ctx);
    void leaveCappedWait();

    // S40: proving that no actor turn can ever run again. A capped wait that
    // finds its own chain of waits ending at an actor message that has not
    // started cannot tell, alone, whether something else will still release
    // it; the runtime decides from pool-wide state, in rounds ("epochs"):
    //  * every event that could release a capped wait while a thread is
    //    capped (a Future settled, a task queued or finished, a timer
    //    scheduled, a thread entering or leaving the capped state, the program
    //    thread parking in its wait) first calls noteProgress, which ends the
    //    current epoch;
    //  * each capped thread, idle in its wait, reads the epoch
    //    (quiescenceEpoch), walks its chain, and, finding it stuck, confirms
    //    that epoch (confirmStuck), once per thread;
    //  * the thread whose confirmation completes the epoch, with the pool at
    //    its ceiling, every worker capped, no timer pending, no task queued
    //    or running, the program thread parked in its wait and no foreign
    //    caller ever seen, ends the epoch itself and answers true: it alone
    //    signals the deadlock. If any event happened meanwhile the epoch has
    //    changed and the confirmation does not count.
    // deadlockPossible is the cheap pre-check (atomics only) done before a
    // chain walk.
    void noteProgress();
    std::uint64_t quiescenceEpoch() const;
    bool deadlockPossible() const;
    // Why the pool cannot grow, with its size, for the deadlock message
    // (its maximum, a worker that could not be created, or shutdown).
    std::string poolCeilingReason() const;
    bool confirmStuck(proto::ProtoContext* ctx, std::uint64_t epoch);
    // A task whose thread now waits (waitHelping inside a callback) is not
    // running for confirmStuck: pauseRunningTasks takes this thread's running
    // tasks out of the count and answers how many; resumeRunningTasks puts
    // them back when the wait ends.
    int pauseRunningTasks();
    void resumeRunningTasks(int n);
    // S43: counts one idle round of a wait at the helping cap (a round that
    // found nothing to run and no verdict to make); PROTOST_WORKER_STATS=1
    // prints the total at exit. A diagnostic, read by cli_capped_wait_parks.
    static void noteCappedIdleRound();

    // S43: a wait at the helping cap that finds nothing to run and no verdict
    // to make parks until an event it can act on, instead of polling:
    //  * its Future is settled (wakeCappedWaitersFor, after settleFuture
    //    publishes the state);
    //  * a task is queued (enqueueTask): a capped wait runs queued tasks;
    //  * the quiescence epoch ends, or the pool's size, its ceiling, the
    //    capped count or shutdown changes, while a deadlock verdict is
    //    possible (wakeCappedIfJudgeable): the wait judges its chain again.
    // These are exactly the changes the polling loop reacted to. The protocol
    // closes the race with a waker: beginCappedPark registers the thread and
    // reads its slot's word; the caller then checks its conditions again and
    // calls endCappedPark, which sleeps only if they still hold and the word
    // is unchanged. A waker changes the state first, then reads the
    // registrations (both sides sequentially consistent), so either the
    // waiter's check sees the change or the waker sees the registration and
    // changes the word.
    // S47 (review M1): a registration is a scope. endCappedPark ends it; if
    // the code between the two leaves by an exception, the destructor
    // unregisters the thread, so no stale registration keeps parkedCapped
    // raised and the slot's awaited Future recorded.
    class CappedPark {
    public:
        CappedPark() = default;
        CappedPark(CappedPark&& o) noexcept : rt(o.rt), slot(o.slot), word(o.word) { o.slot = -1; }
        CappedPark(const CappedPark&) = delete;
        CappedPark& operator=(const CappedPark&) = delete;
        CappedPark& operator=(CappedPark&&) = delete;
        ~CappedPark() { if (slot >= 0) rt->endCappedPark(nullptr, *this, /*sleep=*/false); }
    private:
        friend class STRuntime;
        STRuntime* rt = nullptr;
        int slot = -1;              // -1: not registered (or already ended)
        std::uint32_t word = 0;
    };
    CappedPark beginCappedPark(const proto::ProtoObject* awaited);
    // Sleeps if `sleep` (and the slot's word is unchanged), then unregisters.
    void endCappedPark(proto::ProtoContext* ctx, CappedPark& park, bool sleep);
    bool hasQueuedTasks() const;
    // Capped waits registered for a park and not yet unregistered (S47); a
    // diagnostic for tests.
    int parkedCappedWaits() const;
    void wakeCappedWaitersFor(const proto::ProtoObject* future);
    void wakeCappedIfJudgeable();
    // A caller from another runtime, another thread embedding protoST, or a
    // debugger can settle any Future at any time: once one is seen, the
    // deadlock above is never signalled (a nested-wait overflow then waits).
    void noteForeignCaller();
    // The most workers the pool grows to (enterBlockingIO, enterCappedWait).
    static constexpr std::size_t kMaxWorkers = 256;
    // S50: at shutdown the workers leave one at a time (~STRuntime lets one
    // leave, joins it, then lets the next). A test accessor: the most workers
    // that were leaving at once (out of workerLoop and not yet joined) during
    // the last ~STRuntime of this process; 0 before any.
    static int maxWorkersLeavingAtOnce();

    // F6 v6 (2026-05-23 night): worker-pool gate. Lets a caller pause the
    // entire pool — workers in flight finish their current drainOne, but
    // no NEW drains start while paused. SEND fast-paths keep enqueuing
    // tasks normally and the workerSem still wakes parked workers; the
    // gate gets checked at the TOP of every worker iteration, so a woken
    // worker re-parks on a condition variable until startProcessing
    // flips the flag.
    //
    // Designed for the "load everything then measure pure drain" pattern:
    // a benchmark calls stopProcessing(), enqueues N actors-worth of
    // pre-built mailbox content from the main thread, then calls
    // startProcessing() and times the drain to completion. Without the
    // gate, workers were draining concurrently with the main producer
    // and the measurement mixed producer throughput with consumer
    // throughput.
    void stopProcessing();
    void startProcessing();
    bool isProcessingPaused() const;

    // F6-A4 helpers
    // Allocates a new pending Future (mutable child of futureProto) with the
    // canonical attribute layout (__state__=0, __value__=nil, __error__=nil).
    const proto::ProtoObject* newFuture(proto::ProtoContext* ctx);
    // Cheap actor detection: an object is treated as an actor iff it carries
    // a non-nil __wrapped__ attribute (set by Object>>asActor). Until the
    // process has created its first actor proxy the answer is false without
    // a probe (0.10.0: the probe was about 5 % of a sequential workload).
    bool isActor(proto::ProtoContext* ctx, const proto::ProtoObject* obj) const;
    // Called by Object>>asActor before it builds a proxy: from then on
    // isActor probes every object. Process-wide and never reset, since
    // runtimes may share a ProtoSpace and pass objects between them.
    static void noteActorCreated();
    // The heap ceiling in force for ctx's space, in cells: the adaptive
    // controller's hard budget, else the fixed limit (setHeapLimits), else
    // PROTOCORE_HEAP_LIMIT_CELLS or protoST's default. Never above INT_MAX,
    // since protoCore counts cells in an int. The out-of-memory report names
    // it, and a primitive that is asked for more cells than it can ever hold
    // refuses up front (Array new:).
    static long long heapCeilingCells(const proto::ProtoContext* ctx);

    // The actor's mailbox: a protoCore ProtoMPSCQueue held under the
    // `__mailbox__` attribute. Lock-free and O(1) on the send side, traced by
    // the garbage collector on the queued messages, and drained one whole
    // batch at a time by `takeAll`.
    //
    // An actor built by `Object>>asActor` always has one. A hand-built actor
    // fixture (a `__wrapped__` attribute and nothing else, as some unit tests
    // construct) does not, so a queue is installed lazily with an attribute
    // compare-and-swap against "absent": concurrent senders therefore agree on
    // one queue instead of each pushing into a private one. Returns nullptr
    // only when `actor` is null.
    const proto::ProtoMPSCQueue* actorMailbox(proto::ProtoContext* ctx,
                                              const proto::ProtoObject* actor);

    // F6 v3 C: thread-local "actor currently being processed by drainOne on
    // THIS thread". Future>>wait consults this to decide between blocking on
    // the future's cv (main thread / non-actor context) and throwing
    // FutureYield (inside an actor handler).
    //
    // drainOne is the sole writer: it sets the pointer to the actor before
    // dispatching the user method, clears it after (including on the
    // FutureYield catch path). Workers each have their own slot because the
    // pointer is thread_local, so two workers processing two different
    // actors don't trample each other.
    void setCurrentActor(const proto::ProtoObject* actor);
    const proto::ProtoObject* currentActor() const;

    // F5 module system
    // Resolve a logical module path (e.g. "mylib") to a filesystem path.
    // Search order: cwd, $STPATH (colon-separated), active venv's
    // lib/protoST/modules/. The ".st" suffix is auto-appended if missing.
    // Returns "" if not found.
    std::string findModuleFile(const std::string& logicalPath) const;
    // Read, parse, compile, and execute the module at filePath. After running
    // the module's top-level, wrap the classes it declared (skipping names
    // starting with '_') as attributes of a freshly allocated module object.
    // Throws std::runtime_error on parse or compile errors.
    const proto::ProtoObject* loadModuleFromFile(
        proto::ProtoContext* ctx, const std::string& filePath, const std::string& logicalName);

    // S6: load the module at filePath at most once per runtime and answer the
    // cached module object on every later call. Callable from any thread with
    // that thread's context: a caller that arrives while another thread is
    // running the module's top level waits (GC-safely) for it and receives the
    // same object. A failed load is not cached. An import cycle — a module
    // whose top level, directly or through other modules, imports itself —
    // throws std::runtime_error instead of waiting forever.
    const proto::ProtoObject* importModuleFile(
        proto::ProtoContext* ctx, const std::string& filePath, const std::string& logicalName);

    // Loads a module by logical path through importModuleFile (cached, run
    // once). Throws if not found.
    const proto::ProtoObject* loadModule(proto::ProtoContext* ctx, const std::string& logicalPath);

    // T5-a (cross-language interop, consumer side). Appends a UMD provider
    // spec to this space's module-resolution chain so that `Import from:` can
    // reach modules published by another protoCore runtime (protoJS,
    // protoPython, …) or any other registered `proto::ModuleProvider`.
    //
    // `providerSpec` is a UMD spec string in the form "provider:<alias>" or
    // "provider:<guid>" — the same form protoCore's resolution chain uses; the
    // provider itself must already be registered with
    // `proto::ProviderRegistry::instance()`. Out of the box protoST's chain is
    // just its own `provider:st` plus the filesystem fallback, so without this
    // call a foreign provider is registered-but-unreachable. The foreign spec
    // is appended *after* `provider:st`, so a protoST module of the same
    // logical name still wins; a host embedding protoST alongside another
    // runtime calls this once per foreign provider at startup.
    //
    // Idempotent: a spec already present in the chain is not added twice.
    void addModuleProviderToChain(const std::string& providerSpec);

    inline const char* versionTag() const { return PROTOST_VERSION; }

    // The Smalltalk-source kernel's manifest (<lib>/kernel/00-manifest.txt) in
    // the standard-library directory this process would load, or "" when there
    // is none; `problem` then receives a one-line description of what was
    // searched. The constructor runs without a kernel (an embedder may ship
    // none); the protost executable calls this first and refuses to start
    // without one, since its programs expect Transcript and the rest.
    static std::string kernelManifestPath(std::string* problem = nullptr);

private:
    void holdMainParkForTest();   // S46 test hook (acquireMainWait)
    // Creates and anchors the `__bc_ptr__` cell closures over a module share
    // (src/runtime/BlockCode.h); it anchors through registryAdd.
    friend const proto::ProtoObject* blockCodeRefSlow(STRuntime& rt, proto::ProtoContext* ctx,
                                                      const BytecodeModule& module);
    // Installs protoST's memory policy (the adaptive heap controller unless the
    // environment asks for a fixed limit) and its out-of-memory report.
    static void configureHeap(proto::ProtoSpace& space);
    // The part of construction shared by both constructors.
    void construct();

    // Loads the Smalltalk-source kernel (<lib>/kernel, in the order of its
    // 00-manifest.txt) into this runtime's globals. Throws std::runtime_error
    // naming file and line when a kernel file does not parse, compile or run.
    void loadKernel();
    // Captures, pins and marks the kernel's NumericInterval (loadKernel, right
    // after collection.st declares it).
    void captureNumericInterval();
    // Captures, pins and marks the kernel's Fraction (loadKernel, right after
    // fraction.st declares it).
    void captureFraction();
    // S37: tells the compiler the class names the runtime built in C++ (see
    // Compiler::publishNativeClasses).
    void publishNativeClasses();

    // Runs a module's top level on `ctx` like runTopLevel, but lets every
    // control-flow signal (UnwindToHandler, RetrySignal, NonLocalReturn, ...)
    // propagate to the caller instead of converting it into an error. Used for
    // an imported module, whose top level runs inside the importer's frames
    // (D28); runTopLevel wraps it with the outermost-entry conversions.
    const proto::ProtoObject* runModuleTopLevel(const BytecodeModule& m,
                                                proto::ProtoContext* ctx);
    // The body of runTopLevel(m, ctx), without the K20 conversion.
    const proto::ProtoObject* runTopLevelEntry(const BytecodeModule& m,
                                               proto::ProtoContext* ctx);
    // K20: runs an embedder entry point; see runTopLevel.
    template <class Body>
    const proto::ProtoObject* atEmbedderBoundary(proto::ProtoContext* ctx, Body&& body);

    // The bodies of loadModuleFromFile and importModuleFile, on a context that
    // is protoST's own (the public functions open an EntryContext first).
    const proto::ProtoObject* loadModuleFromFileImpl(
        proto::ProtoContext* ctx, const std::string& filePath, const std::string& logicalName);
    const proto::ProtoObject* importModuleFileImpl(
        proto::ProtoContext* ctx, const std::string& filePath, const std::string& logicalName);

    // F6 v3 E2b: live-registry GC anchoring. registryAdd makes `o` reachable
    // from the single pinned root (so it survives GC); registryRemove drops
    // it. No-ops for null / PROTO_NONE / before the registry is created.
    void registryAdd(proto::ProtoContext* ctx, const proto::ProtoObject* o);
    void registryRemove(proto::ProtoContext* ctx, const proto::ProtoObject* o);

    // Anchor / unanchor an actor in the live registry — but only a genuinely
    // suspended actor needs it. A scheduled actor is rooted by the `__ready__`
    // ProtoList; a running one by drainOne's TransientPin. So registryAdd /
    // registryRemove (which build a per-pointer hex-string key — measured the
    // #1 message-path cost) run ONLY when an actor parks on a future, gated by
    // a cheap per-actor `__anchored__` flag so the common non-suspending path
    // pays nothing.
    void anchorActor(proto::ProtoContext* ctx, const proto::ProtoObject* actor);
    void unanchorActor(proto::ProtoContext* ctx, const proto::ProtoObject* actor);

    // Lock-free scheduler primitives — there is no scheduler mutex.
    //
    // The ready queue is a protoCore immutable ProtoList held under
    // `liveRegistry.__ready__`, mutated by compare-and-swap. The "is this actor owned by the
    // scheduler" state is a per-actor 3-state flag in the `__sched__`
    // attribute, also CAS'd:
    //   0 = idle (not queued, not running);
    //   1 = active (queued, or running a turn — no pending wakeup);
    //   2 = running a turn AND a wakeup arrived — re-queue at turn end.
    void enqueueReady(proto::ProtoContext* ctx, const proto::ProtoObject* actor);
    const proto::ProtoObject* dequeueReady(proto::ProtoContext* ctx);
    long long schedState(proto::ProtoContext* ctx, const proto::ProtoObject* actor);
    bool casSchedState(proto::ProtoContext* ctx, const proto::ProtoObject* actor,
                       long long from, long long to);
    bool mailboxHasWork(proto::ProtoContext* ctx, const proto::ProtoObject* actor);

    // Turn-end finaliser for drainOne, run by its RAII guard on every exit
    // path. Drives the 3-state `__sched__` flag: s==2 means a wakeup arrived
    // during the turn (CAS 2->1, re-queue); s==1 with leftover mailbox work
    // (completed turn) re-queues; s==1 otherwise releases (CAS 1->0). A
    // `suspended` turn (yielded on an awaited future) never re-queues for
    // mailbox reasons — the future's settle reschedules it — but still
    // consumes a pending wakeup via the 2->1 path. The 3-state flag makes the
    // decision atomic against a concurrent SEND / future-settle with no lock.
    void finishDrain(proto::ProtoContext* ctx, const proto::ProtoObject* actor,
                     bool suspended);
    // drainOne (oneMessage false) and helpOne (oneMessage true).
    bool drainTurn(proto::ProtoContext* ctx, bool oneMessage);

    struct Impl;
    const std::uint64_t serial_ = nextSerial();
    static std::uint64_t nextSerial() noexcept;
    std::unique_ptr<Impl> impl_;
};

inline const char* versionString() { return "protoST " PROTOST_VERSION; }

// The program's own path and arguments, as `Smalltalk programPath` and
// `Smalltalk arguments` answer them (process-wide; the CLI sets them before
// running a script).
void setProgramArguments(const std::string& programPath, const std::vector<std::string>& args);

} // namespace protoST
