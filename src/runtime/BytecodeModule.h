#pragma once
#include "Opcodes.h"
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace proto { class ProtoContext; class ProtoObject; class ProtoString; }

namespace protoST {

class BytecodeModule {
public:
    enum class ConstKind : uint8_t {
        // nil, true and false have their own opcodes (PUSH_NIL, PUSH_TRUE,
        // PUSH_FALSE) and a block its PUSH_BLOCK, so none is a constant.
        Integer, Float, String, Symbol, Char,
        // Resolves to `Bootstrap::unsetMarker` at runtime. Emitted by the
        // call-form method prologue so the dispatcher's "unset" sentinel can
        // be compared against named-arg slots without going through the
        // SymbolTable. Carries no payload — the runtime substitutes the
        // bootstrap singleton when this constant is pushed.
        UnsetMarker,
        // An integer literal beyond the 64-bit range: digits in `sval`, radix in
        // `ival`; materialised with ProtoContext::fromString as a LargeInteger.
        LargeInteger,
        // A `#[...]` byte array literal: the raw bytes in `sval`;
        // materialised as a ByteArray (BytesSupport.h makeBytes).
        Bytes,
    };

    struct Const {
        ConstKind kind;
        // Integer: the value; LargeInteger: the radix; Symbol: the number of
        // colons of the selector, counted once at intern time (a keyword
        // send's argument count, read on every send).
        long long ival = 0;
        double    fval = 0.0;
        std::string sval;
        // Symbol: `value`, `value:`, `value:value:`, ... -- a selector that
        // evaluates a block, decided once at intern time (read on every send).
        bool        blockValue = false;
    };

    BytecodeModule() = default;
    ~BytecodeModule();
    BytecodeModule(const BytecodeModule&) = delete;
    BytecodeModule& operator=(const BytecodeModule&) = delete;

    // emission
    // `line` is the 1-based source line the instruction originates from;
    // 0 means "unknown". One line entry is recorded per emitted 2-byte
    // instruction word. With wide operands an instruction may span several
    // words (one or more EXTEND prefixes plus the real opcode word); each
    // word records the same line and its own byte-start, so the line map
    // stays correct for variable-width instructions (BL-2).
    void emit(Op op, uint8_t arg, int line = 0);

    // BL-2: emit `op` with a possibly-wide operand. When `arg` exceeds 255 an
    // EXTEND prefix word is emitted carrying the high byte(s); the engine
    // latches those bits and combines them with the real word's low byte.
    // Operands up to 2^24-1 are supported (two EXTEND prefixes at most).
    void emitWide(Op op, unsigned int arg, int line = 0);

    // patching (for jumps) — patchArg rewrites only the arg byte of an
    // already-emitted instruction word, so the line map is unaffected.
    size_t  pos() const { return bytes_.size(); }
    void    patchArg(size_t bytePos, uint8_t arg) { bytes_[bytePos + 1] = arg; }

    // Wide forward jumps. A forward jump is emitted as one word before its
    // target is known. When its operand turns out not to fit in a byte, the
    // compiler widens it in place: insertExtendPrefixes inserts `count`
    // EXTEND words in front of the word at `bytePos`, shifting everything
    // after it, together with the line map, the word-start table and the
    // scoped-local ranges. The distance from the jump word to its target is
    // unchanged, since both move by the same amount; a jump already emitted
    // whose span crosses `bytePos` is NOT adjusted, so the caller widens a
    // jump before emitting any backward jump over it.
    void    insertExtendPrefixes(size_t bytePos, unsigned int count);
    // Writes `arg` into the instruction at `bytePos` that carries `prefixes`
    // EXTEND words in front of its opcode word: the high bytes into the
    // prefixes, the low byte into the opcode word. `arg` must fit.
    void    patchWideArg(size_t bytePos, unsigned int prefixes, unsigned int arg);
    // The EXTEND words an operand needs (0, 1 or 2).
    static unsigned int extendPrefixesFor(unsigned int arg) {
        return arg > 0xFFFFu ? 2u : arg > 0xFFu ? 1u : 0u;
    }

    // constants
    size_t  addInteger(long long v);
    size_t  addFloat(double v);
    size_t  addLargeInteger(const std::string& digits, int radix);
    size_t  addString(const std::string& s);
    size_t  internSymbol(const std::string& s);  // de-duplicated
    size_t  addChar(const std::string& utf8);
    size_t  addBytes(const std::string& bytes);
    // Push-an-unset-sentinel constant. Idempotent: adding it twice is
    // allowed but the cache only needs a single live entry; we still
    // append, leaving deduplication to the compiler if it cares.
    size_t  addUnsetMarker();

