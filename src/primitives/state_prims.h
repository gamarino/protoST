#pragma once
// The state messages of explicit-state spec §6.4 and §6.5:
// compareAndSet:from:to: and update:with:, and the probe instVarIsSet: of
// §6.8 (state_prims.cpp). setInstVar:from:to:, their deprecated alias since
// 0.17.0, is removed in 0.20.0 (spec §13.1, addendum A14): a send is
// MessageNotUnderstood.
//
// Also the two diagnostic counters of mutables (explicit state II), and their
// private selectors __mutableBirthCount and __mutableHandleCount.

namespace proto { class ProtoContext; class ProtoObject; }

namespace protoST {

class STRuntime;

// Binds the state messages on Object. Called beside installAtomPrimitives.
void installStatePrimitives(STRuntime& rt);

// Whether an update:with: block is running on this thread (plan decision
// D-f). prim_Future_wait tests it first and signals M7 when it is (spec
// §10.3): a wait inside a block that may run several times is an error.
bool insideUpdateBlock();

// Whether protoCore can write `r`'s attributes: a mutable object answers
// true; an immutable one, or a non-object such as a SmallInteger, false.
// Deterministic, with no visible write (Task 7 review 1, I2). The state
// primitives call it only after a failed CAS, to tell a lost race from an
// immutable receiver; on an immutable one they signal ModificationForbidden
// (V13 for a value, spec §12) and never answer false. The value test sits
// only in that failed-CAS branch (pre-flight ruling D2).
bool receiverIsWritable(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r);

// A counter of the mutable births in this space: ProtoSpace::nextMutableRef,
// a relaxed load, answered raw. Every newChild/newClone/clone/newObject with
// isMutable=true adds one, written or not, so the difference of two readings
// counts the births between them; the absolute value means nothing (it
// carries protoCore's encoding of the space). Cheap; still a diagnostic,
// never a language feature.
unsigned long long mutableBirthCount(proto::ProtoContext* ctx);

// Entries in protoCore's global mutable table (written live mutables):
// ProtoSpace::findMutableCycles(ctx).handles. Walks the live mutable graph and
// stalls the collector while it runs: tests and diagnostics only. When the
// report is `truncated` the count is incomplete: the function throws
// NativeError, and the Smalltalk primitive answers -1. `cellBudget` bounds the
// walk (0: protoCore's default).
unsigned long long mutableHandleCount(proto::ProtoContext* ctx,
                                      unsigned long long cellBudget = 0);

} // namespace protoST
