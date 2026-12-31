#pragma once
#include "AST.h"
#include "../runtime/BytecodeModule.h"
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace protoST {

class Compiler {
public:
    std::unique_ptr<BytecodeModule> compileModule(const ast::Node& mod);
    bool hasErrors() const { return !errors_.empty(); }
    const std::vector<std::string>& errors() const { return errors_; }

    // F7-REPL: when enabled, module-scope assignments compile to STORE_GLOBAL
    // (and bare module-scope identifiers resolve through globals) instead of
    // module-local slots. This lets each REPL input — compiled as its own
    // BytecodeModule — see the bindings established by previous inputs, since
    // the runtime's `globals()` namespace persists across modules. It has no
    // effect on whole-program / script compilation, which keeps slot-based
    // module locals.
    void setReplMode(bool on) { replMode_ = on; }

    // Instance-variable write groups (see tryEmitInstVarGroup). On by
    // default; PROTOST_IVAR_GROUPS=off in the environment turns them off for
    // every compiler, and this setter for one (the tests compare both paths).
    void setInstVarGroups(bool on) { instVarGroups_ = on; }
    static bool instVarGroupsDefault();

    // Per-scope analysis result. For F3-C1: just the captured names.
    // Computed by analyseClosures(mod) before emission.
    struct ScopeAnalysis {
        // For each Block/MethodDecl AST node pointer, the names this scope DECLARES
        // that any inner block REFERENCES (i.e., must be stored in captured dict).
        std::unordered_map<const ast::Node*, std::unordered_set<std::string>> capturedByScope;
        // Top-level captured names (module scope) — keyed by nullptr.
        std::unordered_set<std::string> moduleCaptured;
        // The control sends (ifTrue:, and:, whileTrue:, to:do:, ...) whose block
        // arguments the analysis treated as inlined: their bodies belong to
        // the enclosing scope, so a variable they use is not captured unless
        // a real block nested in them needs it. Emission inlines exactly
        // these sends (tryEmitInlinedControl), so the two cannot disagree.
        std::unordered_set<const ast::Node*> inlinedSends;
        // Explicit state II (addendum §5.2, C1): for each method or real
        // block whose captured set is not empty, whether every name in it is
        // sealable: an argument; or a temporary whose every assignment is in
        // the scope's own code (never in a real block, never in an inlined
        // block that may be de-optimised), precedes the first real block of
        // the scope that references any captured name of the scope (one
        // environment is shared per activation, so the rule reads the whole
        // scope), and is not in an inlined loop that also makes such a
        // block. A sealed scope keeps its captured names in frame locals and
        // builds one immutable environment (SEAL_CAPTURED); any other is
        // exactly today's mutable environment.
        std::unordered_map<const ast::Node*, bool> sealableByScope;
        // The real blocks a sealed scope emits SEAL_CAPTURED before: each
        // one that the scope creates in its own frame (directly, or inside
        // the blocks it inlines) and whose code names a captured name of the
        // scope, mapped to that scope.
        std::unordered_map<const ast::Node*, const ast::Node*> sealPoints;
    };

    // The control-send shape the compiler inlines, decided from the AST alone.
    enum class InlineShape { None, IfTrue, IfTrueIfFalse, AndOr, WhileTrue, ToDo, IfNil };
    static InlineShape inlineShapeOf(const ast::Node& send);

    // F4-U2: per-class metadata gathered by a pre-pass over the module's
    // top-level forms. Populated by collectClasses(mod) before emission.
    struct ClassInfo {
        std::string name;                       // e.g., "Counter"
        std::string superclassName;             // e.g., "Object"
        std::vector<std::string> instVarNames;  // e.g., {"value"}
        // Class-variable names declared via `classVariableNames: '...'`.
        // Stored on the class object (mangled `_iv_<name>`, same key shape
        // as inst vars) so the prototype-chain attribute walk picks them up
        // from any instance. An assignment from either side writes the
        // declaring class's slot (STORE_CLASSVAR).
        std::vector<std::string> classVarNames; // e.g., {"shared"}
        // Class-side instance variables, declared by the top-level statement
        // `Name class instanceVariableNames: '...'`: slots of the class object
        // itself (each subclass has its own), visible to class-side methods.
        std::vector<std::string> classInstVarNames;
        // Classes mixed in with `uses: { A. B }` (identifiers only): their
        // instance variables are the using class's too.
        std::vector<std::string> mixinNames;
        // S37: the `uses:` clause is an expression the compiler cannot read
        // as a list of class names, so the mixins' variables are unknown.
        bool mixinsUnknown = false;
        // The modifiers of the class's OWN non-plain instance variables
        // (explicit-state spec §6.1); a variable not listed is plain.
        std::unordered_map<std::string, IvarModifier> modifiers;
        // The class is composed at run time by `addBehavior:` / `addParent:`
        // (in this module or an earlier one): parents, and constants, the
        // compiler does not see. The compile-time M9 skips it; the
        // install-time check judges it (Task 6 ruling m1).
        bool behaviorAdded = false;
        // Explicit-state spec §5.1, addendum A7: declared with valueSubclass:
        // (the textual form, or the message form with a literal name). Its
        // OWN non-derived fields (instanceVariableNames:) and derived fields
        // (derivedNames:), each in source order; instVarNames holds both, the
        // non-derived first (the layout of addendum A2).
        bool isValue = false;
        std::vector<std::string> valueFields;
        std::vector<std::string> valueDerived;
    };

    // S37: classes the runtime builds in C++ (Object, Error, Collection, ...).
    // They declare no instance variables a method could name, so a class
    // chain that reaches one of them is fully known. STRuntime publishes them
    // before it compiles the kernel.
    static void publishNativeClasses(const std::vector<std::string>& names);

    // REPL: classes declared by earlier inputs (their instance, class and
    // class-instance variables), so a method entered later can name them.
    // The process-wide record of compiled classes (see Compiler.cpp).
    static std::unordered_map<std::string, ClassInfo> sharedClassRegistrySnapshot();
    void publishToSharedClassRegistry(const ast::Node& module);

    void setKnownClasses(const std::unordered_map<std::string, ClassInfo>& known) {
        knownClasses_ = known;
    }

    void analyseClosures(const ast::Node& module);
    const ScopeAnalysis& analysis() const { return analysis_; }

    const std::unordered_map<std::string, ClassInfo>& classes() const { return classes_; }

    // The modifier of the instance variable `name` as `cls` sees it: its own
    // declaration's, or the one of the superclass or mixin that declares it,
    // walked as instVarsThroughChain walks them. Plain for a name no class in
    // view declares. Reads the classes in view: before compileModule, the
    // shared registry and the known classes; after it, also the module's.
    IvarModifier modifierThroughChain(const std::string& cls, const std::string& name) const;

private:
    std::string currentMethodDebugName_;   // e.g. "A>>inner", for block frame names
    bool reportUndeclaredInMethod(const std::string& name);
    struct Scope {
        std::unordered_map<std::string, int> slots; // name -> slot index
        int nextSlot = 0;
        // Names that should be stored in the captured dictionary instead of
        // local slots. Populated from ScopeAnalysis at scope-entry.
        std::unordered_set<std::string> capturedNames;
        // A sealed scope (ScopeAnalysis::sealableByScope): its captured
        // names, held in its frame locals and reached by its inner blocks
        // through the sealed environment, and the index of its seal entry
        // (BytecodeModule::SealEntry; -1 until the prologue makes it).
        std::unordered_set<std::string> sealedNames;
        // The compiler's own slots (declareHiddenLocal), by their display
        // name; never consulted by name resolution.
        std::unordered_map<std::string, int> hiddenSlots;
        int sealEntry = -1;
        // AST node pointer for this scope (nullptr for module, Block/MethodDecl
        // ast::Node* otherwise). Used to look up capturedByScope[node].
        const ast::Node* astNode = nullptr;
        // The scope's arguments (a subset of `slots`): read-only, as in
        // Smalltalk.
        std::unordered_set<std::string> args;
        // A de-optimised copy of an inlined block (compileDeoptBlock): the
        // frame locals of the enclosing scopes that it, or a block nested in
        // it, uses are reached through a box. isCaptured records each one
        // here, as (name, enclosing slot), the first time it is used.
        bool deoptBoundary = false;
        mutable std::vector<std::pair<std::string, int>> boxed;
        // Hidden slots of this frame that an inlined block's temporaries
        // (and its scope dictionary) used and released: the next inlined
        // block takes them before declaring new ones, so sibling blocks
        // share slots and the frame stays as small as its deepest nesting.
        std::vector<int> freeHidden;
        // The inlined blocks with temporaries that enclose the code being
        // emitted, outermost first: their temporaries' slots and, when a
        // value conditional inside may de-optimise, the slot of the scope's
        // dictionary (DEOPT_ENTER; -1 when there is none).
        struct InlineScope {
            std::vector<int> slots;
            int dictSlot = -1;
        };
        std::vector<InlineScope> inlineScopes;
        // The slot of the dictionary of this frame's own temporaries
        // (DEOPT_ENTER); -1 until a value conditional needs it.
        int frameDictSlot = -1;
    };

    // A deque, not a vector: emission recurses while holding a reference to
    // an enclosing scope (the inlined `to:do:` rebinds its loop variable in
    // `scopes_.back().slots` around the body), and a block literal anywhere
    // in that recursion pushes a scope. std::deque::emplace_back/pop_back
    // never invalidate references to the other elements, whereas a vector
    // reallocation left that reference dangling (D29).
    static bool isMethodScope(const Scope& s);
    // Compile errors for assignments Smalltalk forbids: to a method or block
    // argument (including an inlined to:do: loop variable). Returns true when
    // an error was reported.
    bool reportArgumentAssignment(const std::string& name);
    void reportDuplicateNames(const std::vector<std::string>& names, size_t from,
                              const std::string& where);
    void emitSetInstVarNames(BytecodeModule& m, const ast::Node& classDecl);
    // A textual valueSubclass: declaration (explicit-state spec §5.1).
    void emitValueClassDecl(BytecodeModule& m, const ast::Node& classDecl);
    // Whether a ClassDecl declares any non-plain instance variable.
    static bool hasIvarModifiers(const ast::Node& classDecl);
    // Arguments of the blocks being inlined (a to:do: loop variable, an
    // ifNotNil: arm's argument): the scope whose slots bind them, the name
    // and the slot, innermost last. The slot tells the argument from an
    // inlined block's temporary of the same name bound over it.
    struct InlinedArg {
        const Scope* scope;
        std::string  name;
        int          slot;
    };
    std::vector<InlinedArg> inlinedLoopArgs_;
    // A statement assignment whose value is discarded (0.10.0): emitStatements
    // sets this to the statement, the Assignment case then stores without the
    // DUP and sets `valueDiscarded_`, and the caller omits the POP.
    const ast::Node* discardValueOf_ = nullptr;
    bool valueDiscarded_ = false;
    std::deque<Scope> scopes_;
    std::vector<std::string> errors_;
    ScopeAnalysis analysis_;
    // F4-U2: collected by collectClasses() before emission; queried by
    // downstream passes (e.g., MethodDecl emission) to map inst-var refs.
    std::unordered_map<std::string, ClassInfo> classes_;
    std::unordered_map<std::string, ClassInfo> knownClasses_;

    // Resolve the *transitive* set of class-var names visible inside
    // methods of `className` — that is, this class's own classVarNames
    // unioned with every ancestor's via the `superclassName` chain in
    // `classes_`. Built at method entry so an instance method on a
    // subclass can read a class var declared on its superclass via the
    // same `_iv_<name>` attribute walk. Stops at the first class missing
    // from `classes_` (Object and other built-ins live outside the
    // user-declared graph and contribute no class vars).
    std::vector<std::string> resolveClassVarsFor(const std::string& className) const;
    // F4-U5: name resolution context while emitting a method body. Set on
    // entry to MethodDecl emission, cleared after. Identifier/Assignment
    // emission consults currentInstVars_ to choose between PUSH_LOCAL,
    // PUSH_INSTVAR, and PUSH_GLOBAL.
    std::string currentMethodClass_;
    std::vector<std::string> currentInstVars_;
    // Class-variable name set for the currently emitting method, mirroring
    // currentInstVars_. Reads resolve identically to inst vars (same
    // `_iv_<name>` mangle, same chain walk); writes are accepted on the
    // class-side path and rejected with a compile-time diagnostic on the
    // instance-side path. Cleared at method exit alongside the inst-var
    // context.
    std::vector<std::string> currentClassVars_;
    // True while emitting a class-side method body (the `Class class >> sel`
    // form). Class-var assignments are legal here because `self` IS the
    // class object, so STORE_INSTVAR writes the shared storage.
    bool currentMethodIsClassSide_ = false;
    // S37: the method being emitted belongs to a class whose superclass
    // chain is not fully known here (a class built by the `subclass:`
    // message, a subclass or extension of an imported class): an unresolved
    // lowercase name compiles to PUSH_LATE_VAR / STORE_LATE_VAR, resolved
    // against the real class when the method is installed.
    bool currentMethodLate_ = false;
    // The selector of the method being emitted (empty outside a method).
    // A constant instance variable is assigned only in the instance-side
    // `initialize` (explicit-state spec §6.2).
    std::string currentMethodSelector_;
    // Explicit state II (spec §5.3, §5.5): the method being emitted is an
    // instance-side method of a value class (its fields are never assigned
    // after birth: V12)...
    bool currentMethodIsValue_ = false;
    // ...and, while its initialize is compiled before birth
    // (compilePrebirthInitialize), that method's own module: a `^` emitted
    // into it jumps to the epilogue, and self, super and thisContext are
    // refused (V10) anywhere in the method, its blocks included.
    BytecodeModule* prebirthModule_ = nullptr;
    // The pre-birth `initialize` of the value class `method.text`: a method
    // whose arguments are self (the class) and the class's fields, `layout`
    // (root first; each class's non-derived fields, then its derived ones),
    // read and assigned as temporaries. Every exit reaches one epilogue that
    // pushes each field through its binding (PUSH_CAPTURED for a field a
    // block captures, PUSH_LOCAL otherwise; pre-flight ruling C6) and ends
    // with RETURN_FIELDS. Called by the MethodDecl emission, with the
    // method's class entered (enterMethodClass).
    std::unique_ptr<BytecodeModule> compilePrebirthInitialize(const ast::Node& method,
                                                              const std::vector<std::string>& layout);
    // The store opcode of `:=` to the instance variable `name` of the
    // current method's class, by its modifier (spec §6.2, §6.4, §6.5): a
    // constant in the instance-side `initialize` is STORE_CONST_INSTVAR, and
    // anywhere else M1 (M2 inside a real block); an atomic variable is M4;
    // a write-once variable is STORE_ONCE_INSTVAR, which its emitters always
    // precede with DUP (pre-flight ruling C2).
    // Errors are reported here; the opcode answered keeps the code well
    // formed (the module is not run after an error).
    Op     instVarStoreOp(const std::string& name);
    // Whether `name`, an instance variable of the current method's class, is
    // a constant read by PUSH_CONST_INSTVAR (instance side only, G1).
    bool   isConstantInstVar(const std::string& name) const;
    // Whether the code being emitted is inside a real block of the current
    // method: a block scope between the method scope and here that is not
    // a de-optimised copy of an inlined block.
    bool   insideRealBlock() const;
    // Sets the name-resolution context above for the method declaration `n`
    // (MethodDecl or CallMethodDecl), or clears it.
    void enterMethodClass(const ast::Node& n);
    void leaveMethodClass();
    // Emits a late-bound read or write of `name` (S37).
    void emitLateVar(BytecodeModule& m, Op op, const std::string& name);
    // F7-REPL: see setReplMode(). When true and emission is at module scope
    // (scopes_.size() == 1), top-level assignments target the global
    // namespace so REPL state persists across separately-compiled inputs.
    bool replMode_ = false;
    bool instVarGroups_ = instVarGroupsDefault();

    // F8-1: the source line currently being emitted. Updated on entry to
    // emitStatement / emitExpr from the AST node's `line` field (when valid)
    // and stamped onto every instruction via emit(). Synthesised nodes that
    // lack a line (line == 0) leave the previous value untouched.
    int currentLine_ = 0;

    // True while emitting at the outermost (module) scope.
    bool atModuleScope() const { return scopes_.size() == 1; }

    // S10: true when, in REPL mode, an assignment to `name` inside a block of
    // module-level code (no method body in the scope chain) must bind the
    // session global — no enclosing scope binds `name` as a temporary or
    // argument, so a read of `name` there already resolves as a global
    // (LANGUAGE.md §4.9).
    bool assignsReplGlobalInBlock(const std::string& name) const;

    // Fills the captured or the sealed names of the scope just opened for
    // the method or block `n`, from the closure analysis.
    void   loadCapturedNames(Scope& s, const ast::Node& n) const;
    void   collectClasses(const ast::Node& module);
    void   markBehaviorAdded(const ast::Node& n);
    void   emitExpr(BytecodeModule& m, const ast::Node& n);
    void   emitStatement(BytecodeModule& m, const ast::Node& n);
    // Emits the statements stmts[from..end) as a body does: each statement,
    // with a POP between consecutive ones, so the last one's value stays on
    // the stack. Runs of instance-variable assignments become write groups
    // (tryEmitInstVarGroup). An assignment whose value the next POP would
    // discard is stored without DUP and without that POP. With `discardLast`
    // the caller discards the last value too; the answer is whether the last
    // statement left a value on the stack.
    bool   emitStatements(BytecodeModule& m, const std::vector<ast::NodePtr>& stmts,
                          std::size_t from, std::size_t end, bool discardLast = false);
    // Instance-variable write groups. When stmts[i] starts a run of two or
    // more statements `v := e` that assign instance variables of `self`,
    // where every e after the first can neither run code nor observe `self`,
    // emits the run as IVAR_GROUP ... IVAR_GROUP_END (Opcodes.h) and answers
    // the number of statements it consumed; otherwise emits nothing and
    // answers 0. The run leaves the last value on the stack, as a single
    // statement does.
    std::size_t tryEmitInstVarGroup(BytecodeModule& m, const std::vector<ast::NodePtr>& stmts,
                                    std::size_t i, std::size_t end);
    // Is `n` an assignment that STORE_INSTVAR would perform?
    bool   isInstVarAssignment(const ast::Node& n) const;
    // Can `e` be computed inside a run without running code or reading a
    // variable the run has already written (`written`)? Literals, `self`,
    // temporaries, arguments, captured variables, instance and class
    // variables not yet written, and the SmallInteger fast-path operators
    // (+ - < <= > >= =) on such operands. A global can be undefined (an Error
    // is signalled), so it is not one.
    bool   isInertGroupValue(const ast::Node& e,
                             const std::unordered_set<std::string>& written) const;
    int    declareLocal(const std::string& name);
    // A compiler-owned slot outside the name table (see the definition).
    int    declareHiddenLocal(const std::string& name);
    int    resolveLocal(const std::string& name) const;
    // F8-4: write the current (innermost) scope's slot->name mapping into `m`
    // as a slot-indexed vector, so the DAP Variables panel can show real
    // identifiers instead of "slot N". Call before popping the scope.
    void   recordLocalNames(BytecodeModule& m) const;
    // CLO Part 2: emit the closure-capture prologue for the current scope.
    // For a method (isMethod==true) with a non-empty captured set this emits
    // MAKE_CAPTURED; for both methods and blocks it then copies each captured
    // ARGUMENT's incoming value from its local slot into the captured dict
    // (PUSH_LOCAL <slot> ; STORE_CAPTURED <nameSymbol>). `argNames` is the
    // scope's full args+locals name list; the first `nArgs` entries starting
    // at `argNameOffset` are the argument names. A sealed scope (explicit
    // state II) emits nothing: it records its seal entry instead, for the
    // SEAL_CAPTURED that precedes each of its capturing blocks.
    void   emitCaptureProlog(BytecodeModule& m, bool isMethod,
                             const std::vector<std::string>& argNames,
                             int nArgs, int argNameOffset);
    // 2026-05-24: Compile `<receiver> doYielding: [ :elem | <body> ]` to a
    // bytecode loop using `at:` and `value:` so the block may yield mid-
    // iteration. See docs/archive/design-specs/2026-05-24-doyielding-design.md.
    void   emitDoYieldingLoop(BytecodeModule& m,
                              const ast::Node& receiverNode,
                              const ast::Node& blockNode);
    // 2026-05-24 Tier-S perf: inline canonical conditional / loop sends whose
    // arguments are literal zero-arg blocks (no locals).  Eliminates the
    // PUSH_BLOCK + SEND_KEYWORD + prim_True_ifTrue / invokeBlock chain and,
    // crucially for tight recursion (fib), the nested ExecutionEngine plus
    // the NonLocalReturn C++ throw on `^expr` from inside the block. The
    // inlined body emits into the current frame, so `^expr` becomes a plain
    // local RETURN with no stack unwind. Returns true on inline success;
    // false means the caller should fall through to normal SEND_KEYWORD.
    bool   tryEmitInlinedControl(BytecodeModule& m, const ast::Node& send);
    // The body's statements; the answer is whether it left its value on the
    // stack (always, unless `discardValue` and it ends with an assignment).
    // The block's temporaries become hidden slots of the enclosing frame,
    // reset to nil on every entry (each evaluation of a block has its own
    // temporaries, LANGUAGE.md 6.3) and bound to their names for the body.
    bool   emitInlinedBlockBody(BytecodeModule& m, const ast::Node& block,
                                bool discardValue = false);
    // A literal block the compiler may inline: at most `maxArgs` arguments,
    // any temporaries.
    static bool isInlinableBlock(const ast::Node* b, int maxArgs = 0);
    // The layout of an inlined ifTrue:-family, and: or or: send: the
    // receiver, a Boolean guard with an out-of-line doesNotUnderstand:, and
    // `jumpOp` (taken towards `second`) between the two arms.
    void   emitInlinedConditional(BytecodeModule& m, const ast::Node& send, Op jumpOp,
                                  const std::function<void()>& first,
                                  const std::function<void()>& second);
    // A block literal compiled as a sub-module of its own (the Block case of
    // emitExpr). With `deoptBoundary`, a de-optimised copy of an inlined
    // block: `boxedOut` receives the enclosing frame locals it uses.
    std::unique_ptr<BytecodeModule> compileBlockModule(
        const ast::Node& n, bool deoptBoundary,
        std::vector<std::pair<std::string, int>>* boxedOut);
    // The de-optimised copy of the inlined block literal `blk`, compiled with
    // no inlining into the reserved sub-module `blockIdx` of `m`.
    void   compileDeoptBlock(BytecodeModule& m, const ast::Node& blk, size_t blockIdx,
                             std::vector<std::pair<std::string, int>>& boxedOut);
    // > 0 while compiling a de-optimised copy: nothing is inlined in it.
    int    deoptDepth_ = 0;
    // Jumps of any length. A forward jump is emitted as one word with a
    // placeholder operand (emitForwardJump answers its byte position); once
    // its target is known, resolveForwardJumps writes the operand, widening
    // the jump with EXTEND prefixes when the distance does not fit in a
    // byte. A construct resolves its own forward jumps together, at its end,
    // so that widening one moves the targets of the others correctly.
    // Inner constructs are resolved before, and widening an outer jump never
    // crosses a jump already emitted, except a loop's own back edge: a loop
    // calls closeLoop, which widens its exit jump before it emits the
    // JUMP_BACK.
    struct ForwardJump { std::size_t pos; std::size_t target; };
    std::size_t emitForwardJump(BytecodeModule& m, Op op);
    void   resolveForwardJumps(BytecodeModule& m, std::vector<ForwardJump> jumps);
    // Emits the JUMP_BACK to `loopStart` and points the exit jump at
    // `exitPos` just past it.
    void   closeLoop(BytecodeModule& m, std::size_t loopStart, std::size_t exitPos);
    // Returns true if `name` appears in the capturedNames set of the current
    // scope or any enclosing scope (innermost-first lookup).
    bool   isCaptured(const std::string& name) const;
    void   error(const std::string& msg);
};

} // namespace protoST