    // accessors
    const std::vector<uint8_t>& bytes() const { return bytes_; }
    long long           constInteger(size_t i) const { return consts_[i].ival; }
    unsigned int        constSymbolColons(size_t i) const {
        return static_cast<unsigned int>(consts_[i].ival);
    }
    bool                constIsBlockValue(size_t i) const { return consts_[i].blockValue; }
    double              constFloat(size_t i)   const { return consts_[i].fval; }
    const std::string&  constString(size_t i)  const { return consts_[i].sval; }
    const std::string&  constSymbol(size_t i)  const { return consts_[i].sval; }
    ConstKind           constKind(size_t i)    const { return consts_[i].kind; }
    size_t              numConsts()            const { return consts_.size(); }

    // The `__bc_ptr__` cell runtime `runtimeSerial` gave the closures over
    // this module, or nullptr before it created one (BlockCode.h).
    const proto::ProtoObject* codeRefFor(std::uint64_t runtimeSerial) const {
        const CodeRef* c = codeRef_.load(std::memory_order_acquire);
        return (c && c->runtimeSerial == runtimeSerial) ? c->cell : nullptr;
    }
    // Whether a runtime owns this module and every block in it, for the
    // runtime's lifetime (STRuntime::adoptModule, loaded files): only then do
    // the closures over it share one anchored `__bc_ptr__` cell (BlockCode.h).
    bool runtimeOwned() const { return runtimeOwned_.load(std::memory_order_relaxed); }
    // Marks this module and its blocks, recursively. Called once, before the
    // module first runs.
    void markRuntimeOwned() const {
        runtimeOwned_.store(true, std::memory_order_relaxed);
        for (const auto& b : blocks_) b->markRuntimeOwned();
    }
    // Whether some runtime's `__bc_ptr__` cell is published.
    bool hasCodeRef() const { return codeRef_.load(std::memory_order_acquire) != nullptr; }
    // Publishes `cell` as runtime `runtimeSerial`'s `__bc_ptr__` cell for
    // this module. Answers true when it is published; false when a cell is
    // already published (by another thread, or by another runtime, whose
    // cell stays: a module belongs to the runtime that runs it, see the
    // per-constant caches below).
    bool publishCodeRef(std::uint64_t runtimeSerial, const proto::ProtoObject* cell) const;

    // ---------------------------------------------------------------------
    // Per-constant runtime caches (D25)
    //
    // A module is immutable once it executes, but the engine resolves some
    // constants lazily and caches the result on the module: the interned
    // symbol (constSym), the mangled instance-variable key (ivSymbol) and the
    // parsed call-form descriptor (callDescriptor). Several worker threads
    // can execute a module for the first time at the same moment, so these
    // caches must be safe for concurrent first use:
    //
    //   * All three live in one table with one entry per constant, allocated
    //     on first use at the module's constant count and published with a
    //     compare-and-swap. A published table is never resized or freed
    //     while the module lives, so a reader can never see a freed buffer.
    //     (Only a hand-built module that gains constants after it first ran
    //     needs a larger table; that table is published in front of the old
    //     one, and the old one is kept until the module is destroyed.)
    //   * Every entry is an atomic. Symbol entries are filled with a plain
    //     store: racing threads store the same pointer, because interned
    //     symbols are unique per ProtoSpace and inline symbols are
    //     bit-identical. Symbols are perpetual (never collected), so caching
    //     the raw pointer needs no GC root.
    //   * A call descriptor is parsed off to the side and published with a
    //     compare-and-swap from null; the loser drops its copy and uses the
    //     winner's. A published descriptor is immutable.
    //
    // The fast paths below are one table load, a bounds check and one slot
    // load.
    // ---------------------------------------------------------------------

    // Both fast paths below are forced inline (0.17.0): they run on every
    // instance-variable read and every send, and GCC stopped inlining
    // ivSymbol into PUSH_INSTVAR once runLoop grew by three handlers, which
    // cost about 16 cycles per plain read (the 0.17.0 §14.1 gate). The slow
    // paths stay out of line.
#if defined(_MSC_VER)
#define PROTOST_MODULE_INLINE __forceinline
#else
#define PROTOST_MODULE_INLINE inline __attribute__((always_inline))
#endif

    // Interned symbol for constant-pool entry `i`, cached. The opcodes that
    // resolve a name — SEND_* (the selector), PUSH/STORE_GLOBAL,
    // PUSH/STORE_CAPTURED — run constantly; calling createSymbol (a SymbolTable
    // hash over a freshly parsed rope) on every execution was measured as a
    // dominant message-path cost. The symbol for a given constant never
    // changes, so it is interned once and cached.
    PROTOST_MODULE_INLINE const proto::ProtoString* constSym(proto::ProtoContext* ctx,
                                                         size_t i) const {
        if (const ConstCache* c = constCache_.load(std::memory_order_acquire);
            c && i < c->size) {
            if (const proto::ProtoString* s =
                    c->entries[i].sym.load(std::memory_order_acquire))
                return s;
        }
        return constSymSlow(ctx, i);
    }

