# protoST 0.20.0, explicit state II: value classes, value collections and fewer hidden mutables — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Ship protoST 0.20.0, the second release of the explicit-state work:
- value classes, exactly per the approved parent spec §5 (`valueSubclass:`, `derivedNames:`, pre-birth `initialize`, the generated constructor, readers, `withX:`, `withAll:`, `=`, `hash`, V1–V17), plus the resolutions of the addendum (V18–V20);
- the value collections `ValueSequence`, `ValueMap` and `ValueSet`, immutable protoCore objects with an update protocol that answers new values;
- the removal of `setInstVar:from:to:`;
- Part C: protoST stops making mutables it does not need: sealed closure environments for read-only captures, read-only literal arrays, immutable `Association`s and integer `Interval`s, and the `#{…}` value literal (addendum §5), in the order of mutables saved per measured transaction;
- a measured acceptance: a value instance, a value-collection update and each Part C form create **no** mutable (mutable births and table entries both counted), and an rt5-style churn rewritten with values stays flat.

**Architecture:**
- **Value classes.** Value-ness is recorded on the class object when the declaration runs (`__value_class__`, `__value_fields__`, `__value_derived__`, `__value_constructor__`, `__prebirth_initializer__`). Birth is one `setAttributes` on the class's immutable instance template. The constructor is one shared primitive bound under each class's constructor selector; `withX:` and readers are hand-built bytecode; `withAll:`, `=` and `hash` are shared primitives. `initialize` of a value class is compiled in pre-birth mode (fields as temporaries, one epilogue ending in the new opcode `RETURN_FIELDS`) and stored off-selector, then chained root first by the construction path.
- **Value collections.** Three kernel classes under `SequenceableCollection` / `HashedCollection`, each an immutable clone of a per-class template holding the same immutable snapshot a mutable collection holds (`__data__`: a `ProtoList`, or a `ProtoMap` through protoCore's hashed helper, plus `__size__`). Updates call the protoCore persistent operation and birth one new object. Conversions to and from the mutable collections share the snapshot.
- **Part C.** The compiler seals a closure environment whose names are never assigned after capture (`SEAL_CAPTURED`, one immutable object per activation); `#(…)` compiles to `MAKE_LITERAL_ARRAY` (an immutable `Array`) and the collection write sites refuse an immutable receiver; `makeAssociation` and `makeIntervalInstance` birth immutable objects; `#{…}` compiles to `MAKE_VALUE_SEQUENCE`.
- **The instruments.** `protoST::mutableBirthCount(ctx)` (a read of `ProtoSpace::nextMutableRef`: every mutable birth, written or not) and `protoST::mutableHandleCount(ctx)` (`ProtoSpace::findMutableCycles(ctx).handles`: written live mutables), with the private `Smalltalk __mutableBirthCount` and `__mutableHandleCount`, used by tests and benchmarks only.

**Tech Stack:**
- C++20, protoCore public API (floor 3.6.1, unchanged; build against v3.7.2), protoIO 0.8.0;
- Catch2 unit tests, the conformance runner (`tests/conformance/run_conformance.sh`), CLI shell tests;
- `tests/docs/run_doc_snippets.py`, `docs/vm-examples/disasm_examples.py`;
- `perf stat`, `benchmarks/compare_builds.py`.

**Spec:**
- Parent: `docs/superpowers/specs/2026-11-23-explicit-state-design.md` (approved 2026-11-23). §5 is binding. Section numbers "parent §5.3", conformance numbers "test 35" and V1–V17 are the parent's.
- Addendum: `docs/superpowers/specs/2026-12-30-explicit-state-ii-design.md`. Decisions "A4", "§4.5", "C1", V18–V20, VC1–VC5, D74–D78 are the addendum's.
- Read parent §5, §10.5, §11, §12, §13.1, §14, §15 and the whole addendum before any task.

## Global Constraints

- **Scope:** the parent §15 row "explicit state II" (renumbered 0.20.0 by the parent's 2026-12-23 note) plus the addendum. Ruled out (addendum §11 answer 1, final, not deferred): post-birth write-once fields on values; a value is fixed at birth. Not in scope: literal syntax for `ValueMap` / `ValueSet`, a `ValueBag`, converting kernel values (`Point`, `UUID`, calendar, `Decimal`), immutable braces, exceptions or derived results of mutable receivers, partial sealing, any representation change of `Array`, `OrderedCollection`, `Dictionary`, `Set`, `Bag` or blocks (addendum §5.9, §9).
- **protoCore:** floor 3.6.1, unchanged (`PROTOCORE_MIN_VERSION "3.6.1"`). Make **no protoCore change**. **Public API only**: never include `proto_internal.h`, never hand-copy pointer tags (`tests/cli/test_src_public_api_only.sh` guards this). No `ProtoTuple` anywhere in the new code. No mutable structure that bypasses the global mutable table: an object that can change after birth stays a protoCore mutable; Part C makes objects **not mutable**, it never hides a mutable from the table.
- **protoIO:** floor 0.8.0, unchanged.
- **Errors** are C++ exceptions surfaced as Smalltalk exceptions; no pending-error flag. A refused write is never a silent no-op and a CAS on a value never answers `false`.
- **Threads:** no `std::counting_semaphore` (S19); no `std::thread` / `pthread_*` in runtime code; ProtoThread APIs only; no mutex held across a protoCore allocation; no lock in any new path.
- **GC:** no new root sets, no edit of the collector loop; transients on the operand stack, in frame slots or under `TransientPin`; a handler that keeps a `TransientPin` alive ends with `DISPATCH_SCOPED()`, never `DISPATCH_DIRECT()` (S25).
- **Fast path:** `PUSH_INSTVAR`, `STORE_INSTVAR`, `PUSH_OWN_INSTVAR`, `IVAR_GROUP`, `IVAR_GROUP_END`, `MAKE_ARRAY`, `MAKE_CAPTURED`, `PUSH_CAPTURED`, `STORE_CAPTURED`, `DEFINE_CAPTURED`, `SEND_*`, the frame-free `new` path (0.19.3), and the read primitives of `Array` / `OrderedCollection` / `Dictionary` / `Set` keep their instruction sequence. New checks sit on new opcodes, new primitives, or install time. The one exception is Task 13: each collection write site compares the answer of its write with the receiver (one pointer comparison), measured in Task 18.
- **No mutable on a value path.** No birth path, update path or conversion of a value, and no Part C form, may create a mutable object: no `MAKE_ARRAY`, no `makeArrayInstance`, no mutable `Association`, no `newChild(ctx, true)`, no `clone(ctx, true)`, no `newObject(true)`. The birth-count tests of Tasks 4–16 enforce it.
- **No maintainer gates inside the plan.** Addendum §11, "Answers (maintainer, 2026-12-30)": D76 (read-only literals), D77 (immutable associations) and D78 (`#{…}`, in 0.20.0) are approved (answers 3–5), so Tasks 13, 14 and 16 run straight through. The hit lists of Tasks 13 and 14 Step 1 still run, because they feed Step 5's fixes and the CHANGELOG `Follow-up`.
- **Task order.** Tasks 12–15 depend only on Task 2 and may run before Part A; they are ordered by mutables saved per measured transaction (addendum §5.1). Task 16 needs Task 8.
- **Correctness comes before speed.** No safety check is narrowed for performance.
- **Tests:**
  - every new behaviour gets a fail-first test, run red before the code exists;
  - in every `[handles]` case of Tasks 4–16, "`delta`" means both `birthDelta` and `handleDelta` (Task 2), each checked against `kHandleSlack`; a control checks `birthDelta >= N`, and `handleDelta >= N` only when its mutables are written;
  - no timing-dependent test: no sleep as synchronization, no wall-clock assertion in `ctest` (the flatness timing is a release gate run by a script, Task 18);
  - run tests sequentially (`ctest` without `-j`); each task runs its own tests, and the full suite and audits run once, in Task 19 (plus a sequential full run at the end of each task only where the step says so);
  - benchmarks run serially on a quiet machine with `perf stat -r 3 -e cycles`, a fresh copy of binary and library per run; every benchmark self-reports its work and the runner verifies it.
- **Docs in every task.** Each task updates the LANGUAGE.md text, the STATUS entry and the CHANGELOG `Unreleased` lines for what it ships, with every result-stating snippet in the checker's `"=> …"` form. Task 17 consolidates and adds the tutorial.
- **Pinned texts** are copied verbatim from parent §12 (V1–V17) and addendum §7 (V18–V20, VC1–VC3), including quoted names. Compile- and install-time errors append ` (line N)`.
- **Language:** professional English in code, comments, docs and commit messages. Each commit ends with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.
- **Paths:**
  - worktree `WT=/home/gamarino/Documentos/proyectos/worktrees/protost-explicit-state-ii`, branch `feat/explicit-state-ii` (it already carries the spec addendum and this plan);
  - scratch `S=/home/gamarino/Documentos/proyectos/protoBaseST/.superpowers/sdd/2026-12-30-values-not-mutables/impl`;
  - **No deletion in any form**: no `rm`, `rmdir`, `git clean`, `git branch -D`, `kill`, `pkill`. A superseded scratch directory is left in place and a new one is made under a new name. No background processes. Each command under 10 minutes.
- **protoBaseST (follow-up, not a task):** change nothing there. Its migration is its own release after 0.20.0; the CHANGELOG `Follow-up` section names it, with the shape fixed by addendum §11 answer 1 (not the two open ways of §8.2): values are fixed at birth, there is no `lazyNames:`, atoms draw their oid at construction and keep the saved state and the memo in a commit-level or space-level map, and the atoms become value classes.

## Decisions this plan makes (addendum gaps left to the builder)

- **D-a, records.** As addendum A1, written by one runtime path, `declareValueClass(rt, ctx, cls, ownFields, ownDerived)` in the new `src/runtime/ValueClass.{h,cpp}`, called from both the textual and the message form. It also advances the layout epoch (`noteInstanceLayoutChanged`), so templates and caches rebuild.
- **D-b, opcode.** `RETURN_FIELDS = 66`, operand `n` (wide operand like `MAKE_ARRAY`). It pops n values, builds `ctx->newList(n, values)` (immutable), and returns it from the frame. No loader or serialized bytecode exists; its stack effect goes into `BytecodeModule::computeMaxOperandDepth` (`pushes(-n)`, and it ends reachability like `RETURN_TOP`). The Disassembler gains it. The compiler emits it only in pre-birth mode.
- **D-c, the hidden parent.** Each value class gets one hidden immutable-protocol parent, `__value_protocol__` (a plain child of the class's superclass made at declaration, inserted first in the class's parents, as 0.17.0 inserts the checked-`new` parent on the metaclass). Readers, `=`, `hash`, `copy`, `shallowCopy` and `deepCopy` live there; a user method on the class overrides them. The constructor, `withX:`, `withAll:`, the V5 stubs and the V11 `initialize` stub live on the class or its metaclass.
- **D-d, the construction path.** `constructValue(rt, ctx, cls, const proto::ProtoObject* const* args, int argc)` in `ValueClass.cpp`, used by the constructor primitive, `__withField:value:`, `withAll:` and `deepCopy`. Steps: (1) V6 arity check; (2) build the pending-field list (received values, nil for derived); (3) run each cached pre-birth initializer root first on its prefix, pinning each returned list; (4) birth: `instanceTemplate(rt, ctx, cls)->setAttributes(ctx, k, keys, vals)` with the k non-nil fields; (5) answer it. The per-class cache (selector, field keys, initializer chain) is keyed to `instanceLayoutEpoch()`, as `ConstantConstructor.cpp` caches.
- **D-e, the pre-birth frame.** `BytecodeModule::setPrebirth(bool)` / `isPrebirth()` and `prebirthEpilogue()` (the pc of the epilogue). A `NonLocalReturn` whose home frame is a pre-birth frame resumes at its epilogue instead of returning. `ExecutionEngine.cpp` has two landing sites (the in-engine `RETURN` unwind, about `:1692`, and `catch (const NonLocalReturn&)`, about `:3325`): both check `isPrebirth()` on the home frame, unwind to but not including it, reset its `sp` to 0 and continue at `prebirthEpilogue()`. Ordinary frames gain no work: the check sits in the landing branch only.
- **D-f, value-collection bootstrap.** `Bootstrap` gains `valueSequenceProto`, `valueMapProto`, `valueSetProto` and their templates `valueSequenceTemplate`, `valueMapTemplate` (shape `__data__ __size__`) and `valueSetTemplate`, built at the end of `bootstrapPrototypes` like `arrayTemplate`; each template holds an empty `ProtoList` or `ProtoMap` as `__data__`, as `arrayTemplate` does. The primitives live in a new `src/primitives/value_collection_prims.cpp`; the protocol written in Smalltalk lives in a new `lib/kernel/values.st`, listed in `lib/kernel/00-manifest.txt` after `collection.st`.
- **D-g, iteration reuse.** `isListBacked` already recognizes any object whose `__data__` is a `ProtoList`, so `forEachElement` walks a `ValueSequence` unchanged. `isSetBacked` and `isDictBacked` stay unchanged (the hashed read primitives keep their instruction sequence); `forEachElement` gains separate `isValueSetBacked` / `isValueMapBacked` arms after the existing ones. The helpers reused from the anonymous namespaces of `collection_prims.cpp` are exported through `CollectionSupport.h`, never reimplemented (Task 8). `speciesProtoOf` and `makeInstanceOfSpecies` gain the three value species; a value species is born immutable, never through `newChild(ctx, true)`.
- **D-h, VC1 texts.** One table in `lib/kernel/values.st`: each refused selector maps to its alternative (`at:put:` → `withAt:put:`, `add:` / `addLast:` → `with:`, `addFirst:` → `withFirst:`, `removeFirst` → `withoutFirst`, `removeLast` → `withoutLast`, `remove:` → `without:`, `removeKey:` → `withoutKey:`, `addAll:` → `withAll:`); a selector without one uses the generic ending of addendum §7. The refusal methods are defined on each value class, so an inherited mutator from `Collection` cannot slip through.
- **D-i, the slack.** `kHandleSlack = 16`, used for both counts, in `tests/unit/ValuesTestSupport.h` and in the conformance and benchmark scripts. Task 2 measures the real deltas of a no-op program (expected 0 births); if either exceeds 8, stop and report before raising the slack.
- **D-k, Part C opcodes.** `SEAL_CAPTURED = 67`, `MAKE_LITERAL_ARRAY = 68`, `MAKE_VALUE_SEQUENCE = 69`, each with a wide operand, each with its stack effect in `computeMaxOperandDepth` (`MAKE_LITERAL_ARRAY` and `MAKE_VALUE_SEQUENCE`: `pushes(1-n)`; `SEAL_CAPTURED` stays in `default`), in the disassembler, both dispatch tables of `ExecutionEngine.cpp`, and `docs/VM.md`.
- **D-l, the sealed local.** A sealed scope declares one hidden local, `__sealed__`, holding its sealed environment once made; `SEAL_CAPTURED` tests it for nil, so repeated capturing sites in one activation share one environment.
- **D-m, refusal by representation.** Every collection and association write site that can meet an immutable receiver compares the answer of `setAttribute` / `setAttributes` with the receiver and signals the pinned text, as `storeInstVar` does, chosen by the receiver's kind on the refusal path only (VC4 for an `Array`, the generic VC1 for a value collection, VC5 for an association); no class test on the write path, so a mutable subclass instance keeps writing.
- **D-j, DAP.** As STATUS D70: the DAP shows frame locals only, so value fields need no DAP change. STATUS records it.

Pre-flight rulings (2026-12-30) are folded into the task text; preflight.md in the SDD workspace lists them.

---

### Task 1: Build environment and baselines

**Files:** none in the repository. Everything goes in `$S`.

**Interfaces:**
- Produces: `$S/pc-372` (protoCore v3.7.2 Release prefix), `$S/pc-372-tsan` (ThreadSanitizer prefix), `$S/pc-361` (the floor, for one configure check), `$S/protoio-080` (protoIO v0.8.0 install prefix), `$S/tsan/protoST` with its sibling `$S/tsan/protoIO`, `$WT/build_release`, `$S/ref-0193/build_release/protost` (0.19.3 reference for fail-first runs and Task 18), `$S/baseline-ctest.log`, `$S/env.txt`.

- [ ] **Step 1: Extract pinned sources** with `git archive` only (no repository changes): protoCore `v3.7.2` into `$S/pc-372-src` and `v3.6.1` into `$S/pc-361-src`; protoIO `v0.8.0` into `$S/protoio-080-src` (the sibling `$WT/../protoIO` is someone else's worktree at 0.7.1 and must not be replaced; there is no `PROTOIO_SOURCE_DIR` variable); protoST `v0.19.3` into `$S/ref-0193`. Check each target does not exist; if it does, use a new name and record it in `$S/env.txt`.
- [ ] **Step 2: Build and install protoCore** v3.7.2 Release into `$S/pc-372`, the TSan prefix as the `tsan` job of `.github/workflows/ci.yml` does, and v3.6.1 into `$S/pc-361`. Build protoIO from `$S/protoio-080-src` against `$S/pc-372` and install it into `$S/protoio-080`.
- [ ] **Step 3: Configure and build protoST.**

  ```bash
  cmake -S $WT -B $WT/build_release -DCMAKE_BUILD_TYPE=Release \
    -DPROTO_CORE_PREFIX=$S/pc-372 -DPROTOCORE_REQUIRE_PACKAGE=ON \
    -DCMAKE_PREFIX_PATH=$S/protoio-080
  cmake --build $WT/build_release -j"$(nproc)"
  ldd $WT/build_release/protost | grep libprotoCore
  ```

  Expected: `libprotoCore.so.5 => $S/pc-372/lib/...`, never `/usr` or `/usr/local`. Build `$S/ref-0193` the same way. Every other release build of protoST in this plan (the probes, the floor build) passes the same `-DCMAKE_PREFIX_PATH=$S/protoio-080`. The TSan build cannot use an installed package (with `PROTOST_TSAN`, CMake uses only the sibling `../protoIO`): `git archive` protoST `HEAD` into `$S/tsan/protoST` and protoIO `v0.8.0` into `$S/tsan/protoIO`, and build there; the repository is not modified.
- [ ] **Step 4: Baseline suite.** `ctest --test-dir $WT/build_release --timeout 600 --output-on-failure < /dev/null > $S/baseline-ctest.log 2>&1`, sequential. Expected: all pass; record the count (0.19.3: 1692 against a protoCore build tree). A pre-existing failure is reported before Task 2 and not fixed here.
- [ ] **Step 5: Record** prefixes, commit hashes and the count in `$S/env.txt`. Nothing to commit.

---

### Task 2: The instruments: counting mutable births and mutable-table entries

**Files:**
- Modify: `src/primitives/state_prims.cpp`, `src/primitives/state_prims.h`, `src/primitives/object_prims.cpp` (the two binds on `objectProto`), `docs/debugging.md`.
- Create: `tests/unit/ValuesTestSupport.h`, `tests/unit/test_values_no_mutables.cpp` (register in `tests/CMakeLists.txt`), `tests/conformance/18-value-collections/handle-counter.st`, `tests/conformance/README.md` (folder line).

**Interfaces:**
- Produces, consumed by Tasks 4–16 and 18:

  ```cpp
  // state_prims.h, namespace protoST
  // Mutable births in this space so far: ProtoSpace::nextMutableRef (a relaxed load, the sequence
  // bits). Every newChild/newClone/clone/newObject with isMutable=true adds one, written or not.
  // Cheap; still a diagnostic, never a language feature.
  unsigned long long mutableBirthCount(proto::ProtoContext* ctx);
  // Entries in protoCore's global mutable table (written live mutables):
  // ProtoSpace::findMutableCycles(ctx).handles. Walks the live mutable graph and stalls the
  // collector while it runs: tests and diagnostics only. When the report is `truncated` the count
  // is incomplete: the function throws, and the Smalltalk primitive answers -1.
  unsigned long long mutableHandleCount(proto::ProtoContext* ctx);
  ```

- Produces the private selectors `__mutableBirthCount` and `__mutableHandleCount` (each answers an Integer), bound as primitives on `objectProto`, like the private `__versionString` / `__globalAt:` helpers, so `Smalltalk __mutableBirthCount` works and `lib/kernel/system.st` is untouched (there is no C++ `SmalltalkImage` prototype).
- Produces the test helpers in `tests/unit/ValuesTestSupport.h`, included by the unit files of Tasks 4, 5, 6, 8, 9, 10 and 12: an inline `Host` like `test_instance_templates.cpp`'s (which is file-local there), plus `long long birthDelta(Host&, const char* setup, const char* body)` and `long long handleDelta(Host&, const char* setup, const char* body)`, each running `setup`, reading its count, running `body` (keeping its result alive through the returned value), reading again, and returning after − before. `handleDelta` uses `mutableHandleCount`, which throws on a truncated scan, so every `[handles]` case requires a complete scan. `constexpr long long kHandleSlack = 16;`

- [ ] **Step 1: Write the failing tests.**
  - Unit `TEST_CASE("Values: the birth counter counts mutable births, written or not", "[values][handles]")`: body `| acc | acc := Array new: 10000. 1 to: 10000 do: [:i | acc at: i put: Object new]. acc`. `REQUIRE(birthDelta >= 10000)`; `WARN` the handle delta (expected small: unwritten mutables have no table entry, addendum §1.1).
  - Unit `TEST_CASE("Values: the handle counter sees live written mutables", "[values][handles]")`: setup `Object subclass: #MPt instanceVariableNames: 'x y'. MPt >> setX: ax y: ay  x := ax. y := ay`; body `| acc | acc := Array new: 10000. 1 to: 10000 do: [:i | acc at: i put: (MPt new setX: i y: i)]. acc`. `REQUIRE(handleDelta >= 10000)` and `REQUIRE(birthDelta >= 10000)`.
  - Unit `TEST_CASE("Values: a program that makes no mutable raises neither count", "[values][handles]")`: body `| s | s := 0. 1 to: 100000 do: [:i | s := s + i]. s`. `CHECK(birthDelta <= kHandleSlack)`, `CHECK(handleDelta <= kHandleSlack)`, and `WARN` both (D-i).
  - Conformance `18-value-collections/handle-counter.st`: `"EXPECT: #(true true true)"`; `| b | b := Smalltalk __mutableBirthCount. Object new. { Smalltalk __mutableHandleCount isInteger. Smalltalk __mutableHandleCount >= 0. Smalltalk __mutableBirthCount > b }`.
- [ ] **Step 2: Run; expect failure.** `cmake --build $WT/build_release -j"$(nproc)" && ctest --test-dir $WT/build_release -R "^Values:|18-value-collections"`. Expected: FAIL at compile (unknown functions), so the conformance file never runs red here: run it first against the reference build (`$S/ref-0193/build_release/protost`, `MessageNotUnderstood: __mutableBirthCount`) and record that in the commit message.
- [ ] **Step 3: Implement.** `mutableBirthCount` reads `ctx->space->nextMutableRef.load(std::memory_order_relaxed)` and masks the space id off (the low 40 bits; name the constant `kMutableRefSequenceBits = 40` in `state_prims.cpp` with a comment citing protoCore's `core/space/SpaceInternal.h:24` as the source of the 40-bit split and addendum §11 answer 6: reading `nextMutableRef` is sufficient, with no protoCore accessor); `mutableHandleCount` answers `ctx->space->findMutableCycles(ctx).handles`, after checking the report's `truncated` flag (throw; the Smalltalk primitive answers `-1`). Bind both on `objectProto`. Document them in `docs/debugging.md` ("Counting mutables"), with what each counts and the cost warning of addendum §6.1. `tests/cli/test_src_public_api_only.sh` still passes (only `protoCore.h` is used).
- [ ] **Step 4: Run; expect pass.** Same command. If a no-op delta exceeds 8, stop and report it (D-i).
- [ ] **Step 5: Commit.** `git commit -m "test(values): count protoCore mutable births and table entries for the explicit-state acceptance"`

---

### Task 3: Value-class declarations, records and declaration-time checks

**Files:**
- Modify: `src/frontend/AST.h` (ClassDecl gains `isValueDecl` and the derived names), `src/frontend/Parser.cpp` (`parseClassDecl`), `src/frontend/Compiler.h` (`ClassInfo` gains `isValue`, `valueFields`, `valueDerived`), `src/frontend/Compiler.cpp` (`collectClasses`, the declaration emitter, the message-form recognition of parent §5.1), `src/primitives/object_prims.cpp` (binds; `declareInstVarNames` callers; the V3/V20 guard on every class-creation path and on `addBehavior:`), `lib/kernel/reflection.st`, `CMakeLists.txt`.
- Create: `src/runtime/ValueClass.h`, `src/runtime/ValueClass.cpp`.
- Test: `tests/unit/test_value_classes.cpp` (register it); conformance in `tests/conformance/16-explicit-state/`: `value-subclass-refused.st` (23), `value-superclass-with-ivars-refused.st` (24), `value-mixin-with-ivars-refused.st` (25, both `uses:` and `addBehavior:`), `value-modifier-clause-refused.st` (26), `value-field-name-hides-object-selector.st` (29), `value-field-named-all-refused.st` (44), `value-native-superclass-refused.st` (V18), `value-derivednames-on-subclass-refused.st` (V19), `value-kind-kept-on-redeclaration.st` (V20), `value-reflection-declaration.st` (the declaration half of 32), `value-mixin-addbehavior-refused.st`, `value-kind-kept-mutable-first.st`.

**Interfaces:**
- Produces, in `ValueClass.h` (namespace `protoST`):

  ```cpp
  bool isValueClass(STRuntime&, proto::ProtoContext*, const proto::ProtoObject* cls);
  // Non-derived fields of cls and its value ancestors, root first (the constructor's keywords).
  std::vector<std::string> valueFieldsOf(STRuntime&, proto::ProtoContext*, const proto::ProtoObject* cls);
  // All fields (non-derived then derived per class, root first): the layout of addendum A2.
  std::vector<std::string> valueLayoutOf(STRuntime&, proto::ProtoContext*, const proto::ProtoObject* cls);
  std::string valueConstructorSelector(const std::vector<std::string>& fields); // "x:y:", or "new"
  std::string withSelectorFor(const std::string& field);                        // "withX:", "with_oid:"
  void declareValueClass(STRuntime&, proto::ProtoContext*, const proto::ProtoObject* cls,
                         const std::vector<std::string>& ownFields,
                         const std::vector<std::string>& ownDerived);
  ```

- Produces the runtime selectors `Behavior >> valueSubclass:`, `valueSubclass:instanceVariableNames:`, `valueSubclass:instanceVariableNames:derivedNames:`, `valueSubclass:instanceVariableNames:uses:`, `Behavior >> isValueClass`, and `instVarModifierOf:` answering `#field` for every field of a value class.

- [ ] **Step 1: Write the failing tests.**
  - Unit `TEST_CASE("ValueClasses: valueSubclass: and derivedNames: are parsed in layout order", "[value_classes]")`: `Object valueSubclass: #Rect instanceVariableNames: 'width height' derivedNames: 'area'.` gives a ClassDecl with `isValueDecl`, fields `{"width","height"}` and derived `{"area"}`; clauses in any order give the same lists.
  - Unit `TEST_CASE("ValueClasses: the registry keeps value-ness across REPL inputs", "[value_classes]")`: compile `Object valueSubclass: #P instanceVariableNames: 'x y'.` in one compiler; a second compiler with `setKnownClasses(first.classes())` sees `classes().at("P").isValue` and its fields (review focus 3).
  - Conformance 23: `Object valueSubclass: #P instanceVariableNames: 'x'. P subclass: #Q.` → `"EXPECT-ERROR: P is a value class: subclass it with valueSubclass:"`.
  - Conformance 24: `Object subclass: #Base instanceVariableNames: 'a'. Base valueSubclass: #P3 instanceVariableNames: 'z'.` → `"EXPECT-ERROR: the value class P3 needs a value class or a class without instance variables as its superclass; Base declares 'a'"`.
  - Conformance 25: a mixin `Tagged` with `instanceVariableNames: 'tag'`; `Object valueSubclass: #P instanceVariableNames: 'x' uses: {Tagged}` → `"EXPECT-ERROR: the value class P cannot use Tagged: it declares instance variables ('tag')"`; a second program `value-mixin-addbehavior-refused.st` does it through `addBehavior:`.
  - Conformance 26: `Object valueSubclass: #P instanceVariableNames: 'x' atomicNames: 'y'` → `"EXPECT-ERROR: the value class P cannot declare atomicNames:: every field of a value is fixed at birth"`.
  - Conformance 29: a field `hash` → `"EXPECT-ERROR: the value class P cannot name a field 'hash': its reader would hide Object>>hash"`.
  - Conformance 44: a field `all` → the V7 text naming `withAll:` (pinned phrase *withAll:*).
  - V18: `Array valueSubclass: #Ids instanceVariableNames: 'n'` → `"EXPECT-ERROR: the value class Ids cannot inherit from Array: its instances have a native representation; hold one in a field instead"`.
  - V19: `Object subclass: #Account instanceVariableNames: 'a' derivedNames: 'b'` → `"EXPECT-ERROR: derivedNames: is a clause of valueSubclass: only; Account is declared with subclass:"`.
  - V20: `Object valueSubclass: #P instanceVariableNames: 'x'.` then `Object subclass: #P instanceVariableNames: 'x'.` → `"EXPECT-ERROR: P is already declared as a value class; a class keeps the kind it was declared with"`; the reverse order in `value-kind-kept-mutable-first.st` → `… as a mutable class; …`.
  - `value-reflection-declaration.st`: `"EXPECT: #(true false #field #field #('x' 'y'))"` for `{ P isValueClass. Object isValueClass. P instVarModifierOf: #x. R instVarModifierOf: #area. P instVarNames }` (R a value class with derived `area`).
- [ ] **Step 2: Run; expect failures.** `ctest --test-dir $WT/build_release -R "16-explicit-state/value-|^ValueClasses:"`. Expected: FAIL (`unknown keyword in class declaration: valueSubclass:` and unknown selectors).
- [ ] **Step 3: Implement.** Parser clause; Compiler records and emits one `__declareValueClass:fields:derived:` send after the class is built (only for value classes, so every existing VM listing is unchanged); `declareValueClass` writes A1's records, checks V1, V2, V4, V7, V18 (a fixed list of bootstrap prototypes, addendum A9, kept in `ValueClass.cpp`), V19, and advances the layout epoch. The V18 list leaves the value collections out: they are refused with VC2 by Task 8's guard (addendum §4.9). V3 and V20 cannot live on one creation path: class creation has four (`makeSubclass`, `object_prims.cpp:985`; `makeSubclassWithMixins`, `:1060`; `__subclassNamed:`, `:1993`, the textual path with no clauses; `__subclass:instanceVariableNames:modifiers:uses:`), so write one C++ guard and call it from all four (Task 8 adds VC2 to the same guard). V20 in the value-to-mutable direction is checked next to M11 (`previousDeclaration`, `:492`), since it never reaches `declareValueClass`. A refused declaration leaves no half-built class bound (0.17.0 ruling).
- [ ] **Step 4: Docs.** LANGUAGE.md §3.2 grammar (`valueSubclass:`, `derivedNames:`), a new §4.14 skeleton with §4.14.1 "Declaration" and the V1–V4, V7, V18–V20 texts; STATUS: open D74 "value classes" (filled in by later tasks); CHANGELOG `Unreleased`.
- [ ] **Step 5: Run; expect pass**, then `ctest --test-dir $WT/build_release -R "^docs/"`.
- [ ] **Step 6: Commit.** `git commit -m "feat(values): valueSubclass: and derivedNames: declarations, records and their checks"`

---

### Task 4: Birth: the generated constructor, readers and the refused paths

**Files:**
- Modify: `src/runtime/ValueClass.{h,cpp}` (construction path D-d without initializers yet, hidden parent D-c, generated methods), `src/primitives/object_prims.cpp` (V5 stubs, V8 in `__installMethod:as:` / `__installClassMethod:as:`), `src/primitives/collection_prims.cpp` (`instantiateAs` refuses a value class), `src/frontend/Compiler.cpp` (V8 at compile time for a class it can see), `src/runtime/InstanceTemplate.cpp` (none expected: the template is reused as is; touch only if a test proves otherwise).
- Test: conformance `value-born-complete.st` (1), `value-constructor-order.st` (2), `value-derived-not-in-constructor.st` (6), `value-new-refused.st` (20), `value-zero-fields-new.st` (21), `value-inherited-constructor-refused.st` (22), `value-generated-redefinition-refused.st` (27, constructor half), `value-reader-override-allowed.st` (28), `value-frame-free-new-refused.st`, `value-is-immutable-object.st`, `value-generated-redefinition-late.st`; unit cases in `test_values_no_mutables.cpp` (including `ValuesTestSupport.h`) and `test_value_classes.cpp`.

**Interfaces:**
- Produces `const proto::ProtoObject* constructValue(STRuntime&, proto::ProtoContext*, const proto::ProtoObject* cls, const proto::ProtoObject* const* args, int argc);` (D-d), and the primitive `prim_Value_construct` bound under each class's constructor selector on its metaclass.
- Produces `void installValueProtocol(STRuntime&, proto::ProtoContext*, const proto::ProtoObject* cls)`, called by `declareValueClass` and by `addBehavior:` after a rebuild (parent §5.7).

- [ ] **Step 1: Write the failing tests.**
  - 1: `Object valueSubclass: #Pt instanceVariableNames: 'x y'. (Pt x: 1 y: 2) y` → `"EXPECT: 2"`.
  - 2: `Pt valueSubclass: #Pt3 instanceVariableNames: 'z'.` `{ (Pt3 x: 1 y: 2 z: 3) x. (Pt3 class includesSelector: #x:y:z:) }` → `"EXPECT: #(1 true)"`.
  - 6: `[Rect width: 1 height: 2 area: 3] on: MessageNotUnderstood do: [:e | #mnu]` → `"EXPECT: #mnu"`.
  - 20: `new`, `basicNew` and `newChild` on `Pt`, each under `on: Error do: [:e | e messageText]` → `"EXPECT: #('Pt is a value class: make one with x:y:' 'Pt is a value class: make one with x:y:' 'Pt is a value class: make one with x:y:')"`.
  - 21: `Object valueSubclass: #Unit.` `{ Unit new == Unit new. Unit new class == Unit }` → `"EXPECT: #(false true)"`.
  - 22: `[Pt3 x: 1 y: 2] on: Error do: [:e | e messageText]` → `"EXPECT: 'Pt3 is made with x:y:z:, not x:y:'"`.
  - 27 (constructor half): `Pt class >> x: a y: b  ^ nil` after the declaration → `"EXPECT-ERROR: x:y: is the generated constructor of the value class Pt and cannot be redefined; give your constructor another name"`; a twin `value-generated-redefinition-late.st` installs it through a late method (install-time error).
  - 28: `Pt >> x  ^ 42`, then `(Pt x: 1 y: 2) x` → `"EXPECT: 42"`; and the order "method first, declaration re-run after" (REPL style, two declarations) still answers 42 (D-c).
  - `value-frame-free-new-refused.st` (review focus 2): (a) `Pt new` inside a method called repeatedly (a warm send site, where the 0.19.3 frame-free `new` would apply) is refused every time with the V5 text; (b) a value class with only a derived field answers a value from `new`, because `new` is its constructor (A3). Task 5 extends (b) to check that its `initialize` ran. One `EXPECT:` line combines both.
  - `value-is-immutable-object.st`: `p := Pt x: 1 y: 2. [p instVarNamed: 'x' put: 9] on: ModificationForbidden do: [:e | #mf]. p x` → `"EXPECT: 1"` (the full V13 text is Task 7). This case passes before the code exists (`instVarNamed:put:` already refuses an immutable receiver): mark it "regression pin" in the commit, not fail-first.
  - Unit `TEST_CASE("Values: value-class births add no mutable-table entry", "[values][handles]")`: setup `Object valueSubclass: #Pt instanceVariableNames: 'x y'`; body `| acc | acc := ValueSequence new. 1 to: 10000 do: [:i | acc := acc with: (Pt x: i y: i)]. acc` — **until Task 8**, hold the values in one pre-sized `Array` instead (`acc := Array new: 10000 … acc at: i put: …`; one mutable), and switch to `ValueSequence` in Task 8. `CHECK(delta <= kHandleSlack)`.
  - Unit `TEST_CASE("ValueClasses: a value is an immutable object sharing the template shape", "[value_classes][cells]")`: `setAttribute` on a born value answers another object (it is immutable); two values of a class share their first parent; `WARN` the cells of one birth for 2 and 6 fields (`allocatedCellsCount`).
- [ ] **Step 2: Run; expect failures.** `ctest --test-dir $WT/build_release -R "16-explicit-state/value-|^ValueClasses:|^Values:"`.
- [ ] **Step 3: Implement** D-c, D-d (steps 1, 2, 4, 5), the generated readers, the V5 stubs, V6, V8.
- [ ] **Step 4: Docs.** LANGUAGE.md §4.14.2 "The generated protocol" (the table of parent §5.2, with the placement rule of A5), §4.4 (the V5 note); STATUS D74 text extended.
- [ ] **Step 5: Run; expect pass**, plus `-R "^docs/"`.
- [ ] **Step 6: Commit.** `git commit -m "feat(values): birth from the generated constructor on the immutable template"`

---

### Task 5: Pre-birth `initialize`

**Files:**
- Modify: `src/runtime/Opcodes.h` (`RETURN_FIELDS = 66`), `src/runtime/ExecutionEngine.{h,cpp}` (label table, `check[]`, handler, the pre-birth landing of D-e), `src/runtime/Disassembler.cpp`, `src/runtime/BytecodeModule.{h,cpp}` (operand scan, `setPrebirth`, `prebirthEpilogue`, the `RETURN_FIELDS` stack effect in `computeMaxOperandDepth`, the epilogue pc in `insertExtendPrefixes`), `src/frontend/Compiler.{h,cpp}` (pre-birth mode: fields as temporaries, V10, V12 outside `initialize`, `^` to the epilogue), `src/primitives/object_prims.cpp` (`resolveLateVariables` and install: V9, V12 at install), `src/runtime/ValueClass.cpp` (D-d step 3, the V11 stub).
- Create: `docs/vm-examples/21-value-class.st` and `21-value-class.txt`.
- Test: conformance `value-initialize-validates.st` (3), `value-initialize-normalises.st` (4), `value-derived-field.st` (5), `value-initialize-chain-root-first.st` (7), `value-self-in-initialize-is-error.st` (8), `value-super-in-initialize-is-error.st` (9), `value-assign-outside-initialize-is-error.st` (10), `value-assign-in-block-is-error.st` (11), `value-late-method-assign-is-install-error.st` (12), `value-initialize-sent-later-refused.st` (30), `value-message-form.st` (34), `value-thiscontext-in-initialize-is-error.st`, `value-initialize-caret-ends-initializer.st`, `value-initialize-block-home-return.st`, `value-initialize-unidentified-class.st` (V9); unit emission cases (the unit file includes `ValuesTestSupport.h`).

**Interfaces:**
- Consumes: `constructValue` (Task 4).
- Produces: `Op::RETURN_FIELDS`; `BytecodeModule::setPrebirth(bool)`, `isPrebirth() const`, `prebirthEpilogue() const`; `Compiler::compilePrebirthInitialize(const ast::Node& method, const std::vector<std::string>& layout)`.

- [ ] **Step 1: Write the failing tests.**
  - Unit `TEST_CASE("ValueClasses: pre-birth initialize compiles fields as temporaries and ends with RETURN_FIELDS", "[value_classes]")`: for `Rect >> initialize  area := width * height`, the disassembly has `PUSH_LOCAL`/`STORE_LOCAL` for the three fields, no `PUSH_INSTVAR`, `STORE_INSTVAR`, `PUSH_SELF` or `MAKE_ARRAY`, and ends `RETURN_FIELDS 3`; the module answers `isPrebirth()`.
  - 3: `Span >> initialize` signals `InvalidArgument` for a non-number; a class-side counter `Births` incremented by a class method the initializer calls only after validation stays 0: `"EXPECT: #('Span: low and high are numbers' 0)"`.
  - 4: `(Span low: 5 high: 2) low` → `"EXPECT: 2"`.
  - 5: `(Rect width: 3 height: 4) area` → `"EXPECT: 12"`.
  - 7: `Base` normalises `x` to its absolute value; `Kid` (a value subclass) reads `x` in its own `initialize` and derives `twice := x * 2`; `Kid2` has no `initialize`: `{ (Kid x: -3) twice. (Kid2 x: -4) x }` → `"EXPECT: #(6 4)"`.
  - 8 / 9: `self` / `super` in a value class's `initialize` → `"EXPECT-ERROR: self is not available in initialize of the value class Pt: the value does not exist yet"` (and the `super` text).
  - `value-thiscontext-in-initialize-is-error.st`: the same error for `thisContext` (V10, addendum A6). `thisContext` is otherwise always a compile error with the D17 text (`Compiler.cpp:1749`), so the compiler must test pre-birth mode first and emit V10.
  - 10: `Pt >> moveX: d  x := x + d` → `"EXPECT-ERROR: cannot assign to the field 'x' of the value class Pt: a value is complete at birth; answer a new one with withX:"`.
  - 11: the same assignment inside `[ … ] value` in an ordinary method → the same text.
  - 12: a module imports a value class; a subclass method assigning an inherited field is refused at install with the V12 text.
  - 30: `[(Pt x: 1 y: 2) initialize] on: Error do: [:e | e messageText]` → `"EXPECT: 'initialize of the value class Pt runs only before birth, from x:y:'"`, and `Pt includesSelector: #initialize` is true.
  - 34: `(m Base) valueSubclass: #Kid instanceVariableNames: 'a'.` (message form with a literal name) plus `Kid >> initialize  a := a + 1`: `(Kid a: 1) a` → `"EXPECT: 2"`.
  - V9: a value class bound through `Smalltalk at: #K put: (Object valueSubclass: #K …)` is not identified; installing `K >> initialize` → `"EXPECT-ERROR: initialize of the value class K must be compiled with its class declaration in view"`.
  - `value-initialize-caret-ends-initializer.st`: `initialize  low > high ifTrue: [^ 99]. low := 0` → for `low: 5 high: 1`, the value has `low = 5` (the `^` ended the initializer, its value ignored): `"EXPECT: 5"`.
  - `value-initialize-block-home-return.st`: `initialize  #(1 2) do: [:e | e = 2 ifTrue: [low := e. ^ nil]]` → the value is born with `low = 2`: `"EXPECT: 2"` (review focus 1).
  - Unit `TEST_CASE("Values: births through initialize add no mutable-table entry", "[values][handles]")`: `Span` with a validating, normalising `initialize` (no capturing block), 10 000 births kept alive; `CHECK(delta <= kHandleSlack)`.
  - Extend Task 4's `value-frame-free-new-refused.st` case (b): the value answered by `new` on the derived-only class has the derived field its `initialize` set.
- [ ] **Step 2: Run; expect failures.** `ctest --test-dir $WT/build_release -R "16-explicit-state/value-|^ValueClasses:|^Values:"`.
- [ ] **Step 3: Implement** D-b, D-e, the compiler mode, the chaining of D-d step 3 and the V11 stub. In detail:
  - the epilogue emits each field's actual variable read (`PUSH_CAPTURED` when a block captures the field, otherwise `PUSH_LOCAL`), never a `PUSH_LOCAL` of a stale slot: parent §5.3, "a block in initialize captures fields exactly as it captures temporaries";
  - both non-local-return landing sites (`ExecutionEngine.cpp`, about `:1692` and `:3325`) check `isPrebirth()` on the home frame, unwind to but not including it, reset its `sp` to 0 and continue at `prebirthEpilogue()`;
  - `insertExtendPrefixes` (`BytecodeModule.cpp:225`) shifts `prebirthEpilogue()` with the other pc-valued tables, or the pc is recorded after the last widening;
  - in `computeMaxOperandDepth`, `RETURN_FIELDS n` is `pushes(-n)` and ends reachability, like `RETURN_TOP`.
  Errors found while compiling a de-optimised copy of an inlined block are handled as in 0.17.0 (plan 0170 Task 3).
- [ ] **Step 4: Docs.** LANGUAGE.md §4.14.3 "Birth and `initialize`" (parent §5.3 text and the `Span`/`Rect` examples as checked snippets) and §4.14.4 "Compile-time rules"; `docs/VM.md` example 21 (`disasm_examples.py` regenerates the `.txt`); STATUS D74 extended.
- [ ] **Step 5: Run; expect pass**, plus `-R "^docs/"` (the VM listing check covers example 21).
- [ ] **Step 6: Commit.** `git commit -m "feat(values): pre-birth initialize with automatic chaining, RETURN_FIELDS"`

---

### Task 6: Updates, equality and copies

**Files:**
- Modify: `src/runtime/ValueClass.cpp` (`__withField:value:`, `withAll:`, `=`, `hash`, `copy`, `shallowCopy`, `deepCopy` on the hidden parent), `lib/kernel/reflection.st` if `deepCopy` dispatch needs it.
- Test: conformance `value-withX-new-value.st` (15), `value-withX-revalidates.st` (16), `value-withX-identical-answers-receiver.st` (17), `value-withX-keeps-subclass.st` (18), `value-equality-hash.st` (19), `value-copy-is-receiver.st` (31), `value-withAll-one-birth.st` (35), `value-withAll-unknown-key.st` (36), `value-withAll-derived-key.st` (37), `value-withAll-duplicate-key.st` (38), `value-withAll-malformed.st` (39), `value-withAll-identical-answers-receiver.st` (40), `value-withAll-dictionary.st` (41), `value-withAll-keeps-subclass.st` (42), `value-withAll-revalidates.st` (43), `value-shallow.st` (45), `invariant-value-in-atomic.st` (46), `value-generated-redefinition-refused-withx.st` (27, `withX:` and `withAll:` half), `value-withX-ignores-reader-override.st`; unit cases in `test_values_no_mutables.cpp` (with `ValuesTestSupport.h`).

- [ ] **Step 1: Write the failing tests** (parent §14.2 wording; the assertions):
  - 15: `p := Pt x: 1 y: 2. q := p withX: 3. { p x. q x. q y }` → `"EXPECT: #(1 3 2)"`.
  - 16: `(Span low: 1 high: 3) withLow: 'a'` signals the program's `InvalidArgument` text.
  - 17: `(p withX: p x) == p` → `"EXPECT: true"`.
  - 18: `((Pt3 x: 1 y: 2 z: 3) withX: 9) class == Pt3` → `"EXPECT: true"`.
  - 19: `{ (Pt x: 1 y: 2) = (Pt x: 1 y: 2). (Pt x: 1 y: 2) hash = (Pt x: 1 y: 2) hash. (Pt x: 1 y: 2) == (Pt x: 1 y: 2). (Dictionary new at: (Pt x: 1 y: 2) put: #a; yourself) at: (Pt x: 1 y: 2). (Set new add: (Pt x: 1 y: 2); add: (Pt x: 1 y: 2); yourself) size }` → `"EXPECT: #(true true false #a 1)"`.
  - 31: `{ p copy == p. p shallowCopy == p. p deepCopy = p. p deepCopy == p }` → `"EXPECT: #(true true true false)"`.
  - 35: parent §5.4's `Bounds` with a class-side birth counter incremented in `initialize` through a class method: `(b withLow: 5) withHigh: 10` signals; `(b withAll: { #low -> 5. #high -> 10 }) high` gives 10, and the counter grew by exactly 1 for it: `"EXPECT: #('Bounds: low 5 > high 3' 10 1)"`.
  - 36–39: V14, V15, V16 (also with the same value twice), V17 for `{ 3 }` and for `3`, each with the pinned text of parent §12.
  - 40: `(b withAll: #()) == b` and `(b withAll: { #low -> b low }) == b` → `"EXPECT: #(true true)"`.
  - 41: `b withAll: (Dictionary new at: 'low' put: 1; yourself)` works, String key as Symbol key: `"EXPECT: 1"`.
  - 42: on a `Pt3`, `withAll: { #x -> 9. #z -> 0 }` answers a `Pt3` with `y` copied: `"EXPECT: #(true 9 2 0)"`.
  - 43: a `withAll:` whose final values break the invariant signals, and the counter is unchanged.
  - 45: parent §14.2 test 45, as written there.
  - 46: parent §8.1's `Sensor`, sequentially: 100 `record:` calls with values in 0..50; `snapshot` satisfies `low <= last <= high` and `snapshot high = 50`: `"EXPECT: #(true 50)"`.
  - 27 (second half): defining `Pt >> withX: v` or `Pt >> withAll: c` → V8 texts.
  - `value-withX-ignores-reader-override.st`: `Pt >> x  ^ 42`; `((Pt x: 1 y: 2) withY: 5) instVarNamed: 'x'` → `"EXPECT: 1"` (A5: raw fields).
  - Unit `TEST_CASE("Values: withX: and withAll: add no mutable-table entry", "[values][handles]")`: 10 000 chained `withX:` (kept: the last value and, every 100, one into an `Array new: 100`), and 1 000 `withAll:` with a `Dictionary` argument built **once** outside the loop. `CHECK(delta <= kHandleSlack)`.
- [ ] **Step 2: Run; expect failures.** `ctest --test-dir $WT/build_release -R "16-explicit-state/(value-|invariant-value-in-atomic)|^Values:"` (the filter `16-explicit-state/value-` alone misses test 46).
- [ ] **Step 3: Implement.** `__withField:value:` and `withAll:` validate everything before running anything (parent §5.4 "Checks, all made before anything runs"), apply the identity rule, then call `constructValue`. `withAll:` reads a `Dictionary` argument through `dictionaryEntries` (`CollectionSupport.h`) or the hashed helper, never through `associations` / `associationsDo:`, which make one mutable per entry until Task 14 and would break the handles case. `=` and `hash` per A5. `deepCopy` builds through `constructValue` from each non-derived field's `deepCopy` (parent §5.8).
- [ ] **Step 4: Docs.** LANGUAGE.md §4.14.5 "Updates: `withX:` and `withAll:`" (with the `Bounds` example), §4.14.6 "Equality, copying, no freeze", §10.9 table row "invariant"; STATUS D74.
- [ ] **Step 5: Run; expect pass** (the Step 2 command), plus `-R "^docs/"`.
- [ ] **Step 6: Commit.** `git commit -m "feat(values): withX:, withAll:, equality, hash and copies"`

---

### Task 7: Run-time refusals, reflection, and the removal of `setInstVar:from:to:`

**Files:**
- Modify: `src/primitives/state_prims.cpp` (`compareAndSet:from:to:`, `update:with:` on a value: V13, never `false`; delete the `setInstVar:from:to:` binding and the W1 flag), `src/primitives/object_prims.cpp` (`instVarNamed:put:`, `instVarAt:put:`: V13), `src/primitives/state_prims.h` (`receiverIsWritable`, the failed-CAS branch), `src/runtime/ExecutionEngine.cpp` (`refuseImmutableStore`: the V13 text when the receiver is a value; the plain text otherwise), `lib/kernel/reflection.st`, `tests/conformance/16-explicit-state/cas-immutable-receiver.st` (move off `setInstVar:from:to:`), `docs/tutorial/10-actors-and-futures.md:586`, `docs/tutorial/14-for-the-smalltalk-programmer.md:344`, `tests/CMakeLists.txt` (unregister the CLI test), `docs/LANGUAGE.md` (lines 1563, 1576, the docs-checked snippet `deprecated-cas.st` at 2988–3004, and 3177), `README.md:302`, `docs/VM.md:549`.
- Retire (keep the files, stop registering them, note why at the top): `tests/conformance/16-explicit-state/setinstvar-alias.st` is renamed with a leading underscore to `_retired-setinstvar-alias.st` via `git mv` (the runner skips `_` files; `_` also marks a helper module, `tests/CMakeLists.txt:189–199`, so the header note must say "retired, not a helper"), and `tests/cli/test_cli_setinstvar_deprecation.sh` is unregistered in `tests/CMakeLists.txt`.
- Test: conformance `value-store-refused.st` (13), `value-cas-refused-not-false.st` (14), `setinstvar-removed.st` (86), `instVarIsSet-value-field.st` (103), `value-reflection.st` (32, whole).

- [ ] **Step 1: Write the failing tests.**
  - 13: `[p instVarNamed: 'x' put: 9] on: ModificationForbidden do: [:e | e messageText]` and the same for `instVarAt: 1 put: 9`, then `p x` → `"EXPECT: #('Pt is a value class: its field ''x'' is fixed at birth; nothing was written' 'Pt is a value class: its field ''x'' is fixed at birth; nothing was written' 1)"`.
  - 14: `compareAndSet: #x from: 1 to: 2` and `update: #x with: [:v | v + 1]` on a value each signal `ModificationForbidden` (caught, `#mf`), never answer `false`: `"EXPECT: #(#mf #mf 1)"`.
  - 86: `[Object new setInstVar: #a from: nil to: 1] on: MessageNotUnderstood do: [:e | e messageText]` → `"EXPECT: 'an Object does not understand #setInstVar:from:to:'"` (check the exact `MessageNotUnderstood` text form against an existing conformance test first, and copy it).
  - 103: parent test 103: `{ (Pt x: 1 y: nil) instVarIsSet: #x. (Pt x: 1 y: nil) instVarIsSet: #y. (Rect width: 2 height: 3) instVarIsSet: #area }` → `"EXPECT: #(true false true)"`.
  - 32: `{ Pt isValueClass. Pt instVarModifierOf: #x. Pt instVarNames }` → `"EXPECT: #(true #field #('x' 'y'))"`.
- [ ] **Step 2: Run; expect failures.** `ctest --test-dir $WT/build_release -R "16-explicit-state/(value-|setinstvar-removed|instVarIsSet-value|cas-immutable)"`.
- [ ] **Step 3: Implement.** The CAS success path is unchanged: the V13 text is chosen inside the existing failed-CAS branch (`receiverIsWritable`, `state_prims.h`), which tests `isValueClass` only there, so a value signals and never answers `false`. The store path keeps its instruction sequence: only `refuseImmutableStore` (cold) chooses the text.
- [ ] **Step 4: Docs.** Remove or rewrite every `setInstVar:from:to:` site listed under Files (including the `deprecated-cas.st` snippet, which the docs checker runs). LANGUAGE.md §4.13.5 (the write table gains the "value field" column of parent §11), §4.14.7 "Run-time semantics"; STATUS: D63 to *Closed items* ("removed in 0.20.0"), D74; CHANGELOG `Removed`; ROADMAP's "Planned for a later release" sentence about `setInstVar:from:to:`; the two tutorial mentions.
- [ ] **Step 5: Run; expect pass**, then the whole suite sequentially (the removal touches every user of the selector) and compare the count with `$S/baseline-ctest.log` plus new minus retired.
- [ ] **Step 6: Commit.** `git commit -m "feat(values): refuse every run-time write to a value; remove setInstVar:from:to:"`

---

### Task 8: `ValueSequence`

**Files:**
- Modify: `src/runtime/Bootstrap.{h,cpp}` (D-f: `valueSequenceProto`, `valueSequenceTemplate`, the class name, the global), `src/primitives/collection_prims.cpp` (D-g: `speciesProtoOf`, `makeInstanceOfSpecies`; `asValueSequence` sharing; `asArray` / `asOrderedCollection` on a value sharing), `src/primitives/CollectionSupport.h` (`makeValueSequence(rt, ctx, list)`, `isValueSequence`, and the exports below), `src/runtime/STRuntime.cpp` (the installer call, about `:916–923`; native-class publication; the global binding), `src/primitives/object_prims.cpp` (VC2 in the class-creation guard of Task 3), `lib/kernel/00-manifest.txt`, `lib/kernel/printing.st`, `CMakeLists.txt`.
- Create: `src/primitives/value_collection_prims.cpp`, `lib/kernel/values.st`.
- Test (all in `tests/conformance/18-value-collections/`): `vseq-construct.st`, `vseq-with-eight.st`, `vseq-updates-answer-new.st`, `vseq-update-protocol.st`, `vseq-identity-rule.st`, `vseq-out-of-range.st`, `vseq-mutators-refused.st`, `vseq-mutators-refused-all.st`, `vseq-equality-hash.st`, `vseq-iteration-species.st`, `vseq-conversions.st`, `vseq-conversion-independent.st`, `vseq-holds-nil.st`, `vseq-print.st`, `vseq-not-subclassable.st`; unit cases in `test_values_no_mutables.cpp` (with `ValuesTestSupport.h`).

**Interfaces:**
- Exports through `CollectionSupport.h`, from the anonymous namespaces of `collection_prims.cpp`, what `value_collection_prims.cpp` and Task 9 reuse: `isListBacked`, a non-template `std::function`-style wrapper for `forEachElement`, `speciesProtoOf`, `makeInstanceOfSpecies`, `isSetBacked`, `isDictBacked`, `setData`, `setHashedData`, `stKeySemantics`, `makeAssociation`, `instantiateAs`. Never reimplement them.
- `valueSequenceTemplate` holds an empty `ProtoList` as `__data__`, as `arrayTemplate` does (`Bootstrap.cpp:337–341`); otherwise an empty `ValueSequence` fails `isListBacked` and falls into the `__elementsForIteration` path.
- Produces in `CollectionSupport.h`: `const proto::ProtoObject* makeValueSequence(STRuntime&, proto::ProtoContext*, const proto::ProtoList* data);` (born from the template, immutable) and `bool isValueSequence(STRuntime&, proto::ProtoContext*, const proto::ProtoObject*)`.
- Produces the selectors of addendum §4.4 (class side) and §4.5 / §4.6 (instance side) for `ValueSequence`.

- [ ] **Step 1: Write the failing tests.**
  - `vseq-construct.st`: `{ (ValueSequence with: 1 with: 2 with: 3) size. (ValueSequence new: 2) first. (ValueSequence new: 2 withAll: 7) last. (ValueSequence withAll: #(4 5)) at: 2. ValueSequence new isEmpty }` → `"EXPECT: #(3 nil 7 5 true)"`.
  - `vseq-with-eight.st`: the eight-keyword `with:` → `"EXPECT: #(8 8)"` for `{ s size. s at: 8 }`.
  - `vseq-updates-answer-new.st`: `s := ValueSequence withAll: #(1 2 3). t := s withAt: 2 put: 9. { s asArray. t asArray }` → `"EXPECT: #(#(1 2 3) #(1 9 3))"`.
  - `vseq-update-protocol.st`, from `s := ValueSequence withAll: #(1 2 3)`: `{ (s with: 4) asArray. (s withFirst: 0) asArray. (s withLast: 4) asArray. (s withAt: 4 insert: 9) asArray. (s withAt: 1 insert: 9) asArray. (s withoutAt: 2) asArray. s withoutFirst asArray. s withoutLast asArray. (s withoutFrom: 1 to: 2) asArray. ((ValueSequence withAll: #(1 2 1)) without: 1) asArray. (s withAll: #(4 5)) asArray. (s , #(4)) asArray. (s copyFrom: 2 to: 3) asArray }` → `"EXPECT: #(#(1 2 3 4) #(0 1 2 3) #(1 2 3 4) #(1 2 3 9) #(9 1 2 3) #(1 3) #(2 3) #(1 2) #(3) #(2) #(1 2 3 4 5) #(1 2 3 4) #(2 3))"`.
  - `vseq-identity-rule.st`: `{ (s withAt: 1 put: (s at: 1)) == s. (s without: 99) == s. (s withAll: #()) == s. (s withAt: 1 put: 7) == s }` → `"EXPECT: #(true true true false)"`.
  - `vseq-out-of-range.st`: `withAt: 4 put:`, `withoutAt: 0`, `withAt: 5 insert:` (size 3) and `ValueSequence new withoutFirst`, each `on: SubscriptOutOfBounds do: [:e | #oob]` → `"EXPECT: #(#oob #oob #oob #oob)"`.
  - `vseq-mutators-refused.st`: `{ [s at: 1 put: 0] on: ModificationForbidden do: [:e | e messageText]. [s add: 4] on: ModificationForbidden do: [:e | e messageText]. s asArray }` → `"EXPECT: #('a ValueSequence is a value: at:put: cannot change it; answer a new one with withAt:put:' 'a ValueSequence is a value: add: cannot change it; answer a new one with with:' #(1 2 3))"`.
  - `vseq-mutators-refused-all.st`: for each of `#(#addFirst: #addLast: #removeFirst #removeLast #remove: #addAll: #removeAll: #sort #sort:)` sent with a suitable argument through `perform:`, the result is `#mf` under `on: ModificationForbidden do:` → `"EXPECT: true"` for `(results allSatisfy: [:r | r = #mf])`, and the receiver is unchanged.
  - `vseq-equality-hash.st`: `{ a = b. a hash = b hash. a == b. a = #(1 2). (Dictionary new at: a put: 1; yourself) at: b. (Set new add: a; add: b; yourself) size }` for `a`, `b` two `ValueSequence withAll: #(1 2)` → `"EXPECT: #(true true false false 1 1)"`.
  - `vseq-iteration-species.st`: `{ (s collect: [:e | e * 2]) class. (s select: [:e | e > 1]) asArray. (s reject: [:e | e > 1]) class. (s inject: 0 into: [:a :e | a + e]). (s , #(4)) class. (s detect: [:e | e > 1]) }` → `"EXPECT: #(ValueSequence #(2 3) ValueSequence 6 ValueSequence 2)"` (check how a class prints inside an Array literal against an existing test and copy that form).
  - `vseq-conversions.st`: `{ #(1 2) asValueSequence class. (OrderedCollection withAll: #(1 2)) asValueSequence asArray. (1 to: 3) asValueSequence asArray. s asArray class. s asOrderedCollection class. s asValueSequence == s }` → `"EXPECT: #(ValueSequence #(1 2) #(1 2 3) Array OrderedCollection true)"`.
  - `vseq-conversion-independent.st`: `a := Array withAll: #(1 2 3). v := a asValueSequence. a at: 1 put: 99. b := v asArray. b at: 2 put: 0. { v first. a first. v at: 2 }` → `"EXPECT: #(1 99 2)"`.
  - `vseq-holds-nil.st`: `((ValueSequence with: nil with: 1) withAt: 2 put: nil) asArray` → `"EXPECT: #(nil nil)"`.
  - `vseq-print.st`: `(ValueSequence withAll: #(1 2 3)) printString` → `"EXPECT: 'a ValueSequence(1 2 3)'"`.
  - `vseq-not-subclassable.st`: `ValueSequence subclass: #Path` → `"EXPECT-ERROR: ValueSequence cannot be subclassed; hold one in a field of a value class instead"`; a twin with `valueSubclass:` (VC2, not V18).
  - Unit `TEST_CASE("Values: ValueSequence updates add no mutable-table entry", "[values][handles]")`: from `ValueSequence new`, 10 000 `with:`, then 10 000 `withAt: i put: 0`, then 5 000 `withoutAt: 1`, keeping the final value; and 10 000 `asValueSequence` of one live `Array` kept in a `ValueSequence`. `CHECK(delta <= kHandleSlack)` for each phase.
  - Switch the Task 4 and 5 unit bodies to hold their values in a `ValueSequence` (the `Array` stand-in goes).
- [ ] **Step 2: Run; expect failures.** `ctest --test-dir $WT/build_release -R "18-value-collections|^Values:"`.
- [ ] **Step 3: Implement.** Primitives in `value_collection_prims.cpp`: construction, `at:`, `size`, `first`, `last`, every update of addendum §4.5 over the `ProtoList` operation named there, each ending in `makeValueSequence` (or answering the receiver under the identity rule); conversions sharing the snapshot. In `values.st`: `=`/`hash` inherited, the VC1 refusals (D-h), `species`. `printOn:` goes in `lib/kernel/printing.st` (addendum §4.9). VC2 is checked in C++, not in Smalltalk, because the textual `ValueSequence subclass: #Path` is `__subclassNamed:`: add it to Task 3's class-creation guard (for `subclass:` / `valueSubclass:` on a value collection), and refuse `Object subclass: #ValueSequence` through `refuseReservedClassName` (`object_prims.cpp:474`, addendum §8.1).
- [ ] **Step 4: Docs.** LANGUAGE.md §9 hierarchy diagram, §9.10 rewritten ("Mutable wrappers and values"), new §9.11 "Value collections" with §9.11.1 `ValueSequence` (constructors, updates, refusals, conversions, cost note), §12.8; STATUS: open D75 "value collections", which holds everything of Part B (addendum §8.1): the names (approved, addendum §11 answer 2), and `ValueSequence valueSubclass:` signalling VC2, not V18; D76–D78 belong to Tasks 13, 14 and 16; CHANGELOG.
- [ ] **Step 5: Run; expect pass**, plus `-R "^docs/"`.
- [ ] **Step 6: Commit.** `git commit -m "feat(values): ValueSequence, an immutable sequence with an update protocol"`

---

### Task 9: `ValueMap` and `ValueSet`

**Files:**
- Modify: `src/runtime/Bootstrap.{h,cpp}`, `src/primitives/collection_prims.cpp` (the separate `isValueSetBacked` / `isValueMapBacked` arms after the existing ones in `forEachElement`, with `isSetBacked` / `isDictBacked` unchanged; species, the sharing conversions `asValueMap`, `asValueSet`, `asDictionary`, `asSet`), `src/primitives/value_collection_prims.cpp`, `src/primitives/CollectionSupport.h` (`makeValueMap`, `makeValueSet`, `isValueMap`, `isValueSet`), `lib/kernel/values.st`, `lib/kernel/printing.st`, `src/primitives/object_prims.cpp` (`ValueMap` and `ValueSet` join the VC2 guard and `refuseReservedClassName`), `src/runtime/ValueClass.cpp` (A13: `withAll:` accepts a `ValueMap`).
- Test (`tests/conformance/18-value-collections/`): `vmap-construct.st`, `vmap-updates.st`, `vmap-identity-rule.st`, `vmap-numeric-keys.st`, `vmap-nil-value-is-key.st`, `vmap-reads.st`, `vmap-mutators-refused.st`, `vmap-equality-hash.st`, `vmap-collect-species.st`, `vmap-conversions.st`, `vmap-withAll-malformed.st`, `vmap-print.st`, `vset-construct-dedup.st`, `vset-updates.st`, `vset-identity-rule.st`, `vset-set-ops.st`, `vset-equality-hash.st`, `vset-conversions.st`, `vset-mutators-refused.st`, `vset-print.st`, and `16-explicit-state/value-withAll-valuemap.st`; unit cases in `test_values_no_mutables.cpp` and `tests/unit/test_value_collections.cpp` (create, register); the unit files include `ValuesTestSupport.h`.

- [ ] **Step 1: Write the failing tests.**
  - `vmap-construct.st`: `{ ValueMap new size. (ValueMap withAll: { #a -> 1. #b -> 2 }) size. (ValueMap withAll: { #a -> 1. #a -> 2 }) at: #a. (ValueMap withAll: (Dictionary new at: #k put: 3; yourself)) at: #k }` → `"EXPECT: #(0 2 2 3)"`.
  - `vmap-updates.st`: `m := ValueMap new withAt: #a put: 1. n := m withAt: #b put: 2. o := n withoutKey: #a. { m size. n size. o size. (o includesKey: #a). ((m withAll: { #c -> 3 }) at: #c) }` → `"EXPECT: #(1 2 1 false 3)"`.
  - `vmap-identity-rule.st`: `{ (m withAt: #a put: (m at: #a)) == m. (m withoutKey: #zz) == m. (m withAll: #()) == m }` → `"EXPECT: #(true true true)"`.
  - `vmap-numeric-keys.st`: `((ValueMap new withAt: 1 put: #one) withAt: 1.0 put: #uno) size` and `at: 1` → `"EXPECT: #(1 #uno)"` (LANGUAGE.md §9.6).
  - `vmap-nil-value-is-key.st`: `{ (ValueMap new withAt: #k put: nil) includesKey: #k. (ValueMap new withAt: #k put: nil) at: #k }` → `"EXPECT: #(true nil)"`.
  - `vmap-reads.st`: `at:` of an absent key under `on: KeyNotFound do: [:e | #absent]`, `at:ifAbsent:`, `at:ifPresent:`, `keys class`, `values class`, `(m keys asArray asSortedCollection) asArray` → `"EXPECT: #(#absent 0 2 ValueSequence ValueSequence #(#a #b))"`.
  - `vmap-mutators-refused.st`: `[m at: #a put: 9] on: ModificationForbidden do: [:e | e messageText]` → `"EXPECT: 'a ValueMap is a value: at:put: cannot change it; answer a new one with withAt:put:'"`; `removeKey:` → `… withoutKey:`; `at:ifAbsentPut:` → the generic ending.
  - `vmap-equality-hash.st`: two maps with the same 20 entries built in opposite insertion orders: `{ a = b. a hash = b hash. a == b }` → `"EXPECT: #(true true false)"`; a map ≠ a `Dictionary` with the same entries.
  - `vmap-collect-species.st`: `(m collect: [:v | v * 10]) class` → `"EXPECT: ValueSequence"` (same class-print form as Task 8).
  - `vmap-conversions.st`: `d := Dictionary new at: #a put: 1; yourself. v := d asValueMap. d at: #a put: 2. { v at: #a. v asDictionary class. v asValueMap == v. ({ #x -> 1 } asValueMap) at: #x }` → `"EXPECT: #(1 Dictionary true 1)"`.
  - `vmap-withAll-malformed.st`: `ValueMap withAll: { 3 }` and `ValueMap new withAll: 3` → `"EXPECT: #('withAll: expects key -> value Associations, not 3' 'withAll: expects key -> value Associations, not 3')"`.
  - `vmap-print.st`: `(ValueMap new withAt: #a put: 1) printString` → `"EXPECT: 'a ValueMap(#a->1 )'"` (copy `Dictionary`'s exact print form for one entry from an existing test and keep it parallel).
  - `vset-construct-dedup.st`: `{ (ValueSet withAll: #(1 2 2 3)) size. (ValueSet with: 1 with: 1.0) size }` → `"EXPECT: #(3 1)"`.
  - `vset-updates.st`: `s := ValueSet withAll: #(1 2). { (s with: 3) size. (s without: 1) size. s size. ((s withAll: #(5 6)) includes: 6) }` → `"EXPECT: #(3 1 2 true)"`.
  - `vset-identity-rule.st`: `{ (s with: 1) == s. (s without: 99) == s }` → `"EXPECT: #(true true)"`.
  - `vset-set-ops.st`: `union:`, `intersection:`, `difference:` of `#(1 2 3)` and `#(2 3 4)` as sorted arrays, each result's class `ValueSet` → `"EXPECT: #(#(1 2 3 4) #(2 3) #(1) true)"`.
  - `vset-equality-hash.st`, `vset-conversions.st` (`Set` sharing, `asSet` class), `vset-mutators-refused.st` (`add:` → `… with:`), `vset-print.st` (a one-element set, to avoid depending on order: `'a ValueSet(1)'`, in the print form of addendum §4.9).
  - `16-explicit-state/value-withAll-valuemap.st`: `(b withAll: ((ValueMap new withAt: #low put: 1) withAt: #high put: 5)) high` → `"EXPECT: 5"` (A13).
  - Unit `TEST_CASE("Values: ValueMap and ValueSet updates add no mutable-table entry", "[values][handles]")`: 10 000 `withAt: i put: i`, 5 000 `withoutKey:`, 10 000 `ValueSet with:`, 5 000 `without:`, and 10 000 sharing `asValueMap` of one live `Dictionary`; `CHECK(delta <= kHandleSlack)` per phase.
  - Unit `TEST_CASE("ValueCollections: hashed hash agrees with = across insertion orders and forced collisions", "[value_collections]")`: with keys whose `hash` is forced equal (a class whose `hash` answers 7, as `tests/unit/test_hashed_collections.cpp` forces collisions), two maps with the same entries inserted in different orders are `=` and have equal `hash`; the stored size equals a recount.
- [ ] **Step 2: Run; expect failures.** `ctest --test-dir $WT/build_release -R "18-value-collections|value-withAll-valuemap|^Values:|^ValueCollections:"`.
- [ ] **Step 3: Implement** as Task 8, over `hashedPut` / `hashedGet` / `hashedRemove` / `hashedForEach` with `stKeySemantics()`; `__data__` and `__size__` born in one `setAttributes`; `valueMapTemplate` and `valueSetTemplate` hold an empty `ProtoMap` as `__data__`; reuse the helpers Task 8 exports, never reimplement them; `withAll:` reads a `ValueMap` argument through the hashed helper, never through `associations` / `associationsDo:`; the hash of addendum §4.7 over `ProtoMap::getIterator` slot words.
- [ ] **Step 4: Docs.** LANGUAGE.md §9.11.2 `ValueMap`, §9.11.3 `ValueSet`, §9.11.4 "Equality and hash", §9.11.5 "Conversions" (the addendum §4.8 table), §4.14.5 (`withAll:` takes a `ValueMap`); STATUS D75 (including the `collect:` species and the hashed hash; D77 and D78 belong to Tasks 14 and 16); CHANGELOG.
- [ ] **Step 5: Run; expect pass** (the Step 2 command), plus `-R "^docs/"`.
- [ ] **Step 6: Commit.** `git commit -m "feat(values): ValueMap and ValueSet over protoCore's hashed map"`

---

### Task 10: Cells per operation, the language-level acceptance, MessagePack

**Files:**
- Modify: `src/primitives/msgpack_prims.cpp` (encode `ValueSequence` as an array, `ValueMap` as a map, through `CollectionSupport.h`), `tests/unit/test_value_collections.cpp` (with `ValuesTestSupport.h`).
- Test: `tests/conformance/18-value-collections/values-no-mutable-entries.st`, `tests/conformance/15-binary/msgpack-encodes-value-collections.st`, unit `[cells]` case.

- [ ] **Step 1: Write the failing tests.**
  - Unit `TEST_CASE("ValueCollections: cells per operation", "[value_collections][cells]")`: with `allocatedCellsCount`, measure W (birth of an empty `ValueSequence` and of a 2-element one), a value-class birth (2 and 6 fields), `withX:`, and for n = 2, 5, 100, 10 000: `withAt:put:`, `with:`, `withoutAt:`, `ValueMap withAt:put:`, an identity-rule update, a sharing conversion. `WARN` every figure in one table; `CHECK` only: identity-rule update allocates 0; a sharing conversion allocates at most 4; `withAt:put:` at n = 10 000 allocates at most 64.
  - Conformance `values-no-mutable-entries.st`: `"EXPECT: #(true true true)"`:

    ```smalltalk
    Object valueSubclass: #Vec instanceVariableNames: 'x y'.
    Object subclass: #MVec instanceVariableNames: 'x y'.
    MVec >> setX: ax y: ay  x := ax. y := ay.
    | b0 b1 b2 h0 h1 vs ms m |
    b0 := Smalltalk __mutableBirthCount. h0 := Smalltalk __mutableHandleCount.
    vs := ValueSequence new. m := ValueMap new.
    1 to: 10000 do: [:i | vs := vs with: (Vec x: i y: i). m := m withAt: i put: i].
    b1 := Smalltalk __mutableBirthCount. h1 := Smalltalk __mutableHandleCount.
    ms := Array new: 10000.
    1 to: 10000 do: [:i | ms at: i put: (MVec new setX: i y: i)].
    b2 := Smalltalk __mutableBirthCount.
    { (h0 >= 0) & (h1 >= 0) & (b1 - b0 <= 16) & (h1 - h0 <= 16). b2 - b1 >= 10000. (vs size + m size) = 20000 }
    ```

  - Conformance `msgpack-encodes-value-collections.st`: `(MessagePack encode: (ValueSequence withAll: #(1 2))) = (MessagePack encode: #(1 2))` and the same for a one-entry `ValueMap` against a `Dictionary` → `"EXPECT: #(true true)"` (use the encoder's real selector, read from `lib/kernel/msgpack.st`).
- [ ] **Step 2: Run; expect failures** (MessagePack refuses the classes; the cells case does not exist).
- [ ] **Step 3: Implement** the MessagePack encode arms. If any `CHECK` of the cells case fails, stop and report the figures: do not raise a bound silently.
- [ ] **Step 4: Docs.** LANGUAGE.md §9.11 cost note (the measured W and a short table, replacing the addendum's "expected"), §12.12.3 MessagePack (value collections encode, decode unchanged); STATUS D75; CHANGELOG `Performance` (cells).
- [ ] **Step 5: Run; expect pass.** `ctest --test-dir $WT/build_release -R "18-value-collections/values-no|15-binary/msgpack-encodes-value|^ValueCollections:"`.
- [ ] **Step 6: Commit.** `git commit -m "test(values): cells per operation and zero mutable entries; MessagePack encodes value collections"`

---

### Task 11: Concurrency tests under ThreadSanitizer

**Files:**
- Create: `tests/conformance/16-explicit-state/value-sensor-race.st` (T3), `value-births-under-gc-pressure.st` (T6), `tests/conformance/18-value-collections/vcoll-shared-actors-gc.st` (T7), `vmap-in-atomic-race.st` (T8), `tests/conformance/16-explicit-state/value-shared-between-actors.st` (parent conformance 33). Each uses `asActor` or `Future`, so CMake gives it the `tsan` label.
- Modify: nothing (no source change expected). The TSan build lives in `$S/tsan/protoST/build_tsan` (Task 1).

- [ ] **Step 1: Write the tests.**
  - **T3:** parent §8.1's `Sensor` shared by 4 writer actors (2 500 `record:` each, random values from a seeded `Random`) and 4 reader actors (2 500 `snapshot` each, checking `low <= last <= high`); prints and checks `{ violations. writes. reads }` → `"EXPECT: #(0 10000 10000)"`.
  - **T6:** `"ENV: PROTOCORE_HEAP_LIMIT_CELLS=100000"`; one actor builds 20 000 `Span` values in batches of 100 and sends each batch (a `ValueSequence`) to a second actor, which sums `high - low` over every value; the expected sum is computed independently and compared → `"EXPECT: true"`.
  - **T7:** `"ENV: PROTOCORE_HEAP_LIMIT_CELLS=100000"`; one `ValueMap` of 1 000 entries and one `ValueSequence` of 1 000 elements read by 8 actors concurrently, each folding a checksum 50 times while a ninth actor churns new values; every actor answers the same checksum → `"EXPECT: true"`.
  - **T8:** an object with `atomicNames: 'index'` holding a `ValueMap`; 8 actors × 1 000 `update: #index with: [:m | m withAt: key put: key]` with distinct keys per actor; the final size is exactly 8 000 → `"EXPECT: 8000"`.
  - **33** (`value-shared-between-actors`): many actors read one value, and each answers the same sum → `"EXPECT: true"`.
- [ ] **Step 2: Run them on the release build**, `ctest --test-dir $WT/build_release -R "value-sensor-race|value-births-under|vcoll-shared|vmap-in-atomic|value-shared-between"`; expect pass (the features exist). This is an exception to the fail-first rule of Global Constraints: record it in the commit message.
- [ ] **Step 3: Configure and build under TSan.** Commit the Step 1 tests first (a later fix is its own commit), then `git archive` protoST `HEAD` into a new `protoST` directory under `$S/tsan` (next to the sibling `$S/tsan/protoIO` v0.8.0; if `$S/tsan/protoST` exists, use a new parent directory holding both, and record it in `$S/env.txt`), configure it against `$S/pc-372-tsan` as the CI `tsan` job does, and run `ctest --test-dir $S/tsan/protoST/build_tsan -L tsan -R "16-explicit-state|18-value-collections"` sequentially. Expected: no ThreadSanitizer report. A report is diagnosed and fixed in the runtime, never suppressed without the maintainer.
- [ ] **Step 4: Docs.** STATUS: the tsan counts; LANGUAGE.md §9.11 and §4.14 "values cross actors without a proxy" (with the T8 pattern as a checked snippet if it can run single-threaded).
- [ ] **Step 5: Commit.** `git commit -m "test(values): races and GC pressure on values and value collections (T3, T6, T7, T8)"`

---

### Task 12: Part C1, sealed closure environments for read-only captures

The largest single source of mutables in the measured transaction (1,971 of 5,824 references, addendum §1.1). Addendum §5.2 is the design.

**Files:**
- Modify: `src/frontend/Compiler.h`, `src/frontend/Compiler.cpp` (the scope analysis that fills `ScopeAnalysis::capturedByScope` gains `sealableByScope`; `emitCaptureProlog` and the `Block` case emit the sealed form), `src/runtime/Opcodes.h` (`SEAL_CAPTURED = 67`), `src/runtime/BytecodeModule.{h,cpp}` (the seal table; `computeLocalCount` sees the seal slots; `SEAL_CAPTURED` needs no case in `computeMaxOperandDepth`), `src/runtime/Disassembler.cpp`, `src/runtime/ExecutionEngine.cpp` (the handler, in the dispatch tables), `docs/VM.md`, `docs/LANGUAGE.md` (the closures section: one paragraph), `docs/STATUS.md` (the D70 note gains the sealed-capture sentence).
- Create: `tests/unit/test_sealed_captures.cpp` (register in `tests/CMakeLists.txt`), `tests/conformance/06-blocks/sealed-capture-argument.st`, `sealed-capture-temp-before-block.st`, `sealed-capture-temp-assigned-after.st`, `sealed-capture-loop-assignment.st`, `sealed-capture-nested-block-param.st`, `sealed-capture-shared-environment.st`, `sealed-capture-no-mutable.st`, `docs/vm-examples/22-sealed-capture.st` and its `.txt` listing.

**Interfaces:**
- Opcode `SEAL_CAPTURED = 67`, operand `k` (wide), an index into the module's seal table. Stack effect: none.
- `BytecodeModule`:

  ```cpp
  struct SealEntry {
      int32_t  sealedSlot;                                  // hidden local "__sealed__": nil until sealed
      std::vector<std::pair<uint32_t, uint32_t>> names;     // (constant-pool symbol, local slot)
  };
  size_t addSealEntry(SealEntry e);
  const SealEntry& sealEntry(size_t k) const;
  size_t numSealEntries() const;
  ```

  No loader and no serialized bytecode exist (`deoptEntries_` lives only in memory), so there is no format version to bump; record that in the commit message. `computeLocalCount` (`BytecodeModule.cpp:40–77`) must `see()` every seal-entry slot (`sealedSlot` and each listed local), as it does for deopt entries, or the frame is too small.
- Stack effect: `SEAL_CAPTURED` stays in the `default` case of `computeMaxOperandDepth`.
- Compiler: `ScopeAnalysis::sealableByScope`, a `std::unordered_map<const ast::Node*, bool>` true when every captured name the scope declares is sealable by addendum §5.2's rule (arguments always; temporaries under 2a–2c). Rule 2b is read scope-wide, as addendum §5.2's "Code" paragraph states, because one environment is shared per activation (D-l): all assignments to any sealable name precede the first real block of the scope that references any of them. A name assigned inside a de-optimisable inlined block is not sealable (the rule only ever errs towards today). For a sealed scope: no `MAKE_CAPTURED` / `DEFINE_CAPTURED` prologue; its captured names resolve to their frame locals inside the scope (`PUSH_LOCAL` / `STORE_LOCAL`); one `SEAL_CAPTURED k` is emitted immediately before each `PUSH_BLOCK` of a real block that references any of them, at any depth.
- Handler: if `getLocal(f, e.sealedSlot)` is nil, build `parent->newChild(ctx, /*isMutable=*/false)` (parent: `getCaptured(f)` when it is set and not `PROTO_NONE`, else `bs_.objectProto`, the same choice `MAKE_CAPTURED` makes), then one `setAttributes(ctx, n, names, values)` from the listed locals, read with `readForwardedLocal`, never the raw `getLocal` (`deoptEnter` replaces the slot of every temporary a deopt closure uses with a forward), pinned with `TransientPin`; store the answer with `setLocal(f, e.sealedSlot, d)` and `setCaptured(f, d)`; end with `DISPATCH_SCOPED()`. Otherwise do nothing.

- [ ] **Step 1: Measure the share first.** With the 0.19.3 reference build and copies, in `$S`, of the inventory scripts (`../protoBaseST/.superpowers/sdd/2026-12-30-values-not-mutables/scratch-inventory/count_mutables.st`, `../scratch-protost/gdb_origin2.py`), record the per-origin table of addendum §1.1 in `$S/c1-before.txt`. This is the denominator of the task's result.
- [ ] **Step 2: Write the failing tests.**
  - Unit `TEST_CASE("Sealed captures: a captured argument seals the method's environment", "[closures][sealed]")`: compile `C >> m: x  ^ #(1 2) detect: [:e | e = x] ifNone: [nil]` and assert the method's bytecode contains `SEAL_CAPTURED` and no `MAKE_CAPTURED` (read the module through the existing test helpers of `test_compiler.cpp`).
  - Unit `TEST_CASE("Sealed captures: an assignment inside the capturing block keeps the mutable environment", "[closures][sealed]")`: `C >> s: c  | t | t := 0. c do: [:e | t := t + e]. ^ t` keeps `MAKE_CAPTURED` and emits no `SEAL_CAPTURED`.
  - Unit `TEST_CASE("Sealed captures: an assignment after the capturing block keeps the mutable environment", "[closures][sealed]")`: `| t b | t := 1. b := [t]. t := 2. ^ b value` keeps `MAKE_CAPTURED`; running it answers 2.
  - Unit `TEST_CASE("Sealed captures: an assignment in an inlined loop that also makes the block keeps the mutable environment", "[closures][sealed]")`: `| t bs | bs := OrderedCollection new. 1 to: 3 do: [:i | t := i. bs add: [t]]. ^ (bs collect: [:b | b value]) asArray` keeps `MAKE_CAPTURED`; it answers `#(3 3 3)` (today's semantics, unchanged).
  - Unit `TEST_CASE("Sealed captures: the sealed environment is immutable and makes no mutable", "[closures][sealed][handles]")`: with Task 2's `birthDelta` from `ValuesTestSupport.h`, 10 000 calls of the `m:` method above (here a separate method `m: x in: coll`, as spec §6.2 criterion 5 describes, with the receiver collection held in a variable, so no literal is born per call; `m:`'s own literal would cost one mutable per call until Task 13) raise births by at most `kHandleSlack`; the control (the `s:` method) raises them by at least 10 000.
  - Unit `TEST_CASE("Sealed captures: a name assigned after the first capturing block keeps the whole scope mutable", "[closures][sealed]")`: `| a b x | a := 1. x := [a]. b := 2. ^ [b] value` keeps `MAKE_CAPTURED` and answers 2.
  - Conformance (each `"EXPECT: …"` with today's answer, so a semantic change fails). Top-level variables live in the runtime's module dictionary, which is never sealed, so put each semantic case inside a method and inside a block as well; keep the top-level forms only as extras (one `EXPECT:` line per file combines the answers):
    - `sealed-capture-argument.st`: `C >> m: x  ^ (OrderedCollection new add: 1; add: 2; yourself) detect: [:e | e = x] ifNone: [0]`, `{ C new m: 2. C new m: 5 }` → `#(2 0)`;
    - `sealed-capture-temp-before-block.st`: `| s blocks | s := 10. blocks := (1 to: 3) collect: [:i | [s + i]]. (blocks collect: [:b | b value]) asArray` → `#(11 12 13)`;
    - `sealed-capture-temp-assigned-after.st`: `| t b | t := 1. b := [t]. t := 2. b value` → `2`;
    - `sealed-capture-loop-assignment.st`: the loop of the unit case → `#(3 3 3)`;
    - `sealed-capture-nested-block-param.st`: `((1 to: 3) collect: [:e | (1 to: 2) inject: 0 into: [:a :f | a + (e * f)]]) asArray` → `#(3 6 9)`;
    - `sealed-capture-shared-environment.st`: `| a b x | a := 1. x := [a]. b := 2. ^ [b] value` → `2`;
    - `sealed-capture-no-mutable.st`: births around 10 000 calls of `m: x in: coll` (not the `OrderedCollection new` variant of `m:`) within 16, and around 10 000 calls of `s:` at least 10 000 → `#(true true)`.
    - `tests/conformance/16-explicit-state/value-initialize-captures-sealed.st`, added by whichever of Task 5 and this task runs second: `Object valueSubclass: #Rng instanceVariableNames: 'low high'. Rng >> initialize  ([:e | e < low] value: high) ifTrue: [Error signal: 'high below low']` (a real block capturing a field that the pre-birth `initialize` never assigns); births around 10 000 `Rng low: i high: i + 1` within 16, and `[Rng low: 2 high: 1] on: Error do: [:e | e messageText]` → `#(true 'high below low')`.
- [ ] **Step 3: Run; expect failure.** `cmake --build $WT/build_release -j"$(nproc)" && ctest --test-dir $WT/build_release -R "^Sealed captures:|sealed-capture|value-initialize-captures-sealed"`. Expected: the structural unit cases and `sealed-capture-no-mutable.st` fail; the semantic conformance cases pass already (they pin today's behaviour).
- [ ] **Step 4: Implement** the analysis, the seal table, the opcode, the handler, the disassembler line (`SEAL_CAPTURED k (names: s, x)`), and `22-sealed-capture.st` / `.txt` with `docs/vm-examples/disasm_examples.py`. `PUSH_CAPTURED`, `STORE_CAPTURED`, `DEFINE_CAPTURED`, `MAKE_CAPTURED` and `deoptEnter` are not edited. The new opcode changes existing listings (`07-closure`, `18-non-local-return`): regenerate them with `disasm_examples.py` and rewrite the `docs/VM.md` walk-throughs that describe them (about `:1442–1463` and `:2550–2611`); Task 13 also changes listing 18, so whichever task runs second regenerates it again.
- [ ] **Step 5: Run; expect pass,** then the closure, non-local-return and debugger suites sequentially: `ctest --test-dir $WT/build_release -R "closure|non_local|06-blocks|07-non-local|debugger|dap|^docs/"`.
- [ ] **Step 6: Measure the result.** Re-run Step 1's script on the new build into `$S/c1-after.txt`; write both tables and the captured-environment drop, as measured, into the task's commit message body and into `CHANGELOG.md` `Unreleased` (`Performance`). If the drop is below a third of the 1,971, record it as measured; do not widen the rule to raise it.
- [ ] **Step 7: Docs.** `docs/VM.md` (the opcode, its stack effect, when the compiler emits it, the listing); LANGUAGE.md closures section (a captured variable that is never assigned after its first closure is copied into an immutable environment; the program cannot tell); STATUS D70 sentence.
- [ ] **Step 8: Commit.** `git commit -m "perf(closures): seal environments of read-only captures as immutable objects"`

---

### Task 13: Part C2, read-only literal arrays

Addendum §5.3. D76 is approved (addendum §11 answer 3): literal arrays are read-only. The task runs straight through.

**Files:**
- Modify: `src/runtime/Opcodes.h` (`MAKE_LITERAL_ARRAY = 68`), `src/frontend/Compiler.cpp` (`NodeKind::ArrayLit` emits it; `DynArrayLit` keeps `MAKE_ARRAY`), `src/runtime/BytecodeModule.cpp` (`computeMaxOperandDepth`: `MAKE_LITERAL_ARRAY n` is `pushes(1-n)`, or the operand stack is under-sized), `src/runtime/Disassembler.cpp`, `src/runtime/ExecutionEngine.cpp` (handler), `src/primitives/collection_prims.cpp` (`makeArrayInstance` split into `makeImmutableArrayInstance` and the existing mutable path; every `__data__` / `__size__` write site refuses an immutable receiver: `setData`, `setHashedData`, the sort primitive and the remaining `setAttribute(ctx, dataKey(rt), …)` calls), `src/primitives/CollectionSupport.h` (declaration), `docs/LANGUAGE.md` §2.9 and §9.10, `docs/STATUS.md` (D76), `docs/VM.md`.
- Create: `tests/conformance/09-collections/literal-array-read-only.st`, `literal-array-copy-writable.st`, `literal-array-reads-unchanged.st`, `literal-array-no-mutable.st`, `nested-literal-read-only.st`.
- Modify as needed: any test, example, tutorial listing or kernel method that writes into a literal (each one listed in the commit body).

**Interfaces:**
- `const proto::ProtoObject* makeImmutableArrayInstance(STRuntime&, proto::ProtoContext*, const proto::ProtoList* data);` answers the `born` object `makeArrayInstance` already builds, without `clone(ctx, true)`.
- `void refuseImmutableCollectionWrite(STRuntime&, proto::ProtoContext*, const proto::ProtoObject* receiver, const char* selector);` refuses a write, choosing the text by the receiver's kind: VC4 for an `Array`, the generic VC1 text for a value collection, VC5 for an association (addendum §7). Each write site: `if (written != coll) refuseImmutableCollectionWrite(...)` — where the site today ignores the answer, it now compares it.

- [ ] **Step 1: Find the writers of literals first.** In a scratch worktree only (`git -C $WT worktree add $S/c2-probe HEAD`, never committed), make `MAKE_ARRAY` for `ArrayLit` produce the immutable Array with the refusal in place, run the full conformance suite, `examples/`, the docs snippet checker and protoBaseST's test suite (from a `git archive` copy under `$S`, never in place, because test runs may write files; configure any protoST probe build with `-DCMAKE_PREFIX_PATH=$S/protoio-080`) sequentially, and collect every `ModificationForbidden` from a literal into `$S/c2-hits.txt` with file and line. Keep the list as a record; it feeds Step 5.
- [ ] **Step 2: Write the failing tests.**
  - `literal-array-read-only.st`: `[#(1 2 3) at: 1 put: 9. false] on: ModificationForbidden do: [:e | e messageText includesSubstring: 'is read-only']` → `"EXPECT: true"`; the same for `sort:` and `replaceFrom:to:with:`, with one `EXPECT:` line for the file: `"EXPECT: #(true true true)"`;
  - `literal-array-copy-writable.st`: `| a | a := #(1 2 3) copy. a at: 1 put: 9. a` → `#(9 2 3)`, and `(#(3 1 2) asSortedCollection) asArray` → `#(1 2 3)`;
  - `literal-array-reads-unchanged.st`: `{ #(1 2) class == Array. #(1 2) = {1. 2}. #(1 2) hash = {1. 2} hash. #(1 #(2 3)) printString }` → `#(true true true '#(1 #(2 3))')`;
  - `nested-literal-read-only.st`: `[(#(1 #(2 3)) at: 2) at: 1 put: 0. false] on: ModificationForbidden do: [:e | true]` → `true`;
  - `literal-array-no-mutable.st`: births around 10 000 evaluations of `#(1 2 3) size` within 16; around 10 000 `{1. 2. 3} size` at least 10 000 → `#(true true)`.
- [ ] **Step 3: Run; expect failure** (the writes succeed today; the birth count is 10 000).
- [ ] **Step 4: Implement** (D76 approved, addendum §11 answer 3). Find every write site with `grep -rn "dataKey(rt)\|assocValueKey\|assocKeyKey\|sym\.data" src`; the `sym.data` writers in `math_prims.cpp`, `string_prims.cpp`, `io_prims.cpp`, `exception_prims.cpp` and `object_prims.cpp` write fresh mutable Arrays and are safe, and the grep shows it. The new opcode changes existing listings (`09`, `11`, `12`, `15`, `18`): regenerate them with `disasm_examples.py` and rewrite the `docs/VM.md` prose about them (about `:690`, `:1739–1777`, `:1879`, `:1923`, `:2185`); Task 12 also changes listing 18, so whichever task runs second regenerates it again.
- [ ] **Step 5: Fix every hit** of Step 1 inside protoST with `copy` or a brace; list protoBaseST's hits in the CHANGELOG `Follow-up` section (protoBaseST is not edited).
- [ ] **Step 6: Run; expect pass,** then `ctest --test-dir $WT/build_release -R "09-collections|collections|docs/"` sequentially.
- [ ] **Step 7: Docs.** LANGUAGE.md §2.9 ("a literal array is read-only"; `copy` gives a writable one), §9.10; STATUS D76 with the reason column (Pharo's read-only literals; the Blue Book's writable shared literals); `docs/VM.md`; CHANGELOG `Changed`.
- [ ] **Step 8: Commit.** `git commit -m "feat(literals): literal arrays are born read-only and create no mutable"`

---

### Task 14: Part C3, `Association`s are values

Addendum §5.4. D77 is approved (addendum §11 answer 4): `Association`s are values. The task runs straight through.

**Files:**
- Modify: `src/primitives/collection_prims.cpp` (`makeAssociation`: one `setAttributes` of key and value on the immutable association template; `prim_Assoc_keyPut` / `prim_Assoc_valuePut` compare the write's answer and signal VC5), `src/runtime/Bootstrap.{h,cpp}` (`associationTemplate`, built like `arrayTemplate`), `lib/kernel/collection.st` (`Association class >> key:value:` births through the primitive, not `self new key:value:` when the receiver is `Association` itself; `Association new`, sent to `Association` itself, answers an immutable association (§5.4), while a user subclass's `new` stays mutable; the instance-side `key:value:` refuses as a whole with the VC5 variant that names `->`, instead of sending `key:` first (`:449–452`), which would give the `withKey:` text; new `withKey:` / `withValue:`), the MessagePack decoder's association path if it does not go through `makeAssociation`, `docs/LANGUAGE.md` §9.9, `docs/STATUS.md` (D77).
- Create: `tests/conformance/09-collections/association-is-value.st`, `association-with-key-value.st`, `association-subclass-mutable.st`, `association-no-mutable.st`.
- Modify: `tests/conformance/09-collections/association-creation-equality.st` (the test that writes an association: `(5 -> 6) key: 3 value: 4`; `association-key-value.st` writes none) and any other test that writes an association (listed in the commit body).

**Interfaces:**
- `Association >> withKey: aKey` and `withValue: aValue` answer a new immutable association; `key:` / `value:` / `key:value:` on an immutable association signal VC5; on a mutable one (an instance of a user subclass made with `new`) they write, as today. `Association new` sent to `Association` itself answers an immutable association. The refusal text is chosen by the receiver's kind (VC5 for an association).

- [ ] **Step 1: Find the writers first.** Same method as Task 13 Step 1, into `$S/c3-hits.txt` (protoBaseST's suite from a `git archive` copy under `$S`); keep the list as a record; it feeds Step 5.
- [ ] **Step 2: Write the failing tests.**
  - `association-is-value.st`: `[(1 -> 2) value: 3. false] on: ModificationForbidden do: [:e | e messageText includesSubstring: 'withValue:']` → `true`; the same file also checks that `key:value:` names `->` and that `Association new key: 1` is refused (one combined `EXPECT:` line);
  - `association-with-key-value.st`: `| a | a := 1 -> 2. { (a withValue: 3) value. (a withKey: 0) key. a value. (a withValue: 2) = a }` → `#(3 0 2 true)`;
  - `association-subclass-mutable.st`: `Association subclass: #Slot instanceVariableNames: ''. | s | s := Slot new. s key: #a value: 1. s value: 2. s value` → `2`;
  - `association-no-mutable.st`: births around 10 000 `k -> k` within 16; around 10 000 `Slot new key: k value: k` at least 10 000 → `#(true true)`.
- [ ] **Step 3: Run; expect failure.**
- [ ] **Step 4: Implement** (D77 approved, addendum §11 answer 4).
- [ ] **Step 5: Fix the hits** of Step 1 inside protoST; list protoBaseST's in the CHANGELOG `Follow-up`.
- [ ] **Step 6: Run; expect pass,** then `ctest --test-dir $WT/build_release -R "09-collections|12-builtins|15-binary|hashed"` sequentially.
- [ ] **Step 7: Docs.** LANGUAGE.md §9.9 (an `Association` is a value; `withKey:`, `withValue:`; a subclass made with `new` stays mutable); STATUS D77; CHANGELOG `Changed`; the tutorial collections chapter's association lines.
- [ ] **Step 8: Commit.** `git commit -m "feat(collections): Associations are born immutable values"`

---

### Task 15: Part C4, integer `Interval`s born immutable

Addendum §5.5. No visible change.

**Files:**
- Modify: `src/primitives/collection_prims.cpp` (`makeIntervalInstance`: `intervalProto->newChild(ctx, false)` then one `setAttributes` of start, stop, step), `docs/LANGUAGE.md` §9 `Interval` (one sentence).
- Create: `tests/conformance/09-collections/interval-no-mutable.st`.

- [ ] **Step 1: Write the failing test.** `interval-no-mutable.st`: births around 10 000 `(1 to: k) size` (not inlined: the interval is a receiver of `size`) within 16, plus `(1 to: 5) asArray`, `(1 to: 10 by: 3) asArray` and `(5 to: 1 by: -2) size`, all in one expectation: `"EXPECT: #(true #(1 2 3 4 5) #(1 4 7 10) 3)"`.
- [ ] **Step 2: Run; expect the birth part to fail.**
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run; expect pass,** then `ctest --test-dir $WT/build_release -R "interval|09-collections"`.
- [ ] **Step 5: Commit.** `git commit -m "perf(collections): integer Intervals are born immutable"`

---

### Task 16: Part C5, the `#{…}` value literal

Addendum §5.6. Depends on Task 8 (`ValueSequence`). D78 is approved (addendum §11 answer 5): the spelling is `#{…}`, in 0.20.0.

**Files:**
- Modify: `src/frontend/Lexer.cpp` / `Token.h` (`#{` token), `src/frontend/Parser.cpp` and `AST.h` (`NodeKind::ValueSeqLit`, parsed as a brace), `src/frontend/ASTPrinter.cpp`, `src/frontend/Compiler.cpp` (emit the elements and `MAKE_VALUE_SEQUENCE n`), `src/runtime/Opcodes.h` (`MAKE_VALUE_SEQUENCE = 69`), `src/runtime/BytecodeModule.cpp` (`computeMaxOperandDepth`: `MAKE_VALUE_SEQUENCE n` is `pushes(1-n)`, or the operand stack is under-sized), `src/runtime/Disassembler.cpp`, `src/runtime/ExecutionEngine.cpp` (the handler births through Task 8's `makeValueSequence(rt, ctx, list)`, never `makeArrayInstance`), `docs/LANGUAGE.md` §2.9, §2.10, §9.11, `docs/STATUS.md` (D78), `docs/VM.md` (the repository has no `editors/` or `syntaxes/` grammars: nothing to update there).
- Modify (tests): `tests/unit/test_lexer.cpp` and `test_parser.cpp` (new cases).
- Create: `tests/conformance/18-value-collections/value-literal.st`, `value-literal-no-mutable.st`, `value-literal-errors.st`.

- [ ] **Step 1: Write the failing tests.**
  - Unit `TEST_CASE("lexer reads #{ as the start of a value-sequence literal", "[lexer]")` and `TEST_CASE("parser reads #{ a. b } as a ValueSeqLit with two children", "[parser]")` (lower-case, as the existing names, so the `lexer|parser` filter matches them).
  - `value-literal.st`: `| x | x := 3. { #{ x. x + 1 } class == ValueSequence. #{ x. x + 1 } = (ValueSequence with: 3 with: 4). #{ } isEmpty. (#{ 'a' -> 1 } first) key }` → `#(true true true 'a')`;
  - `value-literal-no-mutable.st`: births around 10 000 `#{ k. k }` within 16 → `true`;
  - `value-literal-errors.st`: `[#{ 1 } at: 1 put: 2] on: ModificationForbidden do: [:e | e messageText includesSubstring: 'withAt:put:']` → `true`.
- [ ] **Step 2: Run; expect failure** (`malformed symbol literal` today).
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run; expect pass,** then `ctest --test-dir $WT/build_release -R "lexer|parser|18-value-collections|02-lexical|03-grammar"`.
- [ ] **Step 5: Docs.** LANGUAGE.md §2.9 (the third bracketed form), §2.10 (the token row), §9.11 (construction); STATUS D78; `docs/VM.md`; the tutorial's value-collections section uses `#{…}` where a brace was only read.
- [ ] **Step 6: Commit.** `git commit -m "feat(syntax): the #{...} literal answers a ValueSequence"`

---

### Task 17: Documentation consolidation and the tutorial

**Files:**
- Modify: `docs/LANGUAGE.md` (read §4.14 and §9.11 end to end; table of contents; §14 deviation summary; §10.9 table), `docs/tutorial/11-advanced-object-model.md` (new section "Values, versions and retries": the §9 pattern table of the parent spec taught once, with `Bounds`, `Sensor` and a `ValueMap` index), `docs/tutorial/08-collections.md` (new section "Value collections"), `docs/STATUS.md` (D74–D78 final text, the *Implemented* lines, D70-style DAP note per D-j, the sealed-capture sentence), `docs/VM.md` (opcodes 66–69 in the opcode table), LANGUAGE.md §2.9, §2.10, §9.9 for Part C, `docs/ROADMAP.md` ("explicit state II shipped in 0.20.0"), `README.md` (feature list), `docs/INTEROP.md` if it lists collection kinds, `tests/conformance/README.md` (`18-value-collections/`), `CHANGELOG.md` (`Unreleased` complete).

- [ ] **Step 1: Write the prose.** Every snippet that states a result uses `"=> …"` so the checker runs it. The tutorial teaches the model first (what a value is, why no freeze), then runnable examples, then the drift anti-patterns: a brace literal where `#{…}` or `with:` avoids a mutable; assigning a captured temporary after its closure (it keeps a mutable environment); `associationsDo:` where `keysAndValuesDo:` makes none; a value holding a mutable collection (shallow).
- [ ] **Step 2: Check names in the documents.** `grep -rn "setInstVar:from:to:" docs README.md lib` shows only historical mentions (CHANGELOG, STATUS closed items, the parent spec).
- [ ] **Step 3: Run the docs tests.** `ctest --test-dir $WT/build_release -R "^docs/"`. Expected: all pass.
- [ ] **Step 4: Commit.** `git commit -m "docs(values): LANGUAGE 4.14 and 9.11, Part C, the tutorial sections, STATUS D74-D78"`

---

### Task 18: Performance: the flatness gate and the plain path

**Files:**
- Create: `benchmarks/micro/value_churn.st`, `benchmarks/value_churn_gate.py`.
- Modify: `benchmarks/README.md`.
- Report: `benchmarks/reports/2026-12-30-release-0.20.0-values.md`, raw data in `benchmarks/reports/data/`.

**Interfaces:**
- `value_churn.st <mode> <rounds> <per>`, modes `put`, `seq`, `value`, `withx`, `map` (addendum §6.2 criterion 3). Each round: `per` churn operations of the mode, then 10 × 200 000 `Array new: 4` timed with `Time millisecondClockValue`; prints `ROUND <r> <writes so far> <ms per 200000>`. At the end prints `BIRTHS <before> <after>` and `HANDLES <before> <after>` (the deltas accumulated around each round's churn phase only, never around the `Array new: 4` timing phase, which alone makes 2 000 000 mutable births per round; every round's values dropped; `__mutableHandleCount` is never called inside a timed phase, and a `-1` answer is a failure) and `VERIFIED <rounds * per>` from a counter incremented by the churn itself.
- `value_churn_gate.py --protost BIN --libdir DIR --rounds 10 --per 500000 --json OUT`: for each mode, copies the binary and `libprotoCore.so*` into a fresh directory under `$S/gate-runs/<n>`, checks with `ldd` that the copy resolves, runs with `LD_LIBRARY_PATH` set to it, verifies `VERIFIED`, and refuses to start while a compiler, `ctest` or another `proto*` process runs (reuse `competitors_running` from `compare_builds.py`). It reports per mode: the ratio (mean of the last two rounds) / (first round), and the birth and handle deltas. Exit status non-zero when a value mode's birth or handle delta exceeds 16 or its ratio exceeds 1.25. It prints `baseline not reproduced` when `put`'s ratio is below 1.3.

- [ ] **Step 1: Write the benchmark and show its baseline.** Run `put` on `$S/ref-0193/build_release/protost` (it needs no new feature): expected a ratio near the F1 report's (≥ 1.3). Record the figure. If it is not reproduced, record that too: it decides how Step 3 is read.
- [ ] **Step 2: Run the gate serially on a quiet machine** on the 0.20.0 build. Each command stays under 10 minutes: run one mode per invocation if needed (`--mode`).
- [ ] **Step 3: Read the result honestly.**
  - Birth or handle deltas over the slack: a bug; fix it (a value path creates a mutable).
  - A ratio above 1.25, or `baseline not reproduced`: stop, write the figures in the report, and escalate to the maintainer (addendum §6.2: the release is blocked until accepted). Do not tune the benchmark to pass.
- [ ] **Step 4: Plain-path non-regression.** `python3 benchmarks/compare_builds.py --json $S/plain-path.json old=$S/ref-0193/build_release/protost new=$WT/build_release/protost --libdir old=$S/pc-372/lib --libdir new=$S/pc-372/lib`, then `perf stat -r 3 -e cycles` of `benchmarks/micro/instances.st`, `vm_ops.st`, `point_new.st` and `benchmarks/comparable/attr_lookup.st` on each build with fresh copies. Part C adds: a closure-heavy run (the existing closure micro-benchmark if `benchmarks/micro/` has one, otherwise a new `benchmarks/micro/closures.st` with `detect:`, `inject:into:` and `do:` over captured arguments, self-reporting its result), a collection-write run (`at:put:` and `add:` loops, for Task 13's pointer comparison), and the inventory transaction of addendum §1.1 measured with `gdb_origin2.py` (births per transaction before and after, the release report's headline table). Report every figure; a slowdown above noise is explained.
- [ ] **Step 5: Write the report** (the gate table, the baseline, the plain-path figures, Task 10's cells table, the Part C births-per-transaction table of Tasks 12–16) and **commit**: `git commit -m "bench(values): value churn flatness gate and the 0.20.0 figures"`

---

### Task 19: Release protoST 0.20.0

**Files:**
- Modify: `CMakeLists.txt` (`project(protoST VERSION 0.20.0 …)`); `CHANGELOG.md` (`## 0.20.0 — <date>`: Added, Changed, Removed (`setInstVar:from:to:`), Performance (Task 18 and Task 10 figures), Tests, Follow-up (protoBaseST, with the shape of addendum §11 answer 1: values are fixed at birth, no `lazyNames:`, atoms draw their oid at construction, keep saved state and memo in a commit-level or space-level map, and become value classes)); `docs/STATUS.md` (header: version, date, protoCore floor 3.6.1, protoIO 0.8.0, test counts); `README.md`, `docs/INSTALLATION.md`, `docs/tutorial/01-introduction.md`, `docs/tutorial/12-tooling.md`: every `0.19.3` that names the current release; `conformance-allow.txt` in step with moved lines.

- [ ] **Step 1: Bring the branch up to date** with `origin/main` (merge), resolve conflicts, `git log --oneline origin/main..HEAD`.
- [ ] **Step 2: Version and documentation edits.** `grep -rn "0\.19\.3" README.md docs/INSTALLATION.md docs/tutorial` shows only historical mentions.
- [ ] **Step 3: Final verification, sequential, each into a log in `$S`** (the audits run here, once):
  1. full `ctest` on `build_release`; the count equals Task 1's plus the new cases minus the retired ones;
  2. `ctest -L tsan` on a TSan build of a fresh `git archive` of `HEAD`, with a sibling protoIO v0.8.0, in a new directory under `$S` (as Task 11 Step 3);
  3. a configure-and-build against the floor `$S/pc-361` (with `-DCMAKE_PREFIX_PATH=$S/protoio-080`), and its `ctest` run;
  4. `python3 ../protoCore/scripts/conformance/check_static.py --repo .` clean (from `$WT`, with `../protoCore` reachable, or the path of the source extract);
  5. `tests/cli/test_src_public_api_only.sh` passes and `grep -rn "proto_internal.h\|ProtoTuple" src/runtime/ValueClass.cpp src/primitives/value_collection_prims.cpp src/primitives/state_prims.cpp` is empty, and `grep -n "isMutable=\*/true" src/primitives/collection_prims.cpp` no longer lists `makeAssociation` or `makeIntervalInstance`;
  6. `ldd` on every binary; `protost --version` prints `protoST 0.20.0`.
- [ ] **Step 4: Commit the release changes.** `git commit -m "Release protoST 0.20.0: explicit state II, value classes, value collections and fewer hidden mutables"`
- [ ] **Step 5: Push and open the PR.** `git push -u origin feat/explicit-state-ii`, then `gh pr create` with a summary, the gate table and the cells table, ending with the attribution line from the session reminder. Wait for green CI on every job (Linux, assertions, the protoCore 3.6.1 floor, ThreadSanitizer, macOS arm64, Windows MSVC). A red job is diagnosed and fixed; never re-run blindly.
- [ ] **Step 6: Merge, tag, release** — only with the maintainer's go-ahead: merge commit; `git tag -a v0.20.0 -m "protoST 0.20.0"`; `git push origin v0.20.0`; `gh release create v0.20.0 --title "protoST 0.20.0" --latest` with the CHANGELOG section.
- [ ] **Step 7: Build the .deb** in the `ubuntu:24.04`-based image as 0.19.x was built (fresh clones of `v0.20.0` and protoIO `v0.8.0`, `-DPROTOCORE_REQUIRE_PACKAGE=ON`, against the protoCore 3.6.2 package; a new build directory name). Check `dpkg-deb -I` shows `Depends: protocore (>= 3.6.2), protocore (<< 4)` and the entry count matches 0.19.3's layout plus `lib/kernel/values.st` and the new docs.
- [ ] **Step 8: Smoke test** in a clean `ubuntu:24.04` container: `protost --version`; the 0.19.3 smoke program; the §4.14 `Bounds` example and a `ValueMap` example print their results; `Object new setInstVar: #a from: nil to: 1` is `MessageNotUnderstood`; `#(1 2) at: 1 put: 3` signals `ModificationForbidden`; `#{ 1. 2 }` prints `a ValueSequence(1 2)`.
- [ ] **Step 9: Publish the .deb** (`gh release upload`), download it back, check its sha256 against the local file and GitHub's asset digest, record it.
- [ ] **Step 10: Final report:** PR, merge commit, tag object, deb digest, test counts, the gate table, the cells table, the protoBaseST follow-up, and every ruling of this plan the addendum did not fix (D-a…D-m, G1–G7), the Part C births-per-transaction table, citing the recorded "Answers (maintainer, 2026-12-30)" of addendum §11.

---

## Review Focus

1. **Non-local returns in pre-birth `initialize`.** A `^` in a real block whose home is `initialize` must land on the pre-birth frame and continue at the epilogue; a `^` to an outer home must propagate with nothing born. Ordinary frames gain no work. Tests: Task 5 (`value-initialize-block-home-return.st`, `value-initialize-caret-ends-initializer.st`).
2. **No path builds a value without the constructor.** `new`, `basicNew`, `newChild`, `instantiateAs`, the 0.19.3 frame-free `new`, `shallowCopy`, `deepCopy`, reflection. Tests: Tasks 4, 6, 7.
3. **A value class declared in one REPL input or module, with methods in a later one.** The compiler must see value-ness through `knownClasses_` and the shared registry, or V12 and pre-birth mode are lost. Tests: Task 3 (unit), Task 5 (12, 34, V9).
4. **No mutable on any value path.** Every update and conversion of Tasks 6–9 must be born immutable; one `makeArrayInstance`, `newChild(ctx, true)` or `Association` on such a path breaks the acceptance. The handle tests catch it; review the diffs for it anyway.
5. **Inherited mutators on value collections.** A mutator defined on `Collection`, `SequenceableCollection` or `HashedCollection` and not refused on the value class would call `setAttribute` on an immutable receiver and lose the write. Every mutator must be refused by name (D-h). Test: `vseq-mutators-refused-all.st` and its hashed twins.
6. **The hashed hash.** It must agree with `=` under forced collisions and different insertion orders (Task 9 unit).
7. **The sealing rule errs only towards today.** A captured name the rule marks sealable but that some path assigns after a closure exists changes program results silently. Review the analysis against: assignments in inlined conditionals and loops, cascades, assignments inside nested inlined blocks, `thisContext` users, the de-optimisation path, and blocks created in both branches of an `ifTrue:ifFalse:`. Tests: Task 12 (`sealed-capture-temp-assigned-after.st`, `sealed-capture-loop-assignment.st`).
8. **No write site forgets the refusal.** Every `__data__`, `__size__`, key and value write in `collection_prims.cpp` (and in `msgpack_prims.cpp`, `string_prims.cpp` or others that write a collection's data, found by `grep -rn "dataKey(rt)\|assocValueKey\|assocKeyKey\|sym\.data" src`) compares its answer with the receiver (D-m). A missed one loses a write to a literal silently.
9. **No mutable is hidden.** Every Part C change makes an object that is never written after birth immutable; none skips the table for an object that is written. Review each `newChild(ctx, false)` the diff adds against the write sites of that object.

## Spec gaps ruled in this plan

- **G1.** `kHandleSlack` is 16, measured in Task 2; above 8 the builder stops and reports (D-i).
- **G2.** The `setInstVar:from:to:` conformance and CLI tests are retired by renaming with a leading underscore and unregistering, never deleted (the no-deletion rule).
- **G3.** The flatness gate's baseline is run on 0.19.3; if `put` does not grow on the machine, the timing criterion is recorded as not demonstrated and escalated, not passed.
- **G4.** MessagePack decoding stays `Array` / `Dictionary`; only encoding accepts value collections (addendum §4.9).
- **G5.** Births are read from the public data member `ProtoSpace::nextMutableRef` (no protoCore accessor exists; addendum §10 gap 1, §11 question 6). The maintainer confirmed this (addendum §11 answer 6, 2026-12-30): reading `nextMutableRef` is sufficient, with no protoCore accessor, so the counting halves of Tasks 13, 15 and 16 stay.
- **G6.** Mixed scopes (one sealable and one assigned-after-capture name) stay mutable (addendum §5.2); Task 12 Step 6 reports how many environments that leaves.
- **G7.** No gate on Tasks 13, 14 and 16: D76, D77 and D78 (`#{…}`, in 0.20.0) are approved (addendum §11 answers 3–5, 2026-12-30).
- Also D-c (hidden parent for overridable generated methods), D-e (pre-birth landing), D-h (refusals by name), D-j (no DAP change), D-k (Part C opcodes), D-l (the sealed local), D-m (refusal by representation).
