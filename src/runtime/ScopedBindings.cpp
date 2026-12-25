#include "ScopedBindings.h"

#include <cassert>
#include <vector>

namespace protoST {

namespace {

struct Binding {
    const proto::ProtoObject* variable;
    const proto::ProtoObject* value;
    // How many running handler blocks hide this binding (ScopedBindingsHidden).
    unsigned hidden;
};

// The per-OS-thread binding stack, innermost last, and the floor below which
// nothing is visible (HandlerBarrier). The vector keeps its capacity, so a
// push allocates only when the stack is deeper than it has ever been on this
// thread (plain heap memory, never a protoCore cell).
thread_local std::vector<Binding> t_bindings;
thread_local std::size_t t_floor = 0;

} // namespace

std::size_t scopedBindingDepth() { return t_bindings.size(); }

const proto::ProtoObject* scopedBindingLookup(const proto::ProtoObject* variable) {
    for (std::size_t i = t_bindings.size(); i-- > t_floor; ) {
        const Binding& b = t_bindings[i];
        if (b.variable == variable && b.hidden == 0) return b.value;
    }
    return nullptr;
}

ScopedBinding::ScopedBinding(const proto::ProtoObject* variable,
                             const proto::ProtoObject* value) {
    t_bindings.push_back(Binding{variable, value, 0});
}

ScopedBinding::~ScopedBinding() { t_bindings.pop_back(); }

ScopedBindingsHidden::ScopedBindingsHidden(std::size_t depth)
    : from_(depth), to_(t_bindings.size()) {
    for (std::size_t i = from_; i < to_; ++i) ++t_bindings[i].hidden;
}

ScopedBindingsHidden::~ScopedBindingsHidden() {
    // The entries of the range belong to frames below the handler block, which
    // are still alive: only bindings pushed after construction (and popped
    // since, LIFO) have come and gone above them. A violation of that order
    // must fail loudly, not decrement an entry that took another's place.
    assert(t_bindings.size() >= to_);
    for (std::size_t i = from_; i < to_; ++i) {
        assert(t_bindings[i].hidden > 0);
        --t_bindings[i].hidden;
    }
}

std::size_t scopedBindingsRaiseFloor() {
    const std::size_t previous = t_floor;
    t_floor = t_bindings.size();
    return previous;
}

void scopedBindingsRestoreFloor(std::size_t previousFloor) { t_floor = previousFloor; }

} // namespace protoST