    // Cached interned "_iv_<name>" symbol for constant-pool entry `i` — the
    // mangled instance-variable storage key (PUSH_INSTVAR / STORE_INSTVAR).
    // Same rationale as constSym; a separate entry because the key carries
    // the "_iv_" prefix.
    PROTOST_MODULE_INLINE const proto::ProtoString* ivSymbol(proto::ProtoContext* ctx,
                                                         size_t i) const {
        if (const ConstCache* c = constCache_.load(std::memory_order_acquire);
            c && i < c->size) {
            if (const proto::ProtoString* s =
                    c->entries[i].ivSym.load(std::memory_order_acquire))
                return s;
        }
        return ivSymbolSlow(ctx, i);
    }

    // Instance-variable write groups (Op::IVAR_GROUP / IVAR_GROUP_END). One
    // entry per write of a run: the constant naming the variable, the
    // write's position in the run (0 = first) and the run's length. The
    // entries of a run are contiguous, so the run's first entry is
    // `index - position`.
    struct InstVarGroupEntry {
        uint32_t nameConst = 0;
        uint16_t position  = 0;
        uint16_t count     = 0;
    };
    // The longest run the compiler forms; it bounds the extra operand-stack
    // depth a run needs (its values stay on the stack until the last write).
    static constexpr uint16_t kMaxInstVarGroup = 16;
    size_t addInstVarGroupEntry(uint32_t nameConst, uint16_t position, uint16_t count) {
        groupEntries_.push_back(InstVarGroupEntry{nameConst, position, count});
        return groupEntries_.size() - 1;
    }
    const InstVarGroupEntry& instVarGroupEntry(size_t i) const { return groupEntries_.at(i); }
    size_t numInstVarGroupEntries() const { return groupEntries_.size(); }

    // De-optimisation of an inlined value conditional (Op::DEOPT_ENTER /
    // DEOPT_EXIT): when the receiver is not a Boolean, the expression is sent
    // for real, with closures compiled from the inlined block literals. Those
    // closures reach the enclosing frame's uncaptured locals through a box (a
    // captured dict built for the send). One entry per conditional names:
    //   boxSlot         the frame slot that holds the box during the send;
    //   scopeDictSlots  for each scope enclosing the conditional that declares
    //                   temporaries, outermost first (the frame's own
    //                   temporaries, then each inlined block with
    //                   temporaries), the frame slot holding that scope's
    //                   dictionary once a closure shares its variables;
    //   locals          every frame local the closures use: its name, its slot
    //                   and the index in scopeDictSlots of the scope that
    //                   declares it, or kReadOnly for an argument (a method or
    //                   block argument, a to:do: loop variable, the argument
    //                   of an inlined block), which is copied into the box.
    struct DeoptLocal {
        static constexpr int32_t kReadOnly = -1;
        uint32_t nameConst = 0;
        uint32_t slot      = 0;
        int32_t  scope     = kReadOnly;
    };
    struct DeoptEntry {
        uint32_t boxSlot = 0;
        std::vector<uint32_t>   scopeDictSlots;
        std::vector<DeoptLocal> locals;
    };
    size_t addDeoptEntry() {
        deoptEntries_.emplace_back();
        return deoptEntries_.size() - 1;
    }
    DeoptEntry&       deoptEntry(size_t i)       { return deoptEntries_.at(i); }
    const DeoptEntry& deoptEntry(size_t i) const { return deoptEntries_.at(i); }
    size_t numDeoptEntries() const { return deoptEntries_.size(); }

