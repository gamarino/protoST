# protoST: dynamic (block-scoped) bindings, `ScopedValue`

Status: **draft for review** (2026-12-24). Author: Gustavo Marino, with Claude.
Requested by protoBaseST (`docs/decisions.md`, "Proposals to protoST", rows
P4-73 and P4-74). Written during an unattended run: every ambiguity was
decided here and is listed in section 8.

## 1. Intent

A library must be able to ask "am I running inside a scope that my caller
opened?" deterministically and without signalling anything. protoST had no
process-local, actor-local or dynamic state, so protoBaseST asks with a
resumable notification answered by its own handler. An application's
`on: Exception do:` around a database read then receives the library's
private question (P4-73), which protoBaseST can only make loud (P4-74).

This spec adds a value bound for the dynamic extent of a block, read with no
signal:

```smalltalk
Extracting := ScopedValue default: false.
Extracting value: true during: [ ... Extracting value ... ].   "true inside"
Extracting value.                                               "false outside"
```

## 2. Approaches considered

1. **A binding stack beside the handler stack (chosen).** A per-thread stack
   of `(variable, value)` entries, pushed by `value:during:` and popped by a
   C++ destructor on every exit. It follows the handler stack exactly at the
   two places where the handler stack changes visibility without changing its
   contents: a `HandlerBarrier` (another unit of execution runs on this
   thread) and a running handler block (its construct and every inner one
   are disabled).
2. **Bindings stored in the engine's frames** (a slot per frame, read by a
   walk of the frames). Rejected: a block a primitive evaluates runs in a
   nested engine, so the walk would have to cross engines and primitives; a
   handler block runs on top of the signalling frames, so the walk would find
   the signaller's bindings, which the handler stack's rule excludes; and a
   barrier has no frame of its own.
3. **An attribute on the current actor or a per-thread Smalltalk object.**
   Rejected: mutable state written per binding (an allocation per
   `value:during:`), no natural restore on unwind, and the actor is not the
   unit the handler stack follows (a nested wait runs another actor's message
   on the same thread, and the main thread has no actor).
