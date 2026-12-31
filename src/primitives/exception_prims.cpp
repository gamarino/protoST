// Track 1, slice 2 (EXC-a + EXC-b): the exception protocol primitives.
//
// Implements the class hierarchy accessors, `signal` / `signal:`, the
// protected-block primitives `on:do:` / `on:do:on:do:`, and the handler
// actions `return:`, `resume:`, `retry`, `pass` / `outer`. `ensure:` /
// `ifCurtailed:` are EXC-c; native C++ exception translation is EXC-d.
//
// Control-flow summary:
//
//   * `on:do:` / `on:do:on:do:` (on blockProto) push one or more
//     HandlerEntries, run the protected block via invokeBlock, and pop the
//     entries on EVERY exit path. Each owns a unique handlerId; an
//     UnwindToHandler carrying any of those ids is this construct's signal to
//     return the carried value. A RetrySignal carrying one of those ids
//     re-evaluates the protected block from scratch.
//
//   * `signal` runs a LOOP over the thread-local handler stack. Each turn it
//     finds the newest enabled matching entry, records the handler id on the
//     thread's active-signal stack, disables that entry plus every inner one,
//     and runs the handler block IN PLACE. The handler outcome is then dispatched:
//       - fall-through / `return:` → throw UnwindToHandler (unwind the
//         protected block, the `on:do:` yields the value);
//       - `resume:` (ResumeSignal) → caught here; `signal` RETURNS the value,
//         the protected block continues from the signal point;
//       - `retry` (RetrySignal) → NOT caught here; propagates to `on:do:`.
//     `outer` and `pass` do not leave the handler block: they run the
//     enclosing handlers IN PLACE, on top of the handler that sent them, with
//     the same loop (runHandlers) searching from just outside the handler's
//     construct. A resumption by the enclosing handler is caught by that inner
//     loop: `outer` answers the value inside the handler, which continues;
//     `pass` resumes the original signal with it. A return, retry or unwind by
//     the enclosing handler passes through the handler that sent them. This is
//     Pharo's model (Exception>>outer / pass / resumeUnchecked:), D7.
//     With NO matching handler the exception's default action runs (EXC-b
//     refinement: a resumable Exception/Warning resumes with nil; an Error /
//     non-resumable one aborts by throwing UnhandledSTException, a
//     proto::ProtoException carrying the exception).
//
//   * protoCore 3.0.0 (unified exceptions): a proto::ProtoException that
//     reaches a native boundary is signalled through the same loop with its
//     value unchanged (signalProtoException). A value that is not a protoST
//     exception -- an error type defined by a module, or another language's
//     exception -- is a FOREIGN exception: it is matched by its prototype
//     chain like any other, and by `on: Exception do:` (the one catch-all
//     form; `on: Error do:` does not select it), it is never resumable, the Exception protocol
//     (messageText, return:, retry, pass, ...) answers for it while its
//     handler runs, and when no handler takes it the original ProtoException
//     continues outward. protoCore's own errors arrive already built as
//     protoST exceptions by the space's error factory (stErrorFactory).

#include "runtime/ClassedErrorSignal.h"
#include "runtime/NativeError.h"
#include "protoST/STRuntime.h"
#include "protoST/primitives.h"
#include "runtime/Bootstrap.h"
#include "runtime/InstanceTemplate.h"
#include "runtime/HandlerStack.h"
#include "runtime/UnwindToHandler.h"
#include "runtime/NestingLimitUnwind.h"
#include "runtime/ResumeSignal.h"
#include "runtime/RetrySignal.h"
#include "runtime/FutureYield.h"
#include "runtime/UnhandledSTException.h"
#include "runtime/NativeExceptionBridge.h"
#include "runtime/TransientPin.h"
#include "runtime/ValueFormat.h"
#include "primitives/StringSupport.h"
#include "runtime/ExecutionEngine.h"
#include "modules/STModuleProvider.h"
#include "debugger/DebuggerRuntime.h"
#include "protoCore.h"

#include <cstdio>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