    // Explicit state II (0.20.0, addendum §5.2, C1): the operands of
    // SEAL_CAPTURED. A scope whose captured names are all sealable keeps them
    // in frame locals; each entry names
    //   sealedSlot  the scope's hidden local `__sealed__`: nil until the
    //               activation's sealed environment is made, then that
    //               environment, so repeated sealing sites share one;
    //   names       each captured name (a constant-pool symbol) and the
    //               local slot that holds its value;
    //   rootParent  the environment's parent is Object (a method, as
    //               MAKE_CAPTURED 0 makes it), not the inherited environment
    //               (a block, as MAKE_CAPTURED 1).
    // Like the de-optimisation entries, the table lives only in memory: no
    // serialized bytecode exists.
    struct SealEntry {
        int32_t  sealedSlot = 0;
        std::vector<std::pair<uint32_t, uint32_t>> names;   // (constant-pool symbol, local slot)
        bool     rootParent = false;
    };
    size_t addSealEntry(SealEntry e) {
        sealEntries_.push_back(std::move(e));
        return sealEntries_.size() - 1;
    }
    const SealEntry& sealEntry(size_t k) const { return sealEntries_.at(k); }
    size_t numSealEntries() const { return sealEntries_.size(); }
    // Turns every PUSH_LOCAL / STORE_LOCAL of a slot that a de-optimisation
    // entry may forward (a temporary it shares) into PUSH_SHARED_LOCAL /
    // STORE_SHARED_LOCAL. Called once the module's code is complete; the
    // instruction size does not change, so no jump moves.
    void routeSharedLocals();

    // S37: late-bound variables (Op::PUSH_LATE_VAR / STORE_LATE_VAR). Set
    // by the compiler on the body of every method of a class whose chain it
    // could not see (the late-bound instructions may be in the body or in its
    // blocks; there may be none): whether a read of a name the class does not declare falls
    // back to a global (the REPL, whose session variables are lowercase
    // globals), and the method's argument and temporary names, which may not
    // reuse the name of an instance variable the class turns out to have.
    void setLateBinding(bool readsFallBackToGlobals, std::vector<std::string> methodNames) {
        hasLateBinding_  = true;
        lateReadsGlobal_ = readsFallBackToGlobals;
        lateMethodNames_ = std::move(methodNames);
    }
    bool hasLateBinding() const { return hasLateBinding_; }
    // Whether this module is the de-optimised copy of an inlined block
    // (Compiler::compileDeoptBlock): a real block only when the receiver of
    // the inlined send is not a Boolean, standing for code the source wrote
    // inline. A constant may be assigned in it (explicit-state spec §6.2);
    // install-time resolution reads the flag to tell such a copy from a
    // real closure.
    void setDeoptCopy(bool deoptCopy) { isDeoptCopy_ = deoptCopy; }
    bool isDeoptCopy() const { return isDeoptCopy_; }

    // Explicit state II (0.20.0, spec §5.3, addendum A6, plan decision D-e):
    // the pre-birth `initialize` of a value class. Its arguments are self
    // (the class) and the class's fields in layout order, `prebirthFields()`,
    // which its code reads and assigns as temporaries. Every exit reaches one
    // epilogue, at byte offset `prebirthEpilogue()`, which pushes each field
    // and ends with RETURN_FIELDS. A `^` in the method's own code jumps
    // there; a non-local return whose home is a frame running this module
    // lands there too (ExecutionEngine): the frame continues at the epilogue
    // instead of returning. Set by Compiler::compilePrebirthInitialize.
    void setPrebirth(bool prebirth) { isPrebirth_ = prebirth; }
    bool isPrebirth() const { return isPrebirth_; }
    void setPrebirthFields(std::vector<std::string> fields) { prebirthFields_ = std::move(fields); }
    const std::vector<std::string>& prebirthFields() const { return prebirthFields_; }
    void setPrebirthEpilogue(size_t pc) { prebirthEpilogue_ = pc; }
    size_t prebirthEpilogue() const { return prebirthEpilogue_; }
    // The jumps of the method's `^`s to the epilogue, while the method is
    // compiled: each is emitted three words wide (EXTEND EXTEND JUMP) with
    // its operand left 0, and patched with the epilogue's offset once the
    // epilogue exists. The byte offsets of their first word are shifted by
    // insertExtendPrefixes, as the epilogue's is (pre-flight ruling C8).
    void addPrebirthExit(size_t pos) { prebirthExits_.push_back(pos); }
    const std::vector<size_t>& prebirthExits() const { return prebirthExits_; }