4. **The proposal's second candidate, `aClass hasEnabledHandler`.** Evaluated,
   not implemented. It would be about twenty lines (a walk of the handler
   stack for an enabled entry whose guard is identical to the class), but it
   is the weaker design:
   - the scope stays public: any code can open it with `on: TheClass do:`, so
     the answer can be forged by an unrelated handler, while a `ScopedValue`
     can be bound only by code that holds the object;
   - it carries one bit, where a library needs a value (protoBaseST binds
     `false` inside `true` for `notHeldDuring:`; a binding answers that, a
     handler's presence cannot);
   - it couples a library's private state to the exception system, the very
     coupling that P4-73 is about.
   `ScopedValue` covers every use of it. It can be added later without
   changing anything here.

## 3. The language surface

`ScopedValue` is a kernel class, a direct subclass of `Object`, created in
`Bootstrap` like `Atom`, with native methods only (it works without the
stdlib directory).

| Message | Answer |
|---------|--------|
| `ScopedValue new` | a new value with default `nil` |
| `ScopedValue default: anObject` | a new value with default `anObject` (sends `new` to the receiver, so a subclass and its `initialize` work, as `Atom on:`) |
| `aScopedValue value: anObject during: aBlock` | evaluates `aBlock` (no arguments) with `aScopedValue` bound to `anObject`, and answers the block's value. The binding ends on every exit of the block. |
| `aScopedValue value` | the innermost binding visible here (section 4), or the default |
| `aScopedValue default` | the default |

There is no assignment: a binding is changed only by binding again in an
inner block, so a `ScopedValue` never presents a mutable face, and an
instance is an immutable definition that any number of threads may share.
The default is set once, when the instance is made, and has no setter.

**The name.** Pharo's `DynamicVariable` is a class used as a singleton
(`MyVar value: x during: [...]` sent to a subclass), its `default` is a
method a subclass overrides, it is process-local and a handler block runs on
top of the signal and so sees the signaller's bindings. protoST's binding is
an instance, its default is a value given at creation, and a handler block
sees the bindings of its `on:do:` (section 4). The selectors `value` and
`value:during:` keep Pharo's meaning, so they keep Pharo's names; the class
does not, so it gets a name of its own (the principle of the 2026-11-09
spec, "a Pharo name only where Pharo's meaning holds"). `ScopedValue` says
what it is: a value scoped to the extent of a block, not a variable that is
assigned. It is also the closest precedent's name: Java's `ScopedValue`
(JEP 446 and its successors) is an instance key with immutable per-scope
bindings that nest by rebinding and no setter, as here. Java inherits the
bindings into the child threads of a structured-concurrency scope; protoST
deliberately inherits nothing (section 4, rule 6). The difference is recorded as STATUS deviation D73.

## 4. The scoping rule

**A binding is visible exactly where a handler established at the same point
would be eligible.** Precisely:

1. **The extent.** A binding made by `value: v during: aBlock` is visible to
   the code that runs, on the same thread, while `aBlock` is being evaluated:
   the block, every method and block it calls synchronously (a self-send
   inside an actor included), and the primitives it calls.
2. **The innermost wins.** Bindings of the same `ScopedValue` nest; `value`
   answers the innermost visible one.
3. **Every exit ends it.** A normal return, an exception unwinding through
   the block (a handler's `return:` or fall-through, an unhandled `Error`),
   a non-local return (`^`) out of the block, a `retry` or `retryUsing:` of a
   handler outside the block, a `resume:` of a signal raised outside the
   block (from a handler that runs the block). The pop is a C++ destructor,
   so no path can skip it.
4. **Handler blocks see the bindings of their `on:do:`.** While a handler
   block runs, the bindings made inside its protected block (between the
   `on:do:` and the `signal`) are hidden, as that construct's handler entries
   and every inner one are disabled. Bindings the handler block makes itself
   are visible to it. `outer` and `pass` run the enclosing handler in place,
   and it sees the bindings of its own `on:do:`. When the handler resumes,
   the protected block continues from the signal and sees its bindings
   again. This is the handler stack's rule (LANGUAGE.md §8.3: "while a
   handler block runs, its own handler entry and any inner ones are
   disabled"): the handler runs in the dynamic environment of its
   construct, as ANSI's handler search does, so a library scope opened
   inside a protected block is never seen by an application handler outside
   it.
5. **Another unit of execution sees nothing below it.** Every place where the
   handler stack puts up a `HandlerBarrier` also hides every binding below:
   another actor's message (or a queued task) run on a worker that waits
   inside a block (a nested wait, `waitHelping`), a `thenDo:`/`catch:`
   callback run by the code that settles a Future, a send into protoST from
   a foreign runtime's frame, a debugger evaluation.
6. **Nothing is inherited.** A message sent to an actor (any actor, the
   sender itself included: an asynchronous send to the proxy) runs in its own
   turn with no bindings; so does a Future callback, a timer's settle, a new
   thread. A message does not carry the sender's bindings: it is an
   asynchronous turn, like a message to another process, and an inherited
   binding would make what the receiver sees depend on who sent last.
   A library that needs a value in another actor passes it as an argument.

**Why the actor suspension cannot lose a binding.** A `wait` suspends the
actor (a frame snapshot, `FutureYield`) only when one engine is live on the
thread (`prim_Future_wait`); any binding implies a `value:during:` primitive
between the method and the block, so a nested engine, so the wait helps
instead of suspending. A suspended turn therefore never holds a binding,
exactly as it never holds a handler.

## 5. Implementation

`src/runtime/ScopedBindings.{h,cpp}`:
- `thread_local std::vector<Binding> t_bindings`, `Binding = {variable,
  value, hidden}`; `hidden` is a counter, not a flag, so nested handler
  blocks can hide overlapping ranges without allocating a list.
- `thread_local std::size_t t_floor`: the barrier; entries below it are
  invisible. Barriers nest strictly, so each saves and restores the previous
  floor (`activeSignalsHide` does the same for the active-signal stack).
- `ScopedBinding` (RAII): `push_back` in the constructor, `pop_back` in the
  destructor.
- `BindingsHiddenFrom` (RAII): increments `hidden` for the entries
  `[depth, size)` at construction and decrements the same range at
  destruction. The range is stable: entries are popped strictly LIFO and the
  ones in the range belong to frames below the handler.
- `scopedLookup(variable)`: walks from the top down to the floor, skipping
  hidden entries, comparing the variable by identity.

Hooks (the only changes to existing code):
- `HandlerEntry` records `bindingDepth`, the binding stack's size when
  `on:do:` pushed it.
- `runHandlers` (exception_prims.cpp) constructs `BindingsHiddenFrom(entry->
  bindingDepth)` next to `handlerStackDisableFrom`, inside the same span.
- `HandlerBarrier` raises the binding floor in its constructor and restores
  it in its destructor.

Primitives (`src/primitives/scoped_value_prims.cpp`): `new` is inherited;
`default:` (class side), `default`, `value`, `value:during:`. The default is
stored in the instance's own attribute `__scoped_default__` (an interned
symbol in `Bootstrap::sym`), written once by `default:` before the instance
is shared, as `Atom on:` writes its cell.

**GC.** A bound value is pinned by a `TransientPin` in the `value:during:`
primitive's C++ frame for as long as the binding exists (the receiver and
the arguments are also in the caller's frame slots). The binding stack holds
raw pointers that are always covered by such a pin; it is never scanned and
needs no root set. protoCore is not changed.

**Threads.** The stack and the floor are `thread_local`, as the handler
stack is; nothing is shared between threads, and no lock is taken. A
`ScopedValue` instance is read-only after creation.

## 6. Cost

- `value`: one TLS access and a backward walk of the visible bindings of
  this thread, which is normally zero to three entries, then on a miss one
  own-attribute read for the default. No allocation, no signal, no lock.
  Measured with `benchmarks/micro/scoped_value.st` (2026-12-24, Release,
  three runs): a read costs 105 to 125 ns over the loop that contains it,
  unbound or bound, under three other bindings or none, against 130 to
  140 ns for a send of a method that answers an instance variable.
- `value:during:`: one `push_back`/`pop_back` on a vector that keeps its
  capacity (no allocation after the first), two pins, and the block
  evaluation `ensure:` also pays: 0.40 µs per binding of an empty block,
  against 0.62 µs for `ensure:` of an empty block.
- The exception path: one comparison in `runHandlers` when no binding was
  made inside the protected block (the common case); otherwise a loop over
  those bindings, twice. `on:do:` stores one more word per handler entry.
  `comparable/exception_latency.st` runs the same instructions within 0.3 %
  (perf stat -r 3, two rounds in alternating order); its cycles moved by
  -2.3 % to +1.1 %, within the run-to-run spread.
- `HandlerBarrier`: two word stores.

## 7. Tests

`tests/conformance/17-scoped-values/` (black-box, one program per rule) and
CLI tests under `tests/cli/` for the cases that need `PROTOST_WORKERS=1`
(actor isolation on one worker, a nested wait that helps another actor's
message), plus a GC-pressure program run with a low heap ceiling.

## 8. Decisions taken during the unattended run

- D1. The class is `ScopedValue`, not `DynamicVariable` (section 3).
- D2. Instances, not class singletons; the default is a value fixed at
  creation, not an overridable method. Reading the default costs one
  attribute read instead of a send, which keeps `value` cheap on the common
  path (protoBaseST reads its scopes on every guarded read, almost always
  unbound).
- D3. Handler blocks see the bindings of their `on:do:` (section 4, rule 4),
  not those of the signal point as in Pharo.
- D4. No inheritance into actor messages, callbacks, tasks or threads (rule
  6).
- D5. Debugger evaluations see no binding of the program (they are behind a
  `HandlerBarrier`, as for handlers).
- D6. `hasEnabledHandler` is not implemented (section 2, approach 4).
- D7. The block argument of `value:during:` is evaluated as `ensure:`
  evaluates its receiver (`invokeBlock`): a block with arguments is the
  usual `block arg count mismatch` error, and an object that is not a block
  answers itself (`s value: 1 during: 3` answers 3, as `3 value` does).
- D8. No `isBound`: `value` with a default covers protoBaseST's use; it can be
  added without changing anything else.