namespace protoST {

int blockArgCount(proto::ProtoContext* ctx, const proto::ProtoObject* block);

// Defined in object_prims.cpp: run a method by name, as a send does.
const proto::ProtoObject* sendDynamic(STRuntime& rt, proto::ProtoContext* ctx,
                                      const proto::ProtoObject* recv,
                                      const proto::ProtoString* selector,
                                      const proto::ProtoObject* const* args, int argc,
                                      bool* understood);
// The same, with the method looked up on `lookupRoot` instead of the receiver.
const proto::ProtoObject* sendDynamicFrom(STRuntime& rt, proto::ProtoContext* ctx,
                                          const proto::ProtoObject* recv,
                                          const proto::ProtoObject* lookupRoot,
                                          const proto::ProtoString* selector,
                                          const proto::ProtoObject* const* args, int argc,
                                          bool* understood);

// invokeBlock — defined in block_prims.cpp. Runs a BlockClosure synchronously
// in a fresh nested ExecutionEngine. An UnwindToHandler thrown inside the
// block (or inside `signal` which the block called) is NOT a std::exception,
// so it bubbles straight through invokeBlock's nested engine untouched.
const proto::ProtoObject* invokeBlock(STRuntime& rt, proto::ProtoContext* ctx,
                                       const proto::ProtoObject* block,
                                       const proto::ProtoObject* const* args, int argc);

namespace {

// Attribute keys. Earlier this file called createSymbol on every
// invocation, citing concern that a function-local static would
// "dangle for every later STRuntime".  Two facts make the static
// cache safe:
//   (1) protoST documents one-runtime-per-process as a hard edge
//       (KNOWN_ISSUES K1) — a second STRuntime is not a supported
//       configuration.
//   (2) createSymbol allocates via the perpetual path
//       (is_strong=true) — the resulting pointer lives for the
//       process and is never reclaimed by the GC.  Even if multiple
//       ProtoSpaces existed simultaneously, the cached pointer would
//       remain valid; it would just always resolve to the first
//       space's symbol, which is fine for attribute-key identity.
// Under exception_latency (50K iterations × signal+on:do:) the
// uncached version showed ~4-8 createSymbol calls per iteration and
// 2.05% of cycles in toUTF8String — exactly the WKS-string
// canonicalisation that the JSSymbols / call_once pattern in protoJS
// was built to avoid.
const proto::ProtoString* msgTextKey(proto::ProtoContext* ctx) {
    // Resolved per call: symbols are interned per ProtoSpace, and a static
    // would bind to the first runtime's space.
    return proto::ProtoString::createSymbol(ctx, "__message_text__");
}
const proto::ProtoString* classNameKey(proto::ProtoContext* ctx) {
    // Resolved per call: symbols are interned per ProtoSpace, and a static
    // would bind to the first runtime's space.
    return proto::ProtoString::createSymbol(ctx, "__class_name__");
}
const proto::ProtoString* resumableKey(proto::ProtoContext* ctx) {
    // Resolved per call: symbols are interned per ProtoSpace, and a static
    // would bind to the first runtime's space.
    return proto::ProtoString::createSymbol(ctx, "__resumable__");
}

// --- The active-signal stack ----------------------------------------------
//
// One entry per handler block currently running on this thread, innermost
// last: the exception it handles, the id of its handler entry, the id of that
// entry's construct (where `outer` and `pass` start their search outward),
// whether the exception is foreign (a value raised by a module or another
// language, not a protoST exception instance) and, for a foreign exception
// that arrived as a ProtoException, that exception (what continues outward
// when no handler takes it). The handler actions (`return:`, `resume:`,
// `retry`, `pass`, `outer`), which only receive the exception as their
// receiver, find their handler here by the exception's identity.
//
// Earlier versions stamped the id onto the instance as an attribute. That
// cannot work for a foreign exception: its value is not protoST's to modify,
// and an immutable one cannot be modified at all. The stack also restores the
// outer id when a handler re-signals the same instance, which the stamp
// overwrote. Thread-local, as the handler stack is: a handler runs on the
// thread that signalled. The exception is pinned by the signalInstance that
// pushed the entry.
struct ActiveSignal {
    const proto::ProtoObject* exception;
    proto::proto_ulong handlerId;
    proto::proto_ulong constructId;
    bool foreign;
    // Owned by the signalProtoException frame below the handler; null when
    // the exception did not arrive as a ProtoException.
    const std::exception_ptr* origin;
};
thread_local std::vector<ActiveSignal> g_activeSignals;
// Entries below this index belong to code that a HandlerBarrier hid (another
// actor's turn run while this thread waits, a foreign send, a debugger
// evaluation): the handler actions do not see them, as handlerStackFindMatch
// does not see the disabled handler entries.
thread_local std::size_t g_activeSignalsFloor = 0;

struct ActiveSignalScope {
    ActiveSignalScope(const proto::ProtoObject* exc, proto::proto_ulong id,
                      proto::proto_ulong constructId, bool foreign,
                      const std::exception_ptr* origin) {
        g_activeSignals.push_back(ActiveSignal{exc, id, constructId, foreign, origin});
    }
    ~ActiveSignalScope() { g_activeSignals.pop_back(); }
    ActiveSignalScope(const ActiveSignalScope&) = delete;
    ActiveSignalScope& operator=(const ActiveSignalScope&) = delete;
};

const ActiveSignal* findActiveSignal(const proto::ProtoObject* exc) {
    for (std::size_t i = g_activeSignals.size(); i-- > g_activeSignalsFloor; )
        if (g_activeSignals[i].exception == exc) return &g_activeSignals[i];
    return nullptr;
}

// The class-derived resumability marker. `__resumable__` is installed
// class-side at bootstrap (`Exception`/`Warning` true, `Error` false) and
// inherited by instances and user subclasses; an instance may override it.
// Absent marker is treated as resumable (the `Exception` root default) — only
// `Error` and its descendants stamp `false`. A foreign exception is never
// resumable: the native frames between its origin and the boundary that
// signalled it are gone. This is what Exception>>isResumable answers unless a
// class overrides that method; it runs no Smalltalk.
bool resumableMarker(proto::ProtoContext* ctx, const proto::ProtoObject* exc) {
    if (!exc) return false;
    if (const ActiveSignal* active = findActiveSignal(exc))
        if (active->foreign) return false;
    const proto::ProtoObject* m = exc->getAttribute(ctx, resumableKey(ctx));
    if (!m || m == PROTO_NONE) return true;
    return m == PROTO_TRUE;
}

// Whether the exception is resumable, as `resume:` and the default action
// decide it: the answer of its `isResumable` method, so a class that
// overrides isResumable (`^ false`, the ANSI / Pharo way to declare a
// non-resumable exception) is honoured. A value that is not a protoST
// exception instance (a foreign exception) is never resumable and runs no
// method.
//
// The send is skipped when the lookup finds the kernel's own
// Exception>>isResumable (`^ self __isResumable`, i.e. the marker): the
// marker is read directly, which is what that method answers. The method is
// looked up on every call, through protoCore's lookup and its attribute
// cache, so an override installed at any time, or a redefinition of the
// kernel method, is sent. A dynamic send costs a nested engine (about 5 k
// instructions per resume:, review round 4).
bool isResumable(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* exc) {
    if (!exc || !isExceptionInstance(rt, ctx, exc)) return false;
    const Bootstrap& b = rt.bootstrap();
    if (b.kernelIsResumable) {
        const proto::ProtoObject* holder = methodHolder(b, ctx, exc);
        if (holder && holder->getAttribute(ctx, b.sym.isResumable) == b.kernelIsResumable)
            return resumableMarker(ctx, exc);
    }
    bool understood = false;
    const proto::ProtoObject* answer = sendDynamic(
        rt, ctx, exc, b.sym.isResumable, nullptr, 0, &understood);
    if (!understood) return resumableMarker(ctx, exc);
    return answer == PROTO_TRUE;
}

// The id of the handler currently running for `exc`, or 0 when the exception
// is not currently being handled on this thread.
proto::proto_ulong activeHandlerIdOf(proto::ProtoContext*, const proto::ProtoObject* exc) {
    const ActiveSignal* active = exc ? findActiveSignal(exc) : nullptr;
    return active ? active->handlerId : 0;
}

// A string attribute of `v`, or "" when absent or not a string.
std::string stringAttribute(proto::ProtoContext* ctx, const proto::ProtoObject* v,
                            const char* name) {
    if (!v || v == PROTO_NONE || !v->isCell(ctx) || v->asString(ctx)) return std::string();
    const proto::ProtoObject* a = v->getAttribute(ctx, proto::ProtoString::createSymbol(ctx, name));
    if (!a || a == PROTO_NONE || !a->isString(ctx)) return std::string();
    const proto::ProtoString* s = a->asString(ctx);
    return s ? s->toStdString(ctx) : std::string();
}

// The exception instance's messageText, or "" when nil/absent.
std::string messageTextOf(proto::ProtoContext* ctx, const proto::ProtoObject* exc) {
    const proto::ProtoObject* m = exc ? exc->getAttribute(ctx, msgTextKey(ctx)) : nullptr;
    if (!m || m == PROTO_NONE) return std::string();
    const proto::ProtoString* s = m->asString(ctx);
    return s ? s->toStdString(ctx) : std::string();
}

// The text an unhandled exception reports: its messageText as the exception
// answers it (so a messageText override counts), prefixed with the class name
// when that adds information — "MyError: text", but "text" for a plain Error
// and for MessageNotUnderstood, whose text already names the selector and the
// receiver's class.
std::string defaultActionMessage(STRuntime& rt, proto::ProtoContext* ctx,
                                 const proto::ProtoObject* exc) {
    std::string className;
    const proto::ProtoObject* cn = exc ? exc->getAttribute(ctx, classNameKey(ctx)) : nullptr;
    if (cn && cn != PROTO_NONE)
        if (const proto::ProtoString* s = cn->asString(ctx)) className = s->toStdString(ctx);
    std::string text;
    try {
        bool understood = false;
        const proto::ProtoObject* m = sendDynamic(
            rt, ctx, exc, proto::ProtoString::createSymbol(ctx, "messageText"),
            nullptr, 0, &understood);
        if (understood && m && m != PROTO_NONE)
            if (const proto::ProtoString* s = m->asString(ctx)) text = s->toStdString(ctx);
    } catch (...) {
        text.clear();   // a failing override: fall back to the stored text
    }
    if (text.empty()) text = messageTextOf(ctx, exc);
    if (text.empty()) return className.empty() ? std::string("unhandled exception") : className;
    if (className.empty() || className == "Error" || className == "MessageNotUnderstood"
        || text == className || text.rfind(className + ":", 0) == 0)
        return text;
    return className + ": " + text;
}

// --- Default action for an unhandled exception (EXC-b refinement) ----------
//
// Runs when the handler search exhausts the stack with no match. The outcome
// depends on whether the exception is resumable:
//   * resumable (Exception base, Warning) → for a Warning, print its
//     messageText to stderr; then RESUME the signal with nil so the
//     computation continues. `signal` returns the result of this function.
//   * non-resumable (Error and descendants) → abort the activation by
//     throwing UnhandledSTException — an actor rejects its Future, the REPL/-e
//     prints it. This function does not return in that case.
//
// EXC-d: the abort throw is UnhandledSTException, a proto::ProtoException
// carrying the exception (protoCore 3.0.0): it leaves the runtime as the
// exception type every protoCore language catches, and the dedicated type lets
// the native boundary recognise an exception every handler was already offered
// and re-throw it instead of signalling it again (UnhandledSTException.h).
const proto::ProtoObject* defaultAction(STRuntime& rt, proto::ProtoContext* ctx,
                                        const proto::ProtoObject* exc) {
    const bool isErrorClass = exc && exc->getAttribute(
        ctx, proto::ProtoString::createSymbol(ctx, "__unhandled_is_error__")) == PROTO_TRUE;
    if (isErrorClass || !isResumable(rt, ctx, exc)) {
        // Error (resumable or not) / non-resumable: abort the activation by
        // throwing the exception itself, as a ProtoException (protoCore pins
        // it while it is in flight). Inside an actor the drain rejects the
        // message's Future with it.
        const bool onActor = rt.currentActor() != nullptr;
        throw UnhandledSTException(ctx, exc, defaultActionMessage(rt, ctx, exc),
                                   ExecutionEngine::describeActiveStack(20), onActor);
    }
    // Resumable and unhandled. A Warning announces itself; the bare Exception
    // base resumes silently. The distinction is the presence of a messageText
    // worth reporting — print it for any resumable exception that carries one.
    {
        std::string m = messageTextOf(ctx, exc);
        if (!m.empty()) {
            // Labelled with the exception's class (a Warning, a user
            // subclass, or the bare Exception), never a fixed word.
            std::string label = "Exception";
            const proto::ProtoObject* cn = exc->getAttribute(ctx, classNameKey(ctx));
            if (cn && cn != PROTO_NONE)
                if (const proto::ProtoString* ns = cn->asString(ctx)) label = ns->toStdString(ctx);
            writeWholeLine(stderr, label + ": " + m);
        }
    }
    // Resume with nil: `signal` returns nil, the computation continues.
    return PROTO_NONE;
}

// --- Core: signal an exception INSTANCE ------------------------------------
//
// Shared by instance-side `signal` and class-side `signal` / `signal:`.
//
// It finds the newest enabled matching entry and runs its handler block in
// place (runHandlers, below, which also dispatches on the outcome). A handler
// that sends `outer` or `pass` runs the enclosing handlers in place on top of
// itself, through runHandlers again (runEnclosingHandlers).
//
// S23: a handler block needs a nested engine of its own. At the engine
// nesting limit it cannot start, and the limit's Error is raised in its place
// (raiseNestingLimitError): it unwinds to the `on:do:` whose handler catches
// it, which then calls this function again with `firstHandlerId` set to run
// that handler on the limit Error. 0 == search the handler stack as usual.
//
// `origin` is set when `exc` is the value of a ProtoException caught at a
// native boundary (signalProtoException): a foreign exception no handler
// takes then re-throws that very exception.
const proto::ProtoObject* signalInstance(STRuntime& rt, proto::ProtoContext* ctx,
                                          const proto::ProtoObject* exc,
                                          proto::proto_ulong firstHandlerId = 0,
                                          const std::exception_ptr* origin = nullptr);

// The text a foreign exception reports: "<name>: <message>" from its `name`
// and `message` attributes, the convention protoCore's own error values and
// its example modules follow.
std::string describeForeignValue(proto::ProtoContext* ctx, const proto::ProtoObject* v) {
    const std::string name = stringAttribute(ctx, v, "name");
    const std::string message = stringAttribute(ctx, v, "message");
    if (!name.empty() && !message.empty()) return name + ": " + message;
    if (!message.empty()) return message;
    if (!name.empty()) return name;
    return "a foreign exception";
}

// The default action of a foreign exception no handler took: it continues
// outward with its value unchanged, as an UnhandledSTException, so no outer
// native boundary offers it to the handlers again. It carries the
// ProtoException it arrived in, when there is one, which is what leaves the
// runtime (UnhandledSTException::original); a re-signalled value (`e signal`,
// a rejected Future) leaves as the UnhandledSTException itself.
[[noreturn]] void foreignDefaultAction(STRuntime& rt, proto::ProtoContext* ctx,
                                       const proto::ProtoObject* exc,
                                       const std::exception_ptr* origin) {
    throw UnhandledSTException(ctx, exc, describeForeignValue(ctx, exc),
                               ExecutionEngine::describeActiveStack(20),
                               rt.currentActor() != nullptr,
                               origin ? *origin : std::exception_ptr());
}

// A fresh, non-resumable Error carrying the engine nesting limit's message.
const proto::ProtoObject* newNestingLimitError(STRuntime& rt, proto::ProtoContext* ctx) {
    const proto::ProtoObject* exc =
        const_cast<proto::ProtoObject*>(rt.bootstrap().errorProto)->newChild(ctx, /*isMutable=*/true);
    TransientPin pinExc(ctx, exc);
    const_cast<proto::ProtoObject*>(exc)->setAttribute(
        ctx, msgTextKey(ctx), ctx->fromUTF8String(ExecutionEngine::kNestingLimitMessage));
    const_cast<proto::ProtoObject*>(exc)->setAttribute(ctx, resumableKey(ctx), PROTO_FALSE);
    return exc;
}

// S23: the handler `signal` found cannot start, because the engine nesting
// limit is reached. Raise the limit's Error at this point instead: search for
// its handler from where the current search stands (`searchBelowId`, so a
// handler that already did `pass` is not entered again) and unwind to that
// handler's `on:do:`, which runs it there (NestingLimitUnwind.h). It cannot
// run here: it needs an engine as well. With no handler, the Error's default
// action ends the activation. Never returns normally.
const proto::ProtoObject* raiseNestingLimitError(STRuntime& rt, proto::ProtoContext* ctx,
                                                 proto::proto_ulong searchBelowId) {
    const proto::ProtoObject* limitError = newNestingLimitError(rt, ctx);
    TransientPin pinLimit(ctx, limitError);
    if (const HandlerEntry* entry = handlerStackFindMatch(ctx, limitError, searchBelowId))
        throw NestingLimitUnwind{ entry->handlerId };
    defaultAction(rt, ctx, limitError);   // an Error: throws UnhandledSTException
    throw std::logic_error("the default action of an Error returned");
}

// Set by the native paths (a primitive's error, a ProtoException at a native
// boundary) just before they signal, and taken by the next signalInstance: the
// debugger then says the exception came from a primitive.
thread_local bool t_signalFromPrimitive = false;

// The debugger's exception breakpoints. Runs when a debugger with an exception
// filter is attached, as `signal` starts and before any handler runs or
// anything unwinds, so the stop shows the signalling stack intact. Only what
// `signal` sees reaches it: the C++ carriers of protoST's control flow
// (NonLocalReturn, UnwindToHandler, ResumeSignal, RetrySignal,
// NestingLimitUnwind, FutureYield, DebuggerHalt, InterruptSignal) are thrown
// and caught without signalling, and an UnhandledSTException continuing
// outward was already signalled once. Reads attributes, and runs Smalltalk in
// one case only: an unhandled exception that is neither an Error nor foreign
// is uncaught when it is not resumable, which its isResumable method decides
// (D54) -- the method the default action is about to run as well. If that
// method fails, the class marker answers.
void debuggerExceptionStop(STRuntime& rt, proto::ProtoContext* ctx,
                           const proto::ProtoObject* exc, bool foreign, bool fromPrimitive) {
    DebuggerRuntime& dbg = rt.debugger();
    std::string cls, msg;
    if (foreign) {
        cls = stringAttribute(ctx, exc, "name");
        msg = stringAttribute(ctx, exc, "message");
        if (cls.empty()) cls = "foreign exception";
    } else {
        const proto::ProtoObject* cn = exc->getAttribute(ctx, classNameKey(ctx));
        if (cn && cn != PROTO_NONE)
            if (const proto::ProtoString* s = cn->asString(ctx)) cls = s->toStdString(ctx);
        msg = messageTextOf(ctx, exc);
    }
    bool uncaught = false;
    if (dbg.exceptionFilters() & DebuggerRuntime::kFilterUncaught) {
        // Smalltalk finds the handler before unwinding: whether one will take
        // this exception is known now. Unhandled, an Error (or a foreign
        // exception, or any non-resumable one) ends the activation; a
        // resumable one resumes with nil, which is not "uncaught".
        const bool handled = handlerStackFindMatch(
            ctx, exc, 0, foreign ? rt.bootstrap().exceptionProto : nullptr) != nullptr;
        const bool isErrorClass = !foreign && exc->getAttribute(
            ctx, proto::ProtoString::createSymbol(ctx, "__unhandled_is_error__")) == PROTO_TRUE;
        if (!handled) {
            if (foreign || isErrorClass) {
                uncaught = true;
            } else {
                bool resumable;
                try {
                    resumable = isResumable(rt, ctx, exc);
                } catch (const proto::ProtoException&) {
                    resumable = resumableMarker(ctx, exc);
                } catch (const std::exception&) {
                    resumable = resumableMarker(ctx, exc);
                }
                uncaught = !resumable;
            }
        }
    }
    dbg.onException(rt, ctx, exc, cls, msg, uncaught, fromPrimitive);
}

// The handler search and run, shared by `signal` (from the top of the handler
// stack) and by `outer` / `pass` (from just outside the construct of the
// handler that sent them). Each turn finds the next enabled matching entry,
// runs its handler block in place and dispatches on the outcome:
//   * fall-through → throw UnwindToHandler (the `on:do:` yields the value);
//   * ResumeSignal for this id → return the value: to the protected block at
//     the signal point, or, for `outer`, to the handler that sent it;
//   * RetrySignal / UnwindToHandler / anything else → propagate (RetrySignal
//     reaches `on:do:`; a foreign throw bubbles on).
// With no (further) matching handler the default action runs: a resumable
// exception's value is returned, anything else throws.
//
// `firstHandlerId` (S23) runs that entry first instead of searching.
//
// `resultPin` is the caller's pin: a resumption value is pinned in it inside
// the catch clause, while the ResumeSignal still holds it, so it stays
// reachable after the signal is gone until the caller hands it on (`pass`
// re-throws it in a new ResumeSignal).
//
// The fall-through is not thrown here: runHandlers sets `fellOffHandlerId`
// and returns the handler's value (pinned in `resultPin`), and the caller
// throws the UnwindToHandler (throwIfFellOff). Every frame a C++ exception
// crosses costs the unwinder an FDE lookup and a personality call in both
// phases, so the fall-through -- the commonest way out of a handler -- starts
// from the primitive's own frame, as it did when the signal loop was a single
// function: thrown from this out-of-line frame, it made exception_latency 8 %
// slower (instructions). Forcing this function inline instead fixed the
// fall-through but slowed resume: (the catcher's frame grows).
const proto::ProtoObject* runHandlers(STRuntime& rt, proto::ProtoContext* ctx,
                                      const proto::ProtoObject* exc, bool foreign,
                                      const std::exception_ptr* origin,
                                      proto::proto_ulong searchBelowId,
                                      proto::proto_ulong firstHandlerId,
                                      TransientPin& resultPin,
                                      proto::proto_ulong& fellOffHandlerId) {
    const HandlerEntry* entry = firstHandlerId != 0
        ? handlerStackFindById(firstHandlerId)
        : handlerStackFindMatch(ctx, exc, searchBelowId,
                                // `on: Exception do:` catches every value
                                foreign ? rt.bootstrap().exceptionProto : nullptr);
    if (!entry) {
        // No (further) matching handler: run the exception's default action.
        // For a resumable exception this returns a value that `signal` (or
        // `outer`) answers; for an Error it throws; a foreign exception
        // continues outward.
        if (foreign) foreignDefaultAction(rt, ctx, exc, origin);
        return defaultAction(rt, ctx, exc);
    }

    const proto::proto_ulong handlerId = entry->handlerId;
    // The construct's outermost entry: every pair of an on:do:on:do: is
    // skipped while this handler runs and by its outer / pass (HandlerStack.h).
    const proto::proto_ulong constructId = entry->constructId;
    const proto::ProtoObject* hBlock = entry->handlerBlock;
    const std::size_t bindingDepth = entry->bindingDepth;

    // S23: no engine is left for the handler block at this depth.
    if (!ExecutionEngine::canStartNestedEngine())
        return raiseNestingLimitError(rt, ctx, searchBelowId);

    // Disable this construct's entries and every inner one, so a `signal`
    // raised while the handler block runs is caught by an OUTER handler.
    std::vector<proto::proto_ulong> disabled = handlerStackDisableFrom(constructId);

    const proto::ProtoObject* handlerResult = nullptr;
    // What leaves the handler block is decided inside the catch clauses
    // and acted on after them: an exception that is not consumed here is
    // re-thrown with std::rethrow_exception once the clause has ended, not
    // with `throw;` inside it -- see translateNativeException
    // (NativeExceptionBridge.h) for why.
    std::exception_ptr propagate;
    const proto::ProtoObject* resumed = nullptr;
    try {
        // The handler block sees the ScopedValue bindings of its on:do:, not
        // those its protected block made (LANGUAGE.md §8.8), as it sees none
        // of the handlers disabled above.
        ScopedBindingsHidden hiddenBindings(bindingDepth);
        // The handler actions (`return:`, `resume:`, `retry`, `pass`,
        // `outer`) -- which only receive the exception as their receiver --
        // find this entry through the active-signal stack while the handler
        // runs.
        ActiveSignalScope active(exc, handlerId, constructId, foreign, origin);
        const proto::ProtoObject* a0 = exc;
        // The handler is culled, as in Pharo: a block with no argument
        // (on: Error do: [nil]) is evaluated without the exception.
        handlerResult = blockArgCount(ctx, hBlock) == 0
            ? invokeBlock(rt, ctx, hBlock, nullptr, 0)
            : invokeBlock(rt, ctx, hBlock, &a0, 1);
    } catch (const ResumeSignal& r) {
        // `resume: v` -- only ours is consumed here; another id belongs to
        // the loop that ran an enclosing or an inner handler.
        if (r.handlerId() != handlerId) {
            propagate = std::current_exception();
        } else {
            resumed = r.value() ? r.value() : PROTO_NONE;
            resultPin.reset(resumed);
        }
    } catch (...) {
        // UnwindToHandler (return:), RetrySignal (retry), NonLocalReturn,
        // a cooperative yield, or another error: let it continue.
        propagate = std::current_exception();
    }
    // Re-enable what we disabled, so the handler stack stays consistent
    // for outer handlers / the owning `on:do:`, whatever happens next.
    handlerStackRestore(disabled);
    if (propagate) std::rethrow_exception(propagate);
    // The resumption value: `signal` returns it and the protected block
    // (its stack never unwound) continues from the signal point; under
    // `outer`, the handler that sent it continues.
    if (resumed) return resumed;

    // The handler fell off its end without return:/resume:/retry.
    // Fall-through == `return: handlerResult`, thrown by the caller.
    const proto::ProtoObject* fellOff = handlerResult ? handlerResult : PROTO_NONE;
    resultPin.reset(fellOff);
    fellOffHandlerId = handlerId;
    return fellOff;
}

// The caller's half of a fall-through (see runHandlers): unwind to the
// handler's on:do:, which answers `v`.
inline const proto::ProtoObject* throwIfFellOff(proto::ProtoContext* ctx,
                                                proto::proto_ulong fellOffHandlerId,
                                                const proto::ProtoObject* v) {
    if (fellOffHandlerId != 0) throw UnwindToHandler(ctx, fellOffHandlerId, v);
    return v;
}

const proto::ProtoObject* signalInstance(STRuntime& rt, proto::ProtoContext* ctx,
                                          const proto::ProtoObject* exc,
                                          proto::proto_ulong firstHandlerId,
                                          const std::exception_ptr* origin) {
    // Pin the instance for the whole primitive — it is held across handler-
    // stack walks and invokeBlock (which spins a full nested engine).
    TransientPin pinExc(ctx, exc);
    const bool foreign = !isExceptionInstance(rt, ctx, exc);
    const bool fromPrimitive = t_signalFromPrimitive;
    t_signalFromPrimitive = false;
    // A new signal (not a handler re-entered after the nesting limit): the
    // debugger's exception breakpoints. One relaxed load when detached.
    if (firstHandlerId == 0 && rt.debugger().attached() && rt.debugger().exceptionFilters() != 0)
        debuggerExceptionStop(rt, ctx, exc, foreign, fromPrimitive);
    TransientPin pinResult(ctx, nullptr);
    proto::proto_ulong fellOff = 0;
    const proto::ProtoObject* v = runHandlers(rt, ctx, exc, foreign, origin,
                                              /*searchBelowId=*/0, firstHandlerId,
                                              pinResult, fellOff);
    return throwIfFellOff(ctx, fellOff, v);
}

// `outer` and `pass`: run the handlers that enclose the one now handling
// `exc`, in place, on top of it. The search starts just outside the active
// handler's construct, as if that construct had not handled the exception
// (ANSI 5.5.2.1; Pharo's `handlerContext nextHandlerContext handleSignal:`).
// Returns only when the enclosing handler resumes, or when none takes the
// exception and its default action answers a value (a resumable exception);
// a return, retry or unwind by the enclosing handler propagates through the
// caller. Not a new signal: the debugger does not stop again.
//
// `exc` needs no pin of its own: the signalInstance frame below pins it for
// as long as its active-signal entry exists.
const proto::ProtoObject* runEnclosingHandlers(STRuntime& rt, proto::ProtoContext* ctx,
                                               const proto::ProtoObject* exc,
                                               const char* selector,
                                               TransientPin& resultPin) {
    const ActiveSignal* active = exc ? findActiveSignal(exc) : nullptr;
    if (!active)
        throw NativeError(std::string(selector) + " sent to an exception with no active handler");
    // Copied: the entry's vector grows while the enclosing handler runs.
    const ActiveSignal current = *active;
    proto::proto_ulong fellOff = 0;
    const proto::ProtoObject* v = runHandlers(rt, ctx, exc, current.foreign, current.origin,
                                              current.constructId, /*firstHandlerId=*/0,
                                              resultPin, fellOff);
    return throwIfFellOff(ctx, fellOff, v);
}

} // namespace

std::size_t activeSignalsHide() {
    const std::size_t previous = g_activeSignalsFloor;
    g_activeSignalsFloor = g_activeSignals.size();
    return previous;
}

void activeSignalsRestore(std::size_t previousFloor) {
    g_activeSignalsFloor = previousFloor;
}

// anException __isResumable → whether resume: is allowed (the class-derived
// marker, overridable per instance). Exception>>isResumable wraps it.
const proto::ProtoObject* prim_Exception_isResumable(STRuntime&, proto::ProtoContext* ctx,
                                                     const proto::ProtoObject* r,
                                                     const proto::ProtoObject* const*, int) {
    return resumableMarker(ctx, r) ? PROTO_TRUE : PROTO_FALSE;
}

// Re-signal an exception instance in the current context: a Future rejected
// by an actor's unhandled exception raises that same exception in the waiter.
const proto::ProtoObject* resignalException(STRuntime& rt, proto::ProtoContext* ctx,
                                            const proto::ProtoObject* exc) {
    return signalInstance(rt, ctx, exc);
}

bool isExceptionClassObject(STRuntime& rt, proto::ProtoContext* ctx,
                            const proto::ProtoObject* obj) {
    return obj && obj != PROTO_NONE && !obj->isInteger(ctx) && !obj->asString(ctx)
        && (obj == rt.bootstrap().errorProto
            || obj->hasParent(ctx, rt.bootstrap().errorProto) != 0);
}

bool isExceptionInstance(STRuntime& rt, proto::ProtoContext* ctx,
                         const proto::ProtoObject* obj) {
    return obj && obj != PROTO_NONE && !obj->isInteger(ctx) && !obj->asString(ctx)
        && obj->hasParent(ctx, rt.bootstrap().exceptionProto) != 0;
}

// --- EXC-d: translate a native C++ exception into a protoST Error ----------
//
// Declared in NativeExceptionBridge.h; called by `translateNativeException`'s
// catch branches at every native call boundary.
//
// Builds a fresh, NON-resumable `Error` instance — a mutable child of the
// `Error` prototype, so it inherits `__resumable__ == false` and is caught by
// an ordinary `on: Error do:` guard — stamps `messageText`, and runs it
// through the very same `signalInstance` path a script-level `Error signal:`
// uses. An active handler therefore catches it; with no handler the search
// exhausts and `defaultAction` throws `UnhandledSTException`.
//
// May throw (all correct, all propagate out of the wrapper): `UnwindToHandler`
// when a handler caught the translated Error and did `return:` / fell through,
// `RetrySignal` on `retry`, `UnhandledSTException` when nothing caught it.
// MNT-b2 (D3 / D8): signal a fresh, NON-resumable instance of `errorClass`
// (which MUST be `Error` or a subclass of it) carrying `message` as its
// `messageText`, through the very same `signalInstance` path a script-level
// `Error signal:` uses. An active handler — guarding the specific class OR the
// `Error` base — catches it; with no handler `defaultAction` throws
// `UnhandledSTException`. This is the shared core of `signalNativeError`
// (errorClass == Error) and of the runtime-internal `doesNotUnderstand` /
// dead-home-return signals (errorClass == MessageNotUnderstood /
// BlockCannotReturn).
namespace {

// signalErrorOfClass, with an optional Integer instance variable (`ivar`,
// nullptr for none) set on the instance before it is signalled.
const proto::ProtoObject* signalErrorOfClassWith(STRuntime& rt,
                                                 proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* errorClass,
                                                 std::string_view message,
                                                 const char* ivar, long long value) {
    // Fresh mutable child of the error class — inherits the non-resumable
    // marker from Error and a chain to objectProto.
    const proto::ProtoObject* exc =
        const_cast<proto::ProtoObject*>(errorClass)->newChild(ctx, /*isMutable=*/true);
    TransientPin pinExc(ctx, exc);
    const proto::ProtoObject* text =
        makeString(ctx, message);
    const_cast<proto::ProtoObject*>(exc)->setAttribute(
        ctx, msgTextKey(ctx), text);
    // Force non-resumable on the instance too, defensively — a runtime-raised
    // error of this kind is never resumable (the offending stack is gone).
    const_cast<proto::ProtoObject*>(exc)->setAttribute(
        ctx, resumableKey(ctx), PROTO_FALSE);
    if (ivar) {
        const std::string key = std::string("_iv_") + ivar;
        const_cast<proto::ProtoObject*>(exc)->setAttribute(
            ctx, proto::ProtoString::createSymbol(ctx, key.c_str()), ctx->fromLong(value));
    }
    return signalInstance(rt, ctx, exc);
}

} // namespace

const proto::ProtoObject* signalErrorOfClass(STRuntime& rt,
                                             proto::ProtoContext* ctx,
                                             const proto::ProtoObject* errorClass,
                                             std::string_view message) {
    return signalErrorOfClassWith(rt, ctx, errorClass, message, nullptr, 0);
}

bool loopConditionIsTrue(STRuntime& rt, proto::ProtoContext* ctx,
                         const proto::ProtoObject* value, std::string_view selector) {
    if (value == PROTO_TRUE) return true;
    if (value == PROTO_FALSE) return false;
    // A primitive's condition value is held only here (the block's answer).
    TransientPin pinValue(ctx, value);
    const proto::ProtoObject* exc =
        const_cast<proto::ProtoObject*>(rt.bootstrap().nonBooleanReceiverProto)
            ->newChild(ctx, /*isMutable=*/true);
    TransientPin pinExc(ctx, exc);
    std::string text = "the condition of ";
    text += selector;
    text += " is not a Boolean (it is the exception's object); "
            "a handler may resume with true or false";
    exc->setAttribute(ctx, msgTextKey(ctx), makeString(ctx, text));
    exc->setAttribute(ctx, proto::ProtoString::createSymbol(ctx, "_iv_object"),
                      value ? value : PROTO_NONE);
    const proto::ProtoObject* resumed = signalInstance(rt, ctx, exc);
    return resumed != PROTO_FALSE;
}

// Signal a fresh instance of the global class named `className` (an Error
// subclass defined by the kernel, such as SubscriptOutOfBounds), or a plain
// Error when no such global exists.
const proto::ProtoObject* signalErrorNamed(STRuntime& rt, proto::ProtoContext* ctx,
                                           const char* className, std::string_view message) {
    return signalErrorNamed(rt, ctx, className, message, nullptr, 0);
}

const proto::ProtoObject* signalErrorNamed(STRuntime& rt, proto::ProtoContext* ctx,
                                           const char* className, std::string_view message,
                                           const char* ivar, long long value) {
    const proto::ProtoObject* g = rt.globals();
    const proto::ProtoObject* cls = g
        ? g->getAttribute(ctx, proto::ProtoString::createSymbol(ctx, className)) : nullptr;
    if (!cls || cls == PROTO_NONE || !isExceptionClassObject(rt, ctx, cls))
        return signalNativeError(rt, ctx, message);
    t_signalFromPrimitive = true;
    return signalErrorOfClassWith(rt, ctx, cls, message, ivar, value);
}

// M14 (explicit-state spec §6.2, §6.9): signal a fresh UnsetConstantError
// whose `receiver` is the object whose constant was read and whose
// `variableName` is the constant's name, a String. Its text names the
// receiver as printString's default does, from the class name alone, so the
// receiver's own printOn: (which could read the unset constant again) is
// never sent. Built as signalMessageNotUnderstood builds its exception, and
// non-resumable like every Error.
const proto::ProtoObject* signalUnsetConstantError(STRuntime& rt, proto::ProtoContext* ctx,
                                                   const proto::ProtoObject* receiver,
                                                   const std::string& variableName) {
    if (!receiver) receiver = PROTO_NONE;
    TransientPin pinReceiver(ctx, receiver);
    const std::string text = "constant '" + variableName + "' of "
                             + articleAndClassName(rt, ctx, receiver) + " read before it was set";
    // The class captured when the kernel loaded, never a global-name lookup:
    // the reserved global cannot be rebound, and even if it were, M14 would
    // keep its class (spec §6.9). Without a kernel there is no class.
    const proto::ProtoObject* cls = rt.bootstrap().unsetConstantErrorClass;
    if (!cls) return signalNativeError(rt, ctx, text);
    const proto::ProtoObject* exc =
        const_cast<proto::ProtoObject*>(cls)->newChild(ctx, /*isMutable=*/true);
    TransientPin pinExc(ctx, exc);
    exc->setAttribute(ctx, msgTextKey(ctx), makeString(ctx, text));
    exc->setAttribute(ctx, resumableKey(ctx), PROTO_FALSE);
    exc->setAttribute(ctx, proto::ProtoString::createSymbol(ctx, "_iv_receiver"), receiver);
    exc->setAttribute(ctx, proto::ProtoString::createSymbol(ctx, "_iv_variableName"),
                      makeString(ctx, variableName));
    return signalInstance(rt, ctx, exc);
}

const char* const kUnsetConstantErrorReservedText =
    "UnsetConstantError is a reserved kernel class name; a class cannot be declared under it";
const char* const kUnsetConstantErrorRebindText =
    "UnsetConstantError is a reserved kernel class name; the global cannot be rebound";

const proto::ProtoObject* refuseReservedGlobalStore(STRuntime& rt, proto::ProtoContext* ctx,
                                                    const proto::ProtoString* key,
                                                    const proto::ProtoObject* value) {
    const Bootstrap& b = rt.bootstrap();
    if (!b.unsetConstantErrorClass || key != b.sym.unsetConstantErrorName
        || value == b.unsetConstantErrorClass)
        return nullptr;
    const proto::ProtoObject* v = signalErrorNamed(rt, ctx, "Error", kUnsetConstantErrorRebindText);
    return v ? v : PROTO_NONE;
}

// A Message: the selector and the arguments of a send, as a
// doesNotUnderstand: override and MessageNotUnderstood>>message see it.
const proto::ProtoObject* makeMessage(STRuntime& rt, proto::ProtoContext* ctx,
                                      const std::string& selector,
                                      const proto::ProtoObject* const* args, int argc) {
    const proto::ProtoList* list = ctx->newList();
    TransientPin pinList(ctx, reinterpret_cast<const proto::ProtoObject*>(list));
    for (int i = 0; i < argc; ++i) {
        list = list->appendLast(ctx, args[i] ? args[i] : PROTO_NONE);
        pinList.reset(reinterpret_cast<const proto::ProtoObject*>(list));
    }
    const proto::ProtoObject* arr = rt.bootstrap().arrayProto->newChild(ctx, /*isMutable=*/true);
    TransientPin pinArr(ctx, arr);
    arr->setAttribute(ctx, rt.bootstrap().sym.data, list->asObject(ctx));
    const proto::ProtoObject* msg = rt.bootstrap().messageProto->newChild(ctx, /*isMutable=*/true);
    TransientPin pinMsg(ctx, msg);
    msg->setAttribute(ctx, proto::ProtoString::createSymbol(ctx, "__selector__"),
                      reinterpret_cast<const proto::ProtoObject*>(
                          internName(ctx, selector)));
    msg->setAttribute(ctx, proto::ProtoString::createSymbol(ctx, "__arguments__"), arr);
    return msg;
}

// Signal a MessageNotUnderstood carrying the receiver and the Message. It is
// resumable, as in Pharo: resume: answers the value for the failed send.
const proto::ProtoObject* signalMessageNotUnderstood(STRuntime& rt, proto::ProtoContext* ctx,
                                                     const proto::ProtoObject* receiver,
                                                     const proto::ProtoObject* message,
                                                     std::string_view text) {
    const proto::ProtoObject* exc =
        const_cast<proto::ProtoObject*>(rt.bootstrap().messageNotUnderstoodProto)
            ->newChild(ctx, /*isMutable=*/true);
    TransientPin pinExc(ctx, exc);
    exc->setAttribute(ctx, msgTextKey(ctx), makeString(ctx, text));
    exc->setAttribute(ctx, proto::ProtoString::createSymbol(ctx, "__receiver__"),
                      receiver ? receiver : PROTO_NONE);
    exc->setAttribute(ctx, proto::ProtoString::createSymbol(ctx, "__message__"),
                      message ? message : PROTO_NONE);
    return signalInstance(rt, ctx, exc);
}

const proto::ProtoObject* signalNativeError(STRuntime& rt,
                                            proto::ProtoContext* ctx,
                                            std::string_view message) {
    t_signalFromPrimitive = true;
    return signalErrorOfClass(rt, ctx, rt.bootstrap().errorProto, message);
}

// --- protoCore 3.0.0: a ProtoException at a native boundary ----------------
//
// Declared in NativeExceptionBridge.h; called by translateNativeException
// after its try statement, with the caught exception kept alive in `caught`
// (which keeps `value` pinned). The value is signalled unchanged, so the
// handler receives the very object that was raised:
//   * a protoST exception instance -- protoCore's own error, which the error
//     factory built as a ZeroDivide / InvalidArgument / ..., or a protoST
//     exception that crossed another runtime -- is signalled like `signal`:
//     it keeps its class's resumability and, unhandled, goes to its default
//     action;
//   * any other value is a foreign exception: matched by its prototype chain,
//     non-resumable, and re-thrown as `caught` itself when no handler takes it.
const proto::ProtoObject* signalProtoException(STRuntime& rt, proto::ProtoContext* ctx,
                                               const proto::ProtoObject* value,
                                               std::exception_ptr caught) {
    t_signalFromPrimitive = true;
    if (isExceptionInstance(rt, ctx, value)) return signalInstance(rt, ctx, value);
    return signalInstance(rt, ctx, value, 0, &caught);
}

// The Exception protocol for a foreign exception while its handler runs: the
// selector is looked up on Error, and the method runs with the foreign value
// as its receiver (messageText, description, return:, retry, pass, outer,
// signal, isResumable, ...). Answers false, without running anything, when
// `recv` is not a foreign exception being handled on this thread or Error has
// no such method -- the send is then not understood, as before.
bool canSendToForeignException(STRuntime& rt, proto::ProtoContext* ctx,
                               const proto::ProtoObject* recv,
                               const proto::ProtoString* selector) {
    const ActiveSignal* active = recv ? findActiveSignal(recv) : nullptr;
    if (!active || !active->foreign) return false;
    const proto::ProtoObject* m = rt.bootstrap().errorProto->getAttribute(ctx, selector);
    return m && m != PROTO_NONE;
}

const proto::ProtoObject* sendToForeignException(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* recv,
                                                 const proto::ProtoString* selector,
                                                 const proto::ProtoObject* const* args, int argc) {
    bool understood = false;
    const proto::ProtoObject* r = sendDynamicFrom(rt, ctx, recv, rt.bootstrap().errorProto,
                                                  selector, args, argc, &understood);
    if (!understood)
        throw ClassedErrorSignal("Error", "doesNotUnderstand: " + selector->toStdString(ctx));
    return r ? r : PROTO_NONE;
}

// --- Describing an uncaught exception -------------------------------------

std::string describeUncaught(const std::exception& e) {
    return "error: " + nativeErrorText(e);
}

std::string describeProtoException(proto::ProtoContext* ctx, const proto::ProtoException& e) {
    if (const auto* u = dynamic_cast<const UnhandledSTException*>(&e)) return u->message();
    const proto::ProtoObject* v = e.value();
    // A protoST exception that did not go through this runtime's default
    // action (raised by another runtime with a protoST value).
    const std::string text = messageTextOf(ctx, v);
    std::string className = stringAttribute(ctx, v, "__class_name__");
    if (!text.empty() || !className.empty()) {
        if (className.empty() || className == "Error" || text.empty()) return text.empty() ? className : text;
        return className + ": " + text;
    }
    return describeForeignValue(ctx, v);
}

std::string describeUncaught(proto::ProtoContext* ctx, const proto::ProtoException& e) {
    std::string out = "error: " + describeProtoException(ctx, e);
    if (const auto* u = dynamic_cast<const UnhandledSTException*>(&e))
        if (!u->trace().empty()) out += "\n" + u->trace();
    return out;
}

// The description of a value used as an exception -- a protoST exception, a
// module's error, protoCore's own error value -- for messages such as a
// rejected Future's.
std::string describeExceptionValue(proto::ProtoContext* ctx, const proto::ProtoObject* v) {
    const std::string text = messageTextOf(ctx, v);
    if (!text.empty()) return text;
    return describeForeignValue(ctx, v);
}

// --- protoCore's errors as protoST exceptions (the error factory) ---------
//
// protoCore raises its own failures -- a division by zero, a malformed
// integer literal, an integer read out of range, an operand of the wrong
// type, a call with too many arguments -- as ProtoExceptions whose value the
// space's error factory builds. This factory builds them as instances of
// protoST's own classes, the way `aClass new messageText: text` would, so
// `on: ZeroDivide do:` and `on: Error do:` catch them wherever they happen,
// in a primitive or inside a module:
//
//   ProtoErrorKind     protoST class       resumable
//   DivisionByZero     ZeroDivide          yes (ArithmeticError, as in Pharo)
//   Overflow           ArithmeticError     yes
//   InvalidArgument    InvalidArgument     no  (kernel exception.st)
//   TypeMismatch       InvalidArgument     no
//   ArityMismatch      Error               no
//
// The classes are reached through the runtime registered for the space
// (stRuntimeForSpace): the bootstrap prototypes and the kernel globals, all
// pinned for the runtime's lifetime. Before the kernel defines
// InvalidArgument it is a plain Error; with no runtime registered (a space
// being torn down) the value is protoCore's default one. The factory never
// throws: on any failure it answers protoCore's default value, or nil.
namespace {
const proto::ProtoObject* protoCoreDefaultError(proto::ProtoContext* ctx, proto::ProtoErrorKind kind,
                                                const char* message) {
    proto::ProtoContext::CriticalSection cs(ctx);
    const proto::ProtoObject* text = ctx->fromUTF8String(message ? message : "error");
    return ctx->space->getErrorPrototype(ctx, kind)->newChild(ctx)->setAttribute(
        ctx, proto::ProtoString::createSymbol(ctx, "message"), text);
}

const proto::ProtoObject* stErrorFactory(proto::ProtoContext* ctx, proto::ProtoErrorKind kind,
                                         const char* message) {
    try {
        STRuntime* rt = ctx && ctx->space ? stRuntimeForSpace(ctx->space) : nullptr;
        if (!rt) return protoCoreDefaultError(ctx, kind, message);
        const Bootstrap& b = rt->bootstrap();
        const proto::ProtoObject* cls = b.errorProto;
        switch (kind) {
            case proto::ProtoErrorKind::DivisionByZero: cls = b.zeroDivideProto; break;
            case proto::ProtoErrorKind::Overflow:       cls = b.arithmeticErrorProto; break;
            case proto::ProtoErrorKind::InvalidArgument:
            case proto::ProtoErrorKind::TypeMismatch: {
                const proto::ProtoObject* g = rt->globals();
                const proto::ProtoObject* named = g
                    ? g->getAttribute(ctx, proto::ProtoString::createSymbol(ctx, "InvalidArgument"))
                    : nullptr;
                if (named && named != PROTO_NONE && isExceptionClassObject(*rt, ctx, named))
                    cls = named;
                break;
            }
            case proto::ProtoErrorKind::ArityMismatch:  cls = b.errorProto; break;
        }
        // No collection between the allocations: the text and the instance
        // are held only in C++ locals until protoCore pins the value.
        proto::ProtoContext::CriticalSection cs(ctx);
        const proto::ProtoObject* text = ctx->fromUTF8String(message ? message : "error");
        const proto::ProtoObject* exc = cls->newChild(ctx, /*isMutable=*/true);
        exc->setAttribute(ctx, msgTextKey(ctx), text);
        return exc;
    } catch (...) {
        try { return protoCoreDefaultError(ctx, kind, message); } catch (...) { return PROTO_NONE; }
    }
}
} // namespace

void installErrorFactory(STRuntime& rt) {
    // The factory is one per space: in a host's space (STRuntime(ProtoSpace&))
    // the host's stays, and protoCore's own errors are the host's values,
    // which a protoST handler selects by their prototype like any foreign
    // exception.
    if (rt.ownsSpace()) rt.space()->setErrorFactory(&stErrorFactory);
}

namespace {

// --- Build an instance from a class object ---------------------------------
//
// Class-side `signal` / `signal:` desugar to `self basicNew` then signal: a
// fresh mutable instance cloned from the class's instance template
// (InstanceTemplate.h), as `basicNew` makes it, never an empty form
// (newInstanceToFill: the signal writes the instance).
const proto::ProtoObject* newExceptionInstance(STRuntime& rt, proto::ProtoContext* ctx,
                                                const proto::ProtoObject* cls) {
    return newInstanceToFill(rt, ctx, cls);
}

// anException signal → signal the receiver.
const proto::ProtoObject* prim_Exception_signal(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* r,
                                                 const proto::ProtoObject* const*, int) {
    return signalInstance(rt, ctx, r);
}

// anException signal: aString → set messageText on the receiver, signal it.
const proto::ProtoObject* prim_Exception_signalText(STRuntime& rt, proto::ProtoContext* ctx,
                                                     const proto::ProtoObject* r,
                                                     const proto::ProtoObject* const* a,
                                                     int argc) {
    if (argc != 1) throw NativeError("signal: expects 1 arg (message string)");
    const_cast<proto::ProtoObject*>(r)->setAttribute(ctx, msgTextKey(ctx), a[0]);
    return signalInstance(rt, ctx, r);
}

// AnExceptionClass signal → a new instance of the receiver, signalled
// (Exception class >> signal, on the metaclass: STATUS D52).
const proto::ProtoObject* prim_ExceptionClass_signal(STRuntime& rt, proto::ProtoContext* ctx,
                                                      const proto::ProtoObject* cls,
                                                      const proto::ProtoObject* const* a,
                                                      int argc) {
    const proto::ProtoObject* exc = newExceptionInstance(rt, ctx, cls);
    TransientPin pinExc(ctx, exc);
    return prim_Exception_signal(rt, ctx, exc, a, argc);
}

// AnExceptionClass signal: aString → a new instance with that messageText,
// signalled.
const proto::ProtoObject* prim_ExceptionClass_signalText(STRuntime& rt, proto::ProtoContext* ctx,
                                                          const proto::ProtoObject* cls,
                                                          const proto::ProtoObject* const* a,
                                                          int argc) {
    if (argc != 1) throw NativeError("signal: expects 1 arg (message string)");
    const proto::ProtoObject* exc = newExceptionInstance(rt, ctx, cls);
    TransientPin pinExc(ctx, exc);
    return prim_Exception_signalText(rt, ctx, exc, a, argc);
}

// anException messageText → the stored string, or the class name when unset
// The text lives under its own key: stored under `messageText`, an exception
// with no text found the messageText *method* marker on its prototype and
// answered it as an integer. With no text, answer the class name, as Pharo's
// `description` does.
const proto::ProtoObject* prim_Exception_messageText(STRuntime& rt, proto::ProtoContext* ctx,
                                                      const proto::ProtoObject* r,
                                                      const proto::ProtoObject* const*, int) {
    const proto::ProtoObject* m = r ? r->getAttribute(ctx, msgTextKey(ctx)) : nullptr;
    if (m && m != PROTO_NONE) return m;
    // A foreign exception (a module's error, protoCore's own error value)
    // carries its text in a `message` attribute.
    if (!isExceptionInstance(rt, ctx, r)) {
        const proto::ProtoObject* fm = (r && r != PROTO_NONE && r->isCell(ctx) && !r->asString(ctx))
            ? r->getAttribute(ctx, proto::ProtoString::createSymbol(ctx, "message")) : nullptr;
        if (fm && fm != PROTO_NONE && fm->isString(ctx)) return fm;
    }
    const proto::ProtoObject* cn = r ? r->getAttribute(ctx, classNameKey(ctx)) : nullptr;
    return (cn && cn != PROTO_NONE) ? cn : PROTO_NONE;
}

// anException messageText: aString → store it, return the receiver
const proto::ProtoObject* prim_Exception_setMessageText(STRuntime&, proto::ProtoContext* ctx,
                                                         const proto::ProtoObject* r,
                                                         const proto::ProtoObject* const* a,
                                                         int argc) {
    if (argc != 1) throw NativeError("messageText: expects 1 arg");
    const_cast<proto::ProtoObject*>(r)->setAttribute(ctx, msgTextKey(ctx), a[0]);
    return r;
}

// anException return: v
//
// Handler action: unwind to the matching `on:do:` and make it yield `v`. The
// target handler id is the one `signal` recorded for this instance on the
// active-signal stack.
const proto::ProtoObject* prim_Exception_return(STRuntime&, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* r,
                                                 const proto::ProtoObject* const* a,
                                                 int argc) {
    if (argc != 1) throw NativeError("return: expects 1 arg (value)");
    const proto::proto_ulong handlerId = activeHandlerIdOf(ctx, r);
    if (handlerId == 0) {
        // `return:` on an exception that is not currently being handled.
        throw NativeError("return: sent to an exception with no active handler");
    }
    throw UnwindToHandler(ctx, handlerId, a[0] ? a[0] : PROTO_NONE);
}

// Signal an IllegalResumeAttempt (lib/kernel/exception.st): a non-resumable
// Exception, not an Error, as in Pharo, carrying the text this runtime has
// always given. Without the kernel class (a bare runtime) a plain Error is
// raised.
const proto::ProtoObject* signalIllegalResumeAttempt(STRuntime& rt, proto::ProtoContext* ctx) {
    static constexpr const char* kText = "cannot resume a non-resumable exception";
    const proto::ProtoObject* g = rt.globals();
    const proto::ProtoObject* cls = g
        ? g->getAttribute(ctx, proto::ProtoString::createSymbol(ctx, "IllegalResumeAttempt"))
        : nullptr;
    if (!cls || cls == PROTO_NONE || cls->hasParent(ctx, rt.bootstrap().exceptionProto) == 0)
        throw NativeError(kText);
    const proto::ProtoObject* exc =
        const_cast<proto::ProtoObject*>(cls)->newChild(ctx, /*isMutable=*/true);
    TransientPin pinExc(ctx, exc);
    exc->setAttribute(ctx, msgTextKey(ctx), makeString(ctx, kText));
    exc->setAttribute(ctx, resumableKey(ctx), PROTO_FALSE);
    return signalInstance(rt, ctx, exc);
}

// anException resume: v  /  anException resume
//
// Handler action: make the matching `signal` RETURN `v` without unwinding —
// the protected computation continues from the signal point. Valid only for a
// resumable exception; `resume:` on an `Error` is itself an error.
const proto::ProtoObject* prim_Exception_resume(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* r,
                                                 const proto::ProtoObject* const* a,
                                                 int argc) {
    if (argc > 1)
        throw NativeError("resume: expects 0 or 1 arg (value)");
    if (!isResumable(rt, ctx, r)) {
        // `resume:` on a non-resumable exception (an Error, a foreign
        // exception, or a class whose isResumable answers false): signal
        // IllegalResumeAttempt here, inside the handler, as Pharo's
        // Exception>>resume: does. It is itself not resumable, so the signal
        // does not return.
        return signalIllegalResumeAttempt(rt, ctx);
    }
    proto::proto_ulong handlerId = activeHandlerIdOf(ctx, r);
    if (handlerId == 0)
        throw NativeError("resume: sent to an exception with no active handler");
    // `resume` with no argument == `resume: nil`.
    const proto::ProtoObject* v = (argc == 1 && a[0]) ? a[0] : PROTO_NONE;
    throw ResumeSignal(ctx, handlerId, v);
}

// anException retry
//
// Handler action: unwind to the owning `on:do:` and re-evaluate the protected
// block from scratch. Propagates PAST `signal` to the `on:do:` primitive.
const proto::ProtoObject* prim_Exception_retry(STRuntime&, proto::ProtoContext* ctx,
                                                const proto::ProtoObject* r,
                                                const proto::ProtoObject* const*,
                                                int) {
    proto::proto_ulong handlerId = activeHandlerIdOf(ctx, r);
    if (handlerId == 0)
        throw NativeError("retry sent to an exception with no active handler");
    throw RetrySignal(ctx, handlerId);
}

// anException retryUsing: aBlock
//
// Handler action: abort the handler and evaluate aBlock in place of the
// protected block, under the same handlers: the owning `on:do:` makes aBlock
// its protected block (a later `retry` evaluates aBlock again). Pharo's
// Exception>>retryUsing: (`handlerContext restartWithNewReceiver:`).
const proto::ProtoObject* prim_Exception_retryUsing(STRuntime&, proto::ProtoContext* ctx,
                                                    const proto::ProtoObject* r,
                                                    const proto::ProtoObject* const* a,
                                                    int argc) {
    if (argc != 1 || !a[0] || a[0] == PROTO_NONE)
        throw NativeError("retryUsing: expects a block");
    proto::proto_ulong handlerId = activeHandlerIdOf(ctx, r);
    if (handlerId == 0)
        throw NativeError("retryUsing: sent to an exception with no active handler");
    throw RetrySignal(ctx, handlerId, a[0]);
}

// anException outer
//
// Handler action: evaluate the enclosing handler for the exception, in place.
// If it resumes, `outer` answers the resumption value here, inside the
// handler that sent it, which continues; with no enclosing handler a
// resumable exception's default action answers its value. If the enclosing
// handler returns, retries or unwinds, the unwind passes through this handler
// and `outer` does not answer. For a non-resumable exception it never
// answers, and is `pass`. (ANSI 5.5.2.1; Pharo Exception>>outer and
// resumeUnchecked:; D7 until 0.10.0.)
const proto::ProtoObject* prim_Exception_outer(STRuntime& rt, proto::ProtoContext* ctx,
                                               const proto::ProtoObject* r,
                                               const proto::ProtoObject* const*,
                                               int) {
    TransientPin pinResult(ctx, nullptr);
    const proto::ProtoObject* v = runEnclosingHandlers(rt, ctx, r, "outer", pinResult);
    return v ? v : PROTO_NONE;
}

// anException pass
//
// Handler action: yield to the enclosing handler as if this one had not
// handled the exception. The enclosing handler runs in place, on top of this
// one (Pharo Exception>>pass); a resumption resumes the original signal
// point -- or the `outer` an inner handler is waiting in, which is where
// Pharo's resumeUnchecked: returns to as well -- and any other outcome
// unwinds through this handler. `pass` itself never answers.
const proto::ProtoObject* prim_Exception_pass(STRuntime& rt, proto::ProtoContext* ctx,
                                              const proto::ProtoObject* r,
                                              const proto::ProtoObject* const*,
                                              int) {
    const proto::proto_ulong handlerId = activeHandlerIdOf(ctx, r);
    // Pinned from inside the enclosing loop's catch clause until the new
    // ResumeSignal holds it (the exception object is built before pinResult
    // is released by the unwinding).
    TransientPin pinResult(ctx, nullptr);
    const proto::ProtoObject* v = runEnclosingHandlers(rt, ctx, r, "pass", pinResult);
    // The enclosing handler resumed, or the default action answered: resume
    // this handler's signal with that value, as its loop does for resume:.
    throw ResumeSignal(ctx, handlerId, v ? v : PROTO_NONE);
}

// S23: run the handler with id `handlerId` (pushed by the calling `on:do:`)
// on a fresh nesting-limit Error, after a NestingLimitUnwind brought the
// unwind to that `on:do:`. The outcome is dispatched by signalInstance as for
// any signal; the Error is not resumable, so this returns only if a handler
// misbehaves.
const proto::ProtoObject* signalNestingLimitAt(STRuntime& rt, proto::ProtoContext* ctx,
                                               proto::proto_ulong handlerId) {
    const proto::ProtoObject* limitError = newNestingLimitError(rt, ctx);
    return signalInstance(rt, ctx, limitError, handlerId);
}

// --- Shared protected-block runner -----------------------------------------
//
// Backs both `on:do:` and `on:do:on:do:`. Pushes one HandlerEntry per
// (guard, handler) pair, runs the protected block, and pops every entry on
// EVERY exit path. The pairs arrive in written order and are pushed last to
// first, so the FIRST pair is the innermost / first-searched entry, and they
// share the construct id of the first push (HandlerStack.h). An UnwindToHandler /
// RetrySignal carrying ANY of this construct's ids is for this construct;
// retry re-evaluates the protected block with a fresh set of handler ids.
// 2026-05-24 perf: single-guard fast path. The original (multi-guard)
// runProtected lives below as `runProtectedMulti`; the
// single-guard case (`[…] on: C do: H` — by far the dominant shape)
// now skips three std::vector allocations per call and reads a single
// id off the stack instead of via vector index. `exception_latency`
// fires this path 50 K times; perf-traced 1.65 % in `_int_malloc`
// before this change, almost entirely from the ids vector allocation
// per attempt.
const proto::ProtoObject* runProtectedSingle(
        STRuntime& rt, proto::ProtoContext* ctx,
        const proto::ProtoObject* protectedBlock,
        const proto::ProtoObject* guardClass,
        const proto::ProtoObject* handlerBlock) {
    // An exception that is not ours is re-thrown after the catch clause
    // (std::rethrow_exception), not with `throw;` inside it: see
    // translateNativeException (NativeExceptionBridge.h) for why.
    std::exception_ptr notOurs;
    proto::proto_ulong id = 0;
    // S23: set when a NestingLimitUnwind for this construct arrived. The turn
    // then keeps the entry pushed and runs the handler on the nesting limit's
    // Error instead of the protected block (see NestingLimitUnwind.h).
    bool limitPending = false;
    // `retryUsing:` replaces the protected block; the replacement is held
    // only here, so it is pinned for the rest of this construct.
    TransientPin pinProtected(ctx, protectedBlock);
    for (;;) {   // each turn is one attempt; `retry` loops back here
        if (!limitPending) id = handlerStackPush(guardClass, handlerBlock);

        try {
            const proto::ProtoObject* result = limitPending
                ? signalNestingLimitAt(rt, ctx, id)
                : invokeBlock(rt, ctx, protectedBlock, nullptr, 0);
            handlerStackPop(id);
            return result;
        } catch (const UnwindToHandler& u) {
            handlerStackPop(id);
            if (u.handlerId() == id)
                return u.value() ? u.value() : PROTO_NONE;
            notOurs = std::current_exception();
        } catch (const RetrySignal& r) {
            handlerStackPop(id);
            if (r.handlerId() == id) {
                if (const proto::ProtoObject* replacement = r.replacement()) {
                    protectedBlock = replacement;
                    pinProtected.reset(replacement);
                }
                limitPending = false;
                continue;
            }
            notOurs = std::current_exception();
        } catch (const NestingLimitUnwind& n) {
            if (n.handlerId() == id && !limitPending) { limitPending = true; continue; }
            handlerStackPop(id);
            notOurs = std::current_exception();
        } catch (...) {
            handlerStackPop(id);
            notOurs = std::current_exception();
        }
        std::rethrow_exception(notOurs);
    }
}

const proto::ProtoObject* runProtected(
        STRuntime& rt, proto::ProtoContext* ctx,
        const proto::ProtoObject* protectedBlock,
        const std::vector<std::pair<const proto::ProtoObject*,
                                    const proto::ProtoObject*>>& guards) {
    // Single-guard shortcut — avoids the std::vector<unsigned long>
    // per-attempt allocation. Multi-guard (`on:do:on:do:`) falls through
    // to the legacy loop below.
    if (guards.size() == 1) {
        return runProtectedSingle(rt, ctx, protectedBlock,
                                  guards[0].first, guards[0].second);
    }
    std::vector<proto::proto_ulong> ids;
    proto::proto_ulong limitTarget = 0;   // S23: as limitPending in runProtectedSingle
    // `retryUsing:` replaces the protected block (as in runProtectedSingle).
    TransientPin pinProtected(ctx, protectedBlock);
    for (;;) {   // each turn is one attempt; `retry` loops back here
        if (limitTarget == 0) {
            ids.clear();
            ids.reserve(guards.size());
            // The last pair first: the first pair written ends up innermost
            // and is searched first. The first push is the construct's
            // outermost entry, whose id the others carry (HandlerStack.h).
            for (auto g = guards.rbegin(); g != guards.rend(); ++g)
                ids.push_back(handlerStackPush(g->first, g->second, ids.empty() ? 0 : ids.front()));
        }

        auto popAll = [&]() {
            // Idempotent; pop newest-first so the stack stays well-formed.
            for (std::size_t i = ids.size(); i-- > 0; )
                handlerStackPop(ids[i]);
        };
        auto owns = [&](proto::proto_ulong id) {
            for (proto::proto_ulong x : ids) if (x == id) return true;
            return false;
        };

        // Not ours: re-thrown after the catch clause, as in
        // runProtectedSingle.
        std::exception_ptr notOurs;
        try {
            const proto::ProtoObject* result = limitTarget != 0
                ? signalNestingLimitAt(rt, ctx, limitTarget)
                : invokeBlock(rt, ctx, protectedBlock, nullptr, 0);
            popAll();
            return result;
        } catch (const UnwindToHandler& u) {
            popAll();
            if (owns(u.handlerId()))
                return u.value() ? u.value() : PROTO_NONE;
            notOurs = std::current_exception();   // targets an OUTER construct
        } catch (const RetrySignal& r) {
            popAll();
            if (owns(r.handlerId())) {
                if (const proto::ProtoObject* replacement = r.replacement()) {
                    protectedBlock = replacement;
                    pinProtected.reset(replacement);
                }
                limitTarget = 0;
                continue;   // re-evaluate the protected block — loop again
            }
            notOurs = std::current_exception();   // targets an OUTER construct
        } catch (const NestingLimitUnwind& n) {
            if (limitTarget == 0 && owns(n.handlerId())) {
                limitTarget = n.handlerId();   // entries stay pushed
                continue;
            }
            popAll();
            notOurs = std::current_exception();
        } catch (...) {
            // NonLocalReturn, FutureYield, a ResumeSignal escaping a
            // bug, std::exception — all must leave the handler stack balanced.
            popAll();
            notOurs = std::current_exception();
        }
        std::rethrow_exception(notOurs);
    }
}

// protectedBlock on: GuardClass do: handlerBlock
const proto::ProtoObject* prim_Block_on_do(STRuntime& rt, proto::ProtoContext* ctx,
                                            const proto::ProtoObject* protectedBlock,
                                            const proto::ProtoObject* const* a,
                                            int argc) {
    if (argc != 2)
        throw NativeError("on:do: expects 2 args (guard class, handler block)");
    // 2026-05-24 perf: skip the std::vector<std::pair<...>> build that
    // runProtected (multi-guard variant) requires — call the
    // single-guard fast path directly. `exception_latency` fires this
    // primitive 50 K times; the guards-vector heap allocation was
    // visible at ~1 % of CPU in perf.
    return runProtectedSingle(rt, ctx, protectedBlock, a[0], a[1]);
}

// protectedBlock on: G1 do: H1 on: G2 do: H2
//
// Two guards on one protected block, searched in written order: G1 first, as
// the clauses of a try/catch (runProtected pushes G2, then G1, so G1 is the
// innermost entry). A signal inside either handler, or a pass, goes past both
// pairs to an outer handler. The protected block runs once; an unwind / retry
// carrying either id is honoured.
const proto::ProtoObject* prim_Block_on_do_on_do(STRuntime& rt,
                                                  proto::ProtoContext* ctx,
                                                  const proto::ProtoObject* protectedBlock,
                                                  const proto::ProtoObject* const* a,
                                                  int argc) {
    if (argc != 4)
        throw NativeError(
            "on:do:on:do: expects 4 args (guard, handler, guard, handler)");
    std::vector<std::pair<const proto::ProtoObject*, const proto::ProtoObject*>> guards;
    guards.emplace_back(a[0], a[1]);
    guards.emplace_back(a[2], a[3]);
    return runProtected(rt, ctx, protectedBlock, guards);
}

// --- EXC-c: ensure: / ifCurtailed: -----------------------------------------
//
// `[ block ] ensure: [ cleanup ]` runs `cleanup` whether `block` exits
// normally OR is abandoned by an unwind. `[ block ] ifCurtailed: [ cleanup ]`
// runs `cleanup` ONLY on an abnormal (unwound) exit.
//
// The spec (§5) describes registering the cleanup against the frame so the
// `frames_` unwinder fires it. For the current engine — where the protected
// block runs via `invokeBlock`, a full nested ExecutionEngine — the concrete
// realisation is simpler and exact: a C++ try/catch around `invokeBlock`. Any
// unwinding exception that abandons the protected block (`UnwindToHandler`
// from a handler's `return:`/fall-through, `RetrySignal` from `retry`,
// `NonLocalReturn` from `^expr`, or any `std::exception`) propagates out of
// `invokeBlock` as a C++ throw and is seen by `catch (...)`.
//
// FutureYield is deliberately EXCLUDED from triggering the cleanup: a
// cooperative yield is a SUSPENSION of the protected block, not a termination
// of it, so running the cleanup on it would be wrong. In practice no
// FutureYield crosses this primitive: the protected block runs in a nested
// engine, and prim_Future_wait (future_prims.cpp) never suspends an actor
// with more than one live engine on its thread, because the snapshot would
// not hold this primitive's C++ frame; it blocks the worker and helps run
// other actors instead (waitHelping). The catch clause below keeps the rule
// explicit should that wait policy change: FutureYield is caught before
// `catch (...)` and merely re-thrown, with no cleanup.
//
// A ResumeSignal that resumes a signal raised inside the protected block is
// consumed by that signal's loop before control leaves the protected block,
// and one that answers an `outer` sent inside it is consumed by that `outer`.
// One that crosses this primitive resumes a signal raised OUTSIDE the
// protected block -- `[e resume: 1] ensure: [...]` or `[e pass] ensure:
// [...]` in a handler -- and so abandons the protected block: the cleanup
// runs, as Pharo's unwinding to the signal context runs it.
//
// Re-throw correctness: the `catch (...)` branch records the exception; the
// cleanup runs after the catch clause and std::rethrow_exception re-throws the
// ORIGINAL exception, so an
// UnwindToHandler / RetrySignal / NonLocalReturn still reaches its real
// target frame.
//
// A cleanup that itself unwinds (it raises an Error a handler returns from,
// an unhandled Error, a `^`) runs outside every catch clause, on both paths,
// so its exception simply propagates: no std::terminate. On an abnormal exit
// it replaces the exception that was in flight, which is dropped: the
// cleanup's own exception is the one that propagates. Either way the
// cleanup runs exactly once (tests/conformance/08-exceptions/
// ensure-raising-cleanup-*.st and 07-non-local-return/ensure-cleanup-*.st).
//
// Block-capture limitation: block closures currently run with
// `self == PROTO_NONE` and do not capture method locals / instance variables
// (a deferred F3 gap, see block_prims.cpp). A cleanup block therefore cannot
// read the enclosing method's `self` or locals; it observes its effect
// through state reachable by a block (e.g. an attribute on a globally-named
// object) — the same pattern EXC-b's `retry` test uses.

// protectedBlock ensure: cleanupBlock
const proto::ProtoObject* prim_Block_ensure(STRuntime& rt, proto::ProtoContext* ctx,
                                            const proto::ProtoObject* protectedBlock,
                                            const proto::ProtoObject* const* a,
                                            int argc) {
    if (argc != 1)
        throw NativeError("ensure: expects 1 arg (cleanup block)");
    const proto::ProtoObject* cleanupBlock = a[0];
    // The cleanup and the re-throw run after the catch clause, once the
    // frames below this primitive are released: see translateNativeException
    // (NativeExceptionBridge.h) for why.
    //
    // Only the receiver block runs inside the try. The cleanup of a normal
    // exit runs after it: run inside, an unwind leaving the cleanup itself (an
    // Error it raises that a handler outside returns from, a `^` in it) was
    // caught as an abnormal exit of the receiver block, and the cleanup ran a
    // second time. Whatever leaves the cleanup now propagates as it is.
    std::exception_ptr exit;
    bool cleanup = false;
    const proto::ProtoObject* result = nullptr;
    try {
        result = invokeBlock(rt, ctx, protectedBlock, nullptr, 0);
    } catch (const FutureYield&) {
        // A yield is a suspension, not an exit — propagate without cleanup.
        exit = std::current_exception();
    } catch (...) {
        // Abnormal exit (UnwindToHandler / RetrySignal / NonLocalReturn /
        // std::exception) → run the cleanup, then re-propagate the original.
        exit = std::current_exception();
        cleanup = true;
    }
    if (exit) {
        if (cleanup) invokeBlock(rt, ctx, cleanupBlock, nullptr, 0);
        std::rethrow_exception(exit);
    }
    // Normal exit. The block's frame is gone, so its value is held only here
    // while the cleanup runs: the cleanup's safepoints hand the young
    // generation to the collector, which would free an unrooted value.
    TransientPin pinResult(ctx, result);
    // Run the cleanup once; its value is discarded.
    invokeBlock(rt, ctx, cleanupBlock, nullptr, 0);
    return result;
}

// protectedBlock ifCurtailed: cleanupBlock
//
// Identical to `ensure:` but the cleanup runs ONLY on an abnormal exit — the
// normal path returns the result WITHOUT running the cleanup.
const proto::ProtoObject* prim_Block_ifCurtailed(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* protectedBlock,
                                                 const proto::ProtoObject* const* a,
                                                 int argc) {
    if (argc != 1)
        throw NativeError("ifCurtailed: expects 1 arg (cleanup block)");
    const proto::ProtoObject* cleanupBlock = a[0];
    // After the catch clause, as in ensure:.
    std::exception_ptr exit;
    bool cleanup = false;
    try {
        const proto::ProtoObject* result =
            invokeBlock(rt, ctx, protectedBlock, nullptr, 0);
        // Normal exit → cleanup SKIPPED.
        return result;
    } catch (const FutureYield&) {
        // A yield is a suspension, not a curtailment — propagate, no cleanup.
        exit = std::current_exception();
    } catch (...) {
        // Abnormal exit only → run the cleanup, then re-propagate.
        exit = std::current_exception();
        cleanup = true;
    }
    if (cleanup) invokeBlock(rt, ctx, cleanupBlock, nullptr, 0);
    std::rethrow_exception(exit);
}

// Accessors of MessageNotUnderstood and Message.
const proto::ProtoObject* attrOrNil(proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                    const char* key) {
    const proto::ProtoObject* v = r ? r->getAttribute(ctx, proto::ProtoString::createSymbol(ctx, key)) : nullptr;
    return (v && v != PROTO_NONE) ? v : PROTO_NONE;
}
const proto::ProtoObject* prim_MNU_receiver(STRuntime&, proto::ProtoContext* ctx,
                                            const proto::ProtoObject* r, const proto::ProtoObject* const*, int) {
    return attrOrNil(ctx, r, "__receiver__");
}
const proto::ProtoObject* prim_MNU_message(STRuntime&, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* r, const proto::ProtoObject* const*, int) {
    return attrOrNil(ctx, r, "__message__");
}
const proto::ProtoObject* prim_Message_selector(STRuntime&, proto::ProtoContext* ctx,
                                                const proto::ProtoObject* r, const proto::ProtoObject* const*, int) {
    return attrOrNil(ctx, r, "__selector__");
}
const proto::ProtoObject* prim_Message_arguments(STRuntime&, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* r, const proto::ProtoObject* const*, int) {
    return attrOrNil(ctx, r, "__arguments__");
}

} // namespace

void installExceptionPrimitives(STRuntime& rt) {
    auto& b   = rt.bootstrap();

    // protoCore's own errors arrive as protoST exceptions (stErrorFactory).
    installErrorFactory(rt);

    // signal / signal: — bound on Exception, inherited by Error / Warning and
    // by user subclasses, on each side (D52): `anError signal` signals the
    // receiver, `Error signal: 'x'` a new instance of the receiver class.
    bindPrimitive(rt, b.exceptionProto, "signal",  primitiveMethod<prim_Exception_signal>);
    bindPrimitive(rt, b.exceptionProto, "signal:", primitiveMethod<prim_Exception_signalText>);
    bindClassPrimitive(rt, b.exceptionProto, "signal",
                       primitiveMethod<prim_ExceptionClass_signal>);
    bindClassPrimitive(rt, b.exceptionProto, "signal:",
                       primitiveMethod<prim_ExceptionClass_signalText>);

    // Accessors + the handler actions.
bindPrimitive(rt, b.messageNotUnderstoodProto, "receiver", primitiveMethod<prim_MNU_receiver>);
    bindPrimitive(rt, b.messageNotUnderstoodProto, "message", primitiveMethod<prim_MNU_message>);
    bindPrimitive(rt, b.messageProto, "selector", primitiveMethod<prim_Message_selector>);
    bindPrimitive(rt, b.messageProto, "arguments", primitiveMethod<prim_Message_arguments>);
        bindPrimitive(rt, b.exceptionProto, "messageText",
                  primitiveMethod<prim_Exception_messageText>);
    bindPrimitive(rt, b.exceptionProto, "messageText:",
                  primitiveMethod<prim_Exception_setMessageText>);
    bindPrimitive(rt, b.exceptionProto, "return:",
                  primitiveMethod<prim_Exception_return>);

    bindPrimitive(rt, b.exceptionProto, "__isResumable",
                  primitiveMethod<prim_Exception_isResumable>);

    // EXC-b handler actions: resume:/resume, retry, retryUsing:, pass, outer.
    const proto::ProtoMethod resume = primitiveMethod<prim_Exception_resume>;
    bindPrimitive(rt, b.exceptionProto, "resume:", resume);
    bindPrimitive(rt, b.exceptionProto, "resume",  resume);
    bindPrimitive(rt, b.exceptionProto, "retry",
                  primitiveMethod<prim_Exception_retry>);
    bindPrimitive(rt, b.exceptionProto, "retryUsing:",
                  primitiveMethod<prim_Exception_retryUsing>);
    bindPrimitive(rt, b.exceptionProto, "pass",
                  primitiveMethod<prim_Exception_pass>);
    bindPrimitive(rt, b.exceptionProto, "outer",
                  primitiveMethod<prim_Exception_outer>);

    // on:do: / on:do:on:do: — the protected-block primitives, on blockProto.
    bindPrimitive(rt, b.blockProto, "on:do:",
                  primitiveMethod<prim_Block_on_do>);
    bindPrimitive(rt, b.blockProto, "on:do:on:do:",
                  primitiveMethod<prim_Block_on_do_on_do>);

    // EXC-c: ensure: / ifCurtailed: — the cleanup primitives, on blockProto.
    bindPrimitive(rt, b.blockProto, "ensure:",
                  primitiveMethod<prim_Block_ensure>);
    bindPrimitive(rt, b.blockProto, "ifCurtailed:",
                  primitiveMethod<prim_Block_ifCurtailed>);
}

} // namespace protoST