    bool lateReadsFallBackToGlobals() const { return lateReadsGlobal_; }
    const std::vector<std::string>& lateMethodNames() const { return lateMethodNames_; }
    // The resolution of the module's late-bound instructions, done once, by
    // the first install of the method (before any thread can run the body).
    // Three states, so a second install of the same body racing the first
    // (the same compiled module run twice, a reflective re-install) never
    // installs it half rewritten: beginLateResolution answers true for the
    // one caller that resolves; every other caller waits for lateResolved()
    // (or, when the resolver failed and released it with
    // finishLateResolution(false), tries again and meets the same error).
    // A later install keeps the resolution, as a method compiled against a
    // known class keeps its instructions wherever it is installed.
    //
    // Thread safety: resolveLateOp writes the instruction bytes in place,
    // through a const module, only between a successful beginLateResolution
    // and finishLateResolution(true); the release/acquire pair on the state
    // publishes the rewritten bytes to every thread that sees it resolved,
    // and no thread runs the body before that (it is installed after).
    enum : int { kLateUnresolved = 0, kLateResolving = 1, kLateResolved = 2 };
    bool beginLateResolution() const {
        int expected = kLateUnresolved;
        return lateState_.compare_exchange_strong(expected, kLateResolving,
                                                  std::memory_order_acq_rel);
    }
    void finishLateResolution(bool resolved) const {
        lateState_.store(resolved ? kLateResolved : kLateUnresolved, std::memory_order_release);
    }
    int lateState() const { return lateState_.load(std::memory_order_acquire); }
    bool lateResolved() const { return lateState() == kLateResolved; }
    // Rewrites the opcode word at byte offset `opPos` (a PUSH_LATE_VAR or
    // STORE_LATE_VAR found by decoding the module) into `op`, keeping its
    // operand: same size, so no jump moves. Only by the resolver (above).
    void resolveLateOp(size_t opPos, Op op) const {
        const_cast<std::vector<uint8_t>&>(bytes_)[opPos] = static_cast<uint8_t>(op);
    }

    // sub-modules
    size_t              addBlockModule(std::unique_ptr<BytecodeModule> b);
    // Reserves a sub-module index whose module is supplied later
    // (replaceBlockModule): the de-optimised copies of inlined blocks are
    // compiled after the code that refers to them.
    size_t              reserveBlockModule() { return addBlockModule(std::make_unique<BytecodeModule>()); }
    void                replaceBlockModule(size_t i, std::unique_ptr<BytecodeModule> b) {
        if (b) b->sourceName_ = sourceName_;
        blocks_.at(i) = std::move(b);
    }
    const BytecodeModule& block(size_t i) const { return *blocks_[i]; }
    size_t              numBlocks() const { return blocks_.size(); }

    // block metadata
    void setArgCount(int n) { argCount_ = n; }
    int  argCount() const   { return argCount_; }

    // BL-1: the name of the class whose method body this module compiles.
    // Empty for the top-level module and for plain blocks. The engine uses
    // it to resolve `super` sends: a `super foo` inside a method defined on
    // class C must start method lookup at C's parent, not at the receiver's
    // own class. Set by the compiler's MethodDecl emission.
    void setDefiningClass(const std::string& s) { definingClass_ = s; }
    const std::string& definingClass() const { return definingClass_; }

    // The source line of a method's header (`Account class >> number:
    // owner:`), set by the compiler on a method body; an error about the
    // method as a whole, reported when it is installed, names it. Falls back
    // to the line of the body's first instruction when none was recorded.
    void setHeaderLine(int line) { headerLine_ = line; }
    int  methodLine() const { return headerLine_ > 0 ? headerLine_ : lineForPc(0); }

    // The identity of that class: the `__class_id__` the class object carries,
    // stamped on this module and its blocks when the method is installed
    // (`__installMethod:as:`). 0 until then. `super` finds the defining class
    // on the receiver's chain by this id, so two classes that share a name
    // (a subclass of an imported class, given the same name) stay distinct.
    void setDefiningClassId(std::int64_t id) const {
        definingClassId_.store(id, std::memory_order_release);
        for (auto& b : blocks_) b->setDefiningClassId(id);
    }
    std::int64_t definingClassId() const {
        return definingClassId_.load(std::memory_order_acquire);
    }

    // Call-form method signature. Populated by the compiler when this module
    // is the body of a `Class >> name(pos, named=default)` declaration. The
    // dispatcher reads these to adapt a SEND_CALL site to the declared
    // shape (arity-check + sentinel-fill for omitted named args).
    //
    //   callPosArity        -- declared positional arity (number of params
    //                          before the named block; zero is legal).
    //   callNamedKeys       -- declared named-arg keys, sorted alphabetically.
    //                          Length defines the named arity.
    //   isCallForm          -- true exactly when this module is a call-form
    //                          method body. False for plain MethodDecl,
    //                          block bodies, and module bodies — they keep
    //                          today's keyword/unary dispatch.
    void setCallFormSignature(int posArity,
                              std::vector<std::string> sortedNamedKeys) {
        isCallForm_     = true;
        callPosArity_   = posArity;
        callNamedKeys_  = std::move(sortedNamedKeys);
    }
    bool isCallForm()        const { return isCallForm_; }
    int  callPosArity()      const { return callPosArity_; }
    const std::vector<std::string>& callNamedKeys() const { return callNamedKeys_; }

