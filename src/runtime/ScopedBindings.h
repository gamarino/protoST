#pragma once

// ScopedValue (LANGUAGE.md §8.8): the per-thread stack of dynamic bindings.
//
// `aScopedValue value: v during: aBlock` pushes one binding for the extent of
// `aBlock` and pops it on every exit (a C++ destructor, so a normal return, an
// unwind, a non-local return and a retry all pop it). `aScopedValue value`
// answers the innermost VISIBLE binding of that ScopedValue on this thread.
//
// A binding is visible exactly where a handler established at the same point
// would be eligible (docs/superpowers/specs/2026-12-24-dynamic-variables-
// design.md, section 4). The binding stack therefore follows the handler stack
// (HandlerStack.h) at the two places where that stack changes what is visible
// without changing what it holds:
//
//   * a HandlerBarrier (another actor's message helped during a nested wait, a
//     Future callback run by the settler, a send from a foreign runtime, a
//     debugger evaluation) raises a floor: the bindings below it are not
//     visible to the code that runs above it;
//   * a running handler block hides the bindings made inside its protected
//     block (between the `on:do:` and the signal), as its construct's handler
//     entries and every inner one are disabled.
//
// Thread-local, as the handler stack is: nothing here is shared between
// threads, and nothing takes a lock. The stack holds raw pointers: every bound
// value is pinned by the TransientPin of the `value:during:` primitive frame
// that pushed it, for as long as the entry exists, so the stack itself is
// never a GC root.

#include <cstddef>

namespace proto { class ProtoObject; }

namespace protoST {

// The number of bindings on this thread's stack (visible or not). `on:do:`
// records it in its HandlerEntry, so a handler block can hide what was bound
// above it.
std::size_t scopedBindingDepth();

// The innermost visible binding of `variable` on this thread, or nullptr when
// there is none. No allocation, no lock, no signal.
const proto::ProtoObject* scopedBindingLookup(const proto::ProtoObject* variable);

// One binding, for the lifetime of the object. Strictly nested (LIFO), like
// the C++ frames that hold them.
class ScopedBinding {
public:
    ScopedBinding(const proto::ProtoObject* variable, const proto::ProtoObject* value);
    ~ScopedBinding();
    ScopedBinding(const ScopedBinding&) = delete;
    ScopedBinding& operator=(const ScopedBinding&) = delete;
};

// Hides the bindings at positions [depth, current depth) for the lifetime of
// the object: the bindings a handler block must not see. Hiding is counted per
// entry, so the ranges of nested handler blocks (outer, pass, a signal inside
// a handler) may overlap. Bindings pushed while it lives are not hidden.
class ScopedBindingsHidden {
public:
    explicit ScopedBindingsHidden(std::size_t depth);
    ~ScopedBindingsHidden();
    ScopedBindingsHidden(const ScopedBindingsHidden&) = delete;
    ScopedBindingsHidden& operator=(const ScopedBindingsHidden&) = delete;

private:
    std::size_t from_;
    std::size_t to_;
};

// Raise the floor to the current depth: no binding below it is visible until
// scopedBindingsRestoreFloor. Returns the previous floor. Strictly nested;
// used by HandlerBarrier.
std::size_t scopedBindingsRaiseFloor();
void scopedBindingsRestoreFloor(std::size_t previousFloor);

} // namespace protoST
