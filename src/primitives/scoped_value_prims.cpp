#include "protoST/STRuntime.h"
#include "runtime/NativeError.h"
#include "protoST/primitives.h"
#include "runtime/Bootstrap.h"
#include "runtime/ScopedBindings.h"
#include "runtime/TransientPin.h"
#include "protoCore.h"

namespace protoST {

// Defined in object_prims.cpp: a send by name, with the engine's semantics.
const proto::ProtoObject* sendDynamic(STRuntime& rt, proto::ProtoContext* ctx,
                                      const proto::ProtoObject* recv,
                                      const proto::ProtoString* selector,
                                      const proto::ProtoObject* const* args, int argc,
                                      bool* understood);

// Defined in block_prims.cpp.
extern const proto::ProtoObject* invokeBlock(STRuntime& rt, proto::ProtoContext* ctx,
                                              const proto::ProtoObject* block,
                                              const proto::ProtoObject* const* args,
                                              int argc);

// ===========================================================================
// ScopedValue — a value bound for the dynamic extent of a block, read without
// a signal (LANGUAGE.md §8.8; the scoping rule and its rationale are in
// docs/superpowers/specs/2026-12-24-dynamic-variables-design.md).
//
// An instance is an immutable definition: its default is written once, by
// `default:`, before the instance is shared, and nothing writes it again. The
// bindings live on the binding stack of the thread that made them
// (runtime/ScopedBindings.h), never in the instance, so any number of threads
// may share one ScopedValue.
// ===========================================================================

namespace {

// ScopedValue default: anObject  →  a new instance of the receiver (made by
// sending it `new`, so a subclass and its initialize work, as Atom on:), whose
// default is anObject. A primitive, not a kernel method, so the class works
// with the primitives alone, and there is no setter of the default.
const proto::ProtoObject* prim_ScopedValue_default_(STRuntime& rt, proto::ProtoContext* ctx,
                                                    const proto::ProtoObject* r,
                                                    const proto::ProtoObject* const* a,
                                                    int argc) {
    if (argc != 1) throw NativeError("ScopedValue default: expects 1 argument");
    const proto::ProtoObject* value = a[0] ? a[0] : PROTO_NONE;
    TransientPin pinValue(ctx, value);
    bool understood = false;
    const proto::ProtoObject* scoped = sendDynamic(
        rt, ctx, r, proto::ProtoString::createSymbol(ctx, "new"), nullptr, 0, &understood);
    if (!understood || !scoped || scoped == PROTO_NONE || scoped->isInteger(ctx))
        throw NativeError("ScopedValue default: the receiver's new did not answer an object");
    TransientPin pinScoped(ctx, scoped);
    const_cast<proto::ProtoObject*>(scoped)->setAttribute(ctx, rt.bootstrap().sym.scopedDefault,
                                                          value);
    return scoped;
}

// aScopedValue default  →  the value answered where nothing binds it.
const proto::ProtoObject* prim_ScopedValue_default(STRuntime& rt, proto::ProtoContext* ctx,
                                                   const proto::ProtoObject* r,
                                                   const proto::ProtoObject* const*, int) {
    const proto::ProtoObject* v = r->getOwnAttributeDirect(ctx, rt.bootstrap().sym.scopedDefault);
    return v ? v : PROTO_NONE;
}

// aScopedValue value  →  the innermost binding visible here, or the default.
// The hot path: a walk of this thread's (normally empty or very short) binding
// stack, then, on a miss, one own-attribute read. No allocation, no signal.
const proto::ProtoObject* prim_ScopedValue_value(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* r,
                                                 const proto::ProtoObject* const*, int) {
    if (const proto::ProtoObject* bound = scopedBindingLookup(r)) return bound;
    const proto::ProtoObject* v = r->getOwnAttributeDirect(ctx, rt.bootstrap().sym.scopedDefault);
    return v ? v : PROTO_NONE;
}

// aScopedValue value: anObject during: aBlock  →  aBlock's value, evaluated
// with the receiver bound to anObject. The binding is popped by the
// ScopedBinding destructor on every exit of the block: a normal return, an
// unwind (a handler's return: or fall-through, an unhandled Error), a
// non-local return, a retry or a resumption that abandons the block.
//
// The bound value is pinned for as long as it is bound: the binding stack
// holds a raw pointer and is not a GC root. The receiver and the block stay in
// the caller's frame slots; the receiver is pinned too, since the stack keys
// on it.
//
// A wait inside aBlock never suspends the actor (aBlock runs in a nested
// engine, so prim_Future_wait helps instead of yielding): a suspended actor
// turn never holds a binding, as it never holds a handler.
const proto::ProtoObject* prim_ScopedValue_value_during(STRuntime& rt, proto::ProtoContext* ctx,
                                                        const proto::ProtoObject* r,
                                                        const proto::ProtoObject* const* a,
                                                        int argc) {
    if (argc != 2) throw NativeError("ScopedValue value:during: expects 2 arguments");
    const proto::ProtoObject* value = a[0] ? a[0] : PROTO_NONE;
    const proto::ProtoObject* block = a[1];
    TransientPin pinReceiver(ctx, r);
    TransientPin pinValue(ctx, value);
    ScopedBinding binding(r, value);
    return invokeBlock(rt, ctx, block, nullptr, 0);
}

} // namespace

void installScopedValuePrimitives(STRuntime& rt) {
    auto& b = rt.bootstrap();
    bindClassPrimitive(rt, b.scopedValueProto, "default:",
                       primitiveMethod<prim_ScopedValue_default_>);
    bindPrimitive(rt, b.scopedValueProto, "default",
                  primitiveMethod<prim_ScopedValue_default>);
    bindPrimitive(rt, b.scopedValueProto, "value",
                  primitiveMethod<prim_ScopedValue_value>);
    bindPrimitive(rt, b.scopedValueProto, "value:during:",
                  primitiveMethod<prim_ScopedValue_value_during>);
}

} // namespace protoST