    // Parsed form of a SEND_CALL operand. The operand names a Symbol constant
    // whose text follows the mangling `<name>#<nPos>[#<key1>#<key2>...]`. The
    // engine parses it once into (interned name, nPos, sorted-key vector) and
    // publishes the result on the module (see the cache notes above), so later
    // passes through the same send site skip the string split entirely.
    // Immutable once published.
    struct CallDescriptor {
        const proto::ProtoString* name = nullptr;
        int nPos = 0;
        std::vector<const proto::ProtoString*> sortedKeys;
        // Original mangle text, used to enrich `doesNotUnderstand:` messages.
        std::string mangled;
    };
    // The published descriptor for constant `constIdx`, or nullptr when no
    // thread has published one yet.
    const CallDescriptor* callDescriptor(size_t constIdx) const {
        const ConstCache* c = constCache_.load(std::memory_order_acquire);
        return (c && constIdx < c->size)
                   ? c->entries[constIdx].callDesc.load(std::memory_order_acquire)
                   : nullptr;
    }
    // Publishes `desc` for constant `constIdx` unless a descriptor is already
    // published, and returns the published descriptor: `desc` itself, or the
    // one that won the race (in which case `desc` is destroyed). Never null.
    // The module owns published descriptors.
    const CallDescriptor* publishCallDescriptor(
        size_t constIdx, std::unique_ptr<CallDescriptor> desc) const;

    // F8-1 / BL-2: source-line mapping. instrLines_ holds one line entry per
    // emitted 2-byte word; instrStartPc_ holds the byte offset of each word.
    // For a fixed-width module (no EXTEND prefixes) instrStartPc_[i] == i*2,
    // so pc/2 indexing still holds; once wide operands appear the byte offset
    // is no longer i*2 and lineForPc must look pc up by its real start.
    //
    // The F8-1 API is unchanged: lineForPc(pc) -> line, firstPcForLine(line)
    // -> lowest breakable pc. Only the indexing scheme behind them changed.
    int lineForPc(size_t pc) const {
        // Fast path: an instruction word starts exactly at `pc`.
        for (size_t i = 0; i < instrStartPc_.size(); ++i) {
            if (instrStartPc_[i] == pc) return instrLines_[i];
        }
        // Slow path: `pc` lands inside a word (defensive — callers always
        // pass instruction-aligned pcs). Return the line of the word that
        // contains it.
        int last = 0;
        for (size_t i = 0; i < instrStartPc_.size(); ++i) {
            if (instrStartPc_[i] <= pc) last = instrLines_[i];
            else break;
        }
        return (pc < bytes_.size()) ? last : 0;
    }
    // Lowest pc whose instruction maps to `line`. Returns SIZE_MAX when no
    // instruction maps to that line (used for breakpoint resolution).
    size_t firstPcForLine(int line) const {
        for (size_t i = 0; i < instrLines_.size(); ++i) {
            if (instrLines_[i] == line) return instrStartPc_[i];
        }
        return SIZE_MAX;
    }
    const std::vector<int>& instrLines() const { return instrLines_; }
    // BL-2: byte offset of each instruction word, parallel to instrLines_.
    const std::vector<size_t>& instrStartPc() const { return instrStartPc_; }

    // F8-4: local-slot names. The compiler addresses locals by slot index;
    // the bytecode itself carries no names. To let the DAP Variables panel
    // show real identifiers (`count`, `x`, `self`, ...) the compiler records
    // the declared name for each slot here, parallel to the slot index. Slot
    // i's name is localNames_[i]; an out-of-range slot (or a name never
    // recorded) yields an empty string and the caller falls back to "slot N".
    void setLocalNames(std::vector<std::string> names) {
        localNames_ = std::move(names);
    }
    const std::string& localName(size_t slot) const {
        static const std::string kEmpty;
        return (slot < localNames_.size()) ? localNames_[slot] : kEmpty;
    }
    const std::vector<std::string>& localNames() const { return localNames_; }
    // A slot that holds a user's variable under a compiler name over a pc
    // range only: the counter of an inlined `to:do:` is the block argument
    // `i` from the loop test to the loop exit. The debugger shows it by that
    // name there.
    struct ScopedLocal {
        size_t      slot;
        std::string name;
        size_t      fromPc, toPc;     // [fromPc, toPc)
    };
    void addScopedLocal(size_t slot, std::string name, size_t fromPc, size_t toPc) {
        scopedLocals_.push_back({slot, std::move(name), fromPc, toPc});
    }
    const std::vector<ScopedLocal>& scopedLocals() const { return scopedLocals_; }

    // F8-4: an optional human label for this module (method selector, block,
    // or "<module>"). Used as the stack-frame name in the DAP call stack.
    const std::string& debugName() const { return debugName_; }
    void setDebugName(const std::string& s) { debugName_ = s; }

    // F8-1: source file path/name this module was compiled from. Set
    // recursively so that already-attached sub-blocks inherit the name.
    const std::string& sourceName() const { return sourceName_; }
    void setSourceName(const std::string& s) {
        sourceName_ = s;
        for (auto& b : blocks_) {
            if (b) b->setSourceName(s);
        }
    }

private:
    // One entry per constant; see the cache notes above.
    struct ConstCacheEntry {
        std::atomic<const proto::ProtoString*> sym{nullptr};
        std::atomic<const proto::ProtoString*> ivSym{nullptr};
        std::atomic<const CallDescriptor*>     callDesc{nullptr};
    };
    // A fixed-size table of entries. Owns the descriptors published into it
    // and the older (smaller) table it replaced, if any.
    struct ConstCache {
        ConstCache(size_t n, ConstCache* olderTable)
            : size(n), entries(new ConstCacheEntry[n]), older(olderTable) {}
        ~ConstCache();
        ConstCache(const ConstCache&) = delete;
        ConstCache& operator=(const ConstCache&) = delete;

        const size_t                       size;
        std::unique_ptr<ConstCacheEntry[]> entries;
        ConstCache*                        older;
    };

    // Returns the published table, publishing one first if there is none or
    // the published one does not cover constant `i`.
    const ConstCache& constCacheFor(size_t i) const;
    const proto::ProtoString* constSymSlow(proto::ProtoContext* ctx, size_t i) const;
    const proto::ProtoString* ivSymbolSlow(proto::ProtoContext* ctx, size_t i) const;

    std::vector<uint8_t>                bytes_;
    std::vector<int>                    instrLines_;   // F8-1: line per word
    std::vector<size_t>                 instrStartPc_; // BL-2: byte start per word
    std::string                         sourceName_;  // F8-1: source file path
    std::vector<std::string>            localNames_;  // F8-4: name per local slot
    std::vector<ScopedLocal>            scopedLocals_;
    std::string                         debugName_;   // F8-4: human label
    std::vector<Const>                  consts_;
    std::vector<InstVarGroupEntry>      groupEntries_;  // IVAR_GROUP operands
    std::vector<DeoptEntry>             deoptEntries_;  // DEOPT_ENTER/EXIT operands
    std::vector<SealEntry>              sealEntries_;   // SEAL_CAPTURED operands
    bool                                hasLateBinding_ = false;   // S37
    bool                                isDeoptCopy_ = false;
    bool                                isPrebirth_ = false;          // explicit state II
    std::vector<std::string>            prebirthFields_;
    size_t                              prebirthEpilogue_ = 0;
    std::vector<size_t>                 prebirthExits_;
    bool                                lateReadsGlobal_ = false;
    std::vector<std::string>            lateMethodNames_;
    mutable std::atomic<int>            lateState_{0};   // kLate*
    // The `__bc_ptr__` cell of the closures over this module (BlockCode.h),
    // for the first runtime that creates one: published once with a
    // compare-and-swap and never replaced, so a reader can never see a freed
    // entry; freed with the module.
    struct CodeRef {
        std::uint64_t              runtimeSerial;
        const proto::ProtoObject*  cell;
    };
    mutable std::atomic<const CodeRef*> codeRef_{nullptr};
    mutable std::atomic<bool>           runtimeOwned_{false};
    // Per-constant runtime caches (constSym / ivSymbol / callDescriptor).
    // Null until first use. Holds perennial interned ProtoStrings, valid for
    // the runtime's ProtoSpace (one runtime per process).
    mutable std::atomic<ConstCache*>    constCache_{nullptr};
    std::unordered_map<std::string, size_t> symbolIndex_;
    std::vector<std::unique_ptr<BytecodeModule>> blocks_;
    int argCount_ = 0;
    std::string definingClass_;   // BL-1: class owning this method body
    int headerLine_ = 0;          // a method body's header line (0: none)
    mutable std::atomic<std::int64_t> definingClassId_{0};  // its __class_id__
    // Call-form signature (populated by the compiler for call-form bodies).
    bool isCallForm_   = false;
    int  callPosArity_ = 0;
    std::vector<std::string> callNamedKeys_;  // sorted alphabetically

public:
    // 2026-05-24 perf: localCount is a static property of the bytecode
    // (= max PUSH_LOCAL/STORE_LOCAL slot index + 1). The engine used to
    // recompute it from a full bytecode scan on every pushFrame —
    // measured at 3.58 % of fib CPU because fib(25) does ~150K method
    // calls, each scanning a ~30-byte method. Lazy-cache it here on
    // first request; bytecode is immutable after compilation so the
    // cached value never invalidates.
    unsigned int cachedLocalCount(unsigned int argc) const {
        const uint64_t cached = localCountCache_.load(std::memory_order_acquire);
        if (cached != kNoLocalCount && static_cast<unsigned int>(cached >> 32) == argc)
            return static_cast<unsigned int>(cached);
        return computeLocalCount(argc);
    }

    // What a body does when it only answers a value that needs no frame:
    // `^ self` (and an empty method), `^ argument`, `^ instVar`, `^ nil`,
    // `^ true`, `^ false`. The engine answers such a method without pushing a
    // frame -- the "quick methods" of the Smalltalk-80 virtual machine. The
    // method is still looked up on every send. Computed once, cached.
    //
    // New is the standard constructor, Object class >> new or a copy of it:
    // `instance := self basicNew. instance initialize. ^ instance`. `arg` is
    // the local that holds the instance; the code is the eight instructions
    // of computeQuickBody. It may still need its frame (see the engine).
    enum class Quick : std::uint8_t { Unknown, None, Self, Local, InstVar, Nil, True, False, New };
    static constexpr std::size_t kNewBasicNewConst   = 1 * kInstrSize + 1;  // offsets in the code of a
    static constexpr std::size_t kNewInitializeConst = 4 * kInstrSize + 1;  // New body: the selectors,
    static constexpr std::size_t kNewInitializePc    = 4 * kInstrSize;      // and the send of initialize
    struct QuickBody { Quick kind; unsigned int arg; };
    QuickBody quickBody() const {
        const std::uint32_t c = quickCache_.load(std::memory_order_relaxed);
        if (c != 0) return { static_cast<Quick>(c & 0xff), c >> 8 };
        return computeQuickBody();
    }

    // Whether the body can return from, or create a block that inherits, its
    // home activation. A block without it needs no `__home_frame__` lookup.
    bool usesHome() const {
        const std::uint8_t c = usesHomeCache_.load(std::memory_order_relaxed);
        return c != 0 ? c == 2 : computeUsesHome();
    }

    // The deepest the operand stack gets while the module's code runs, from
    // the stack effect of each instruction: a send pops its receiver and
    // arguments and pushes one result, MAKE_ARRAY n pops n values, a write
    // group keeps its values until IVAR_GROUP_END, and a forward jump
    // carries its depth to its target. The engine sizes each frame's operand
    // stack from it, so an expression may nest as deeply as the source
    // writes it. Lazily computed, cached.
    unsigned int cachedMaxOperandDepth() const {
        const int cached = maxOperandDepthCache_.load(std::memory_order_acquire);
        return cached >= 0 ? static_cast<unsigned int>(cached) : computeMaxOperandDepth();
    }

    // The operand-stack capacity of a frame running this module: the depth
    // above, floored at kMinOperandStack slots, the fixed size frames had
    // before the depth was computed (a floor, so that no code that ran then
    // has less room now).
    static constexpr unsigned int kMinOperandStack = 48;
    unsigned int operandStackCapacity() const {
        const unsigned int d = cachedMaxOperandDepth();
        return d > kMinOperandStack ? d : kMinOperandStack;
    }

    // The arguments a send instruction pops besides its receiver: none for
    // SEND_UNARY, one for SEND_BINARY, one per colon for SEND_KEYWORD, the
    // positional plus named count of a SEND_CALL's mangled selector, and for
    // SEND_SUPER one per colon or one for a binary selector (`super + x`).
    static unsigned int sendArgCount(Op op, const std::string& selector);

private:
    unsigned int computeLocalCount(unsigned int argc) const;   // fills the cache
    QuickBody    computeQuickBody() const;                     // fills the cache
    bool         computeUsesHome() const;                      // fills the cache
    mutable std::atomic<std::uint32_t> quickCache_{0};         // kind | arg << 8; 0: not computed
    mutable std::atomic<std::uint8_t>  usesHomeCache_{0};      // 0: not computed, 1: no, 2: yes
    mutable std::atomic<int> maxOperandDepthCache_{-1};
    unsigned int computeMaxOperandDepth() const;   // fills the cache
    // `(argc << 32) | localCount`, or kNoLocalCount when not yet computed.
    // argc is folded into the cache key because `computeLocalCount` returns
    // max(argc, maxSlot+1) — different argc values for the same module body
    // would yield different counts (in practice argc is always the module's
    // declared argCount so this is just a safety check). One atomic word, so
    // a concurrent first call never reads a count paired with another argc.
    static constexpr uint64_t kNoLocalCount = UINT64_MAX;
    mutable std::atomic<uint64_t> localCountCache_{kNoLocalCount};
};

} // namespace protoST
