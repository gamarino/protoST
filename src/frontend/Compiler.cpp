#include "Compiler.h"

#include <algorithm>
#include <cassert>
#include <cctype>
#include <cstdlib>
#include <mutex>
#include <unordered_map>

namespace protoST {
using namespace ast;

namespace {

// Is `n` a send (or cascade) whose receiver is `super`?
bool isSuperReceiver(const Node& n) {
    return !n.children.empty() && n.children[0] && n.children[0]->kind == NodeKind::Super;
}

// Every class compiled in this process, by name: the kernel's, imported
// modules' and scripts'. A module compiled later reads it, so the instance
// variables of a superclass declared elsewhere are known (a subclass of
// IOStream reads `fd`). Compilation can run on several threads (an import
// from an actor), hence the mutex.
std::mutex g_classRegistryMutex;
std::unordered_map<std::string, Compiler::ClassInfo>& classRegistry() {
    static std::unordered_map<std::string, Compiler::ClassInfo> registry;
    return registry;
}

// S37: whether every class on `className`'s chain -- its superclasses and
// mixins -- is known here, so the instance and class variables its methods
// can name are all known at compile time. A class missing from `classes`
// (built by the `subclass:` message, or imported by a module that has not run
// yet) makes the chain unknown; a chain ends at a class with no superclass
// name (a class the runtime builds in C++, publishNativeClasses).
static bool chainFullyKnown(
        const std::unordered_map<std::string, Compiler::ClassInfo>& classes,
        const std::string& className, std::unordered_set<std::string>& seen) {
    std::string cur = className;
    while (!cur.empty()) {
        if (!seen.insert(cur).second) return true;   // already checked
        auto it = classes.find(cur);
        if (it == classes.end()) return false;
        if (it->second.mixinsUnknown) return false;
        for (const auto& mixin : it->second.mixinNames)
            if (!chainFullyKnown(classes, mixin, seen)) return false;
        cur = it->second.superclassName;
    }
    return true;
}

static bool chainFullyKnown(
        const std::unordered_map<std::string, Compiler::ClassInfo>& classes,
        const std::string& className) {
    std::unordered_set<std::string> seen;
    return chainFullyKnown(classes, className, seen);
}

// The instance variables visible in a method of `className`: its own and every
// superclass's declared in this module, root first. A subclass method reads and
// writes an inherited instance variable like its own (they share the object's
// `_iv_<name>` attribute).
// The instance variables a method of `className` sees, inherited ones first:
// the instance side's, or for a class-side method the class-instance
// variables.
static std::vector<std::string> instVarsThroughChain(
        const std::unordered_map<std::string, Compiler::ClassInfo>& classes,
        const std::string& className, bool classSide = false) {
    std::vector<std::string> chain;
    std::unordered_set<std::string> seenClasses;
    std::vector<const Compiler::ClassInfo*> infos;
    std::string cur = className;
    while (!cur.empty() && !seenClasses.count(cur)) {
        seenClasses.insert(cur);
        auto it = classes.find(cur);
        if (it == classes.end()) break;
        infos.push_back(&it->second);
        cur = it->second.superclassName;
    }
    std::unordered_set<std::string> seenNames;
    for (auto i = infos.rbegin(); i != infos.rend(); ++i) {
        for (const auto& iv : classSide ? (*i)->classInstVarNames : (*i)->instVarNames)
            if (seenNames.insert(iv).second) chain.push_back(iv);
        // A mixin's instance variables live on the same object.
        for (const auto& mixin : (*i)->mixinNames) {
            if (mixin == className) continue;
            for (const auto& iv : instVarsThroughChain(classes, mixin, classSide))
                if (seenNames.insert(iv).second) chain.push_back(iv);
        }
    }
    return chain;
}

// The fields the pre-birth initialize of `className` receives (spec §5.3,
// addendum A2): per value class of its chain, root first, its non-derived
// fields then its derived ones. Empty when `className` is not a value class
// in view. The walk stops at a class it does not know, at a superclass that is
// not a value class, and after a class whose superclass is an expression
// (mixinsUnknown): the fields of the part it cannot see are missing, and the
// install-time check (V9) refuses an initializer whose fields are not its
// class's.
static std::vector<std::string> prebirthLayoutOf(
        const std::unordered_map<std::string, Compiler::ClassInfo>& classes,
        const std::string& className) {
    std::vector<const Compiler::ClassInfo*> chain;
    std::unordered_set<std::string> seen;
    for (std::string cur = className; !cur.empty() && seen.insert(cur).second;) {
        auto it = classes.find(cur);
        if (it == classes.end() || !it->second.isValue) break;
        chain.push_back(&it->second);
        if (it->second.mixinsUnknown) break;
        cur = it->second.superclassName;
    }
    std::vector<std::string> layout;
    for (auto k = chain.rbegin(); k != chain.rend(); ++k) {
        layout.insert(layout.end(), (*k)->valueFields.begin(), (*k)->valueFields.end());
        layout.insert(layout.end(), (*k)->valueDerived.begin(), (*k)->valueDerived.end());
    }
    return layout;
}

// Whether the MethodDecl `n` is the pre-birth initialize of a value class in
// view: instance side, unary `initialize`, its class declared with
// valueSubclass:.
static bool isPrebirthInitializeDecl(
        const std::unordered_map<std::string, Compiler::ClassInfo>& classes, const Node& n) {
    if (n.kind != NodeKind::MethodDecl || n.boolFlag || n.stringList.empty()
        || n.stringList[0] != "initialize" || n.intValue != 0)
        return false;
    auto it = classes.find(n.text);
    return it != classes.end() && it->second.isValue;
}

// One walker per scope (module, method, or block). Accumulates:
//   - declared: names introduced in THIS scope (module-level assignments,
//               method args/locals, block args/locals)
//   - directRefs: identifier references that occur directly in this scope's
//                 statements (not recursing into nested blocks)
//   - innerNeeds: union of free variables (referencedHere - declaredThere) of
//                 each immediately-nested Block. These are the names inner
//                 blocks expect to find in some enclosing scope. The subset
//                 of declared ∩ innerNeeds is what this scope must keep in
//                 its captured dict.
struct ScopeWalker {
    std::unordered_set<std::string> declared;
    std::unordered_set<std::string> directRefs;
    std::unordered_set<std::string> innerNeeds;
    // True if this scope is a Block. In Smalltalk a block does NOT introduce
    // new bindings through assignment — only through its argument list and
    // its `| ... |` temps. So inside a block, the LHS of `:=` is a *reference*
    // to a name owned by some enclosing scope, not a declaration. At module
    // and method scope, by contrast, first-seen assignment is the declaration
    // site (preserves pre-F3-C5 semantics for top-level temps).
    bool isBlock = false;
    // D22: instance-variable names of the enclosing method's class — minus any
    // method temp/arg that shadows one. nullptr at module scope (no instance
    // variables exist there). Threaded unchanged into every nested block
    // scope. An instance variable is owned by `self`, not by any lexical
    // scope: it is accessed through PUSH_INSTVAR / STORE_INSTVAR and must
    // never enter the closure-capture machinery. Excluding it from freeVarsOf
    // keeps it out of every enclosing scope's innerNeeds, hence out of every
    // captured set — so a method that both assigns an instance variable and
    // references it from a nested block no longer boxes the variable into an
    // (uninitialised) closure dict.
    const std::unordered_set<std::string>* instVars = nullptr;
    // S37: a method of a class whose chain is not fully known. An assignment
    // in it declares nothing (a method's temporaries are its `| t |` list): a
    // name it assigns that is not a temporary or an argument is an instance
    // or class variable resolved when the method is installed, so it is a
    // reference, never a captured binding of the method.
    bool lateNames = false;
};

using ClassMap = std::unordered_map<std::string, Compiler::ClassInfo>;

// Set while analysing a de-optimised copy of an inlined block
// (Compiler::compileDeoptBlock): nothing in it is inlined.
thread_local bool t_analyseWithoutInlining = false;

// Forward declarations.
void walkNode(const Node& n, ScopeWalker& cur,
              Compiler::ScopeAnalysis& out, const Node* scopeKey,
              const ClassMap* classes);
void walkBlockBody(const Node& blockNode, ScopeWalker& blockScope,
                   Compiler::ScopeAnalysis& out, const ClassMap* classes);

// Compute the free variables a scope exposes to its parent:
//   (directRefs ∪ innerNeeds) − declared − instanceVariables.
// D22: an instance variable is excluded — it is not a free variable of any
// lexical scope, it belongs to `self`. Dropping it here stops it bubbling
// into an enclosing scope's innerNeeds and therefore into a captured set.
std::unordered_set<std::string> freeVarsOf(const ScopeWalker& sw) {
    std::unordered_set<std::string> out;
    out.reserve(sw.directRefs.size() + sw.innerNeeds.size());
    auto consider = [&](const std::string& r) {
        if (sw.declared.count(r) != 0) return;
        if (sw.instVars && sw.instVars->count(r) != 0) return;
        out.insert(r);
    };
    for (const auto& r : sw.directRefs)  consider(r);
    for (const auto& r : sw.innerNeeds)  consider(r);
    return out;
}

// The free variables of an inlined block, split by who needs them. A name
// the body uses directly belongs to the enclosing scope as if written there;
// a name a real block nested in the body needs still has to be captured.
struct InlinedFree {
    std::unordered_set<std::string> direct;
    std::unordered_set<std::string> inner;
};

// Compute the captured set of a scope:
//   declared ∩ innerNeeds. These are this scope's bindings that some inner
//   block referenced and that therefore must live in the captured dict.
std::unordered_set<std::string> capturedOf(const ScopeWalker& sw) {
    std::unordered_set<std::string> out;
    for (const auto& n : sw.declared) {
        if (sw.innerNeeds.count(n) != 0) out.insert(n);
    }
    return out;
}

// Walk a Block node as a scope of its own and record its captured set.
// Returns the block's free variables; with `split`, also reports them split
// into the ones its body uses directly and the ones nested blocks need (for
// a block the compiler inlines, see the KeywordSend case of walkNode).
std::unordered_set<std::string> walkBlockScope(const Node& n, const ScopeWalker& cur,
                                               Compiler::ScopeAnalysis& out,
                                               const ClassMap* classes,
                                               InlinedFree* split = nullptr) {
    ScopeWalker blockScope;
    blockScope.isBlock = true;
    // D22: a block sees the enclosing method's instance variables —
    // thread the set through so an ivar referenced inside the block
    // is excluded from the block's free vars. A block parameter or
    // temporary that reuses an ivar's name hides it in this subtree.
    blockScope.instVars = cur.instVars;
    std::unordered_set<std::string> visibleIvars;
    if (cur.instVars) {
        for (const auto& name : n.stringList) {
            if (!cur.instVars->count(name)) continue;
            if (blockScope.instVars == cur.instVars) {
                visibleIvars = *cur.instVars;
                blockScope.instVars = &visibleIvars;
            }
            visibleIvars.erase(name);
        }
    }
    // n.stringList holds: nArgs args followed by locals.
    for (const auto& name : n.stringList) {
        blockScope.declared.insert(name);
    }
    walkBlockBody(n, blockScope, out, classes);
    // Record this block's captured set under its node pointer.
    out.capturedByScope[&n] = capturedOf(blockScope);
    if (split) {
        auto free = [&](const std::string& r) {
            return blockScope.declared.count(r) == 0
                && !(blockScope.instVars && blockScope.instVars->count(r) != 0);
        };
        for (const auto& r : blockScope.directRefs) if (free(r)) split->direct.insert(r);
        for (const auto& r : blockScope.innerNeeds) if (free(r)) split->inner.insert(r);
    }
    return freeVarsOf(blockScope);
}

// Walk a single AST node, updating the current scope walker. When a nested
// Block is encountered, a fresh ScopeWalker is opened, the block body is
// processed, and the block's free vars are added to the parent's innerNeeds.
// MethodDecl is treated as a scope boundary as well — inner blocks of a
// method capture from the method's scope, not from the module's.
void walkNode(const Node& n, ScopeWalker& cur,
              Compiler::ScopeAnalysis& out, const Node* /*scopeKey*/,
              const ClassMap* classes) {
    switch (n.kind) {
        case NodeKind::Identifier:
            // Self/Super/ThisContext are separate NodeKinds and never reach here.
            if (!n.text.empty()) cur.directRefs.insert(n.text);
            return;

        case NodeKind::Self:
        case NodeKind::Super:
        case NodeKind::ThisContext:
            // Pseudo-variables; not regular identifier references.
            return;

        case NodeKind::Assignment: {
            // The LHS is treated differently depending on scope kind:
            //   * Module / method scope: assignment IS the declaration site
            //     (Smalltalk doesn't require a `|...|` pipe at module level).
            //   * Block scope: an assignment is *not* a declaration — it
            //     refers to a name owned by some enclosing scope. We record
            //     it as a direct reference so it bubbles up as a free var
            //     and lands in an outer scope's captured dict (F3-C5).
            if (!n.text.empty()) {
                if (cur.isBlock || cur.lateNames) cur.directRefs.insert(n.text);
                else                              cur.declared.insert(n.text);
            }
            if (!n.children.empty()) walkNode(*n.children[0], cur, out, nullptr, classes);
            return;
        }

        case NodeKind::Block: {
            // Bubble the block's free vars up to the enclosing scope's innerNeeds.
            for (const auto& f : walkBlockScope(n, cur, out, classes))
                cur.innerNeeds.insert(f);
            return;
        }

        case NodeKind::KeywordSend: {
            // A control send the compiler inlines: its block arguments are
            // not closures, their bodies run in the enclosing scope.
            const Compiler::InlineShape shape = t_analyseWithoutInlining
                ? Compiler::InlineShape::None : Compiler::inlineShapeOf(n);
            if (shape == Compiler::InlineShape::None) {
                for (const auto& child : n.children)
                    if (child) walkNode(*child, cur, out, nullptr, classes);
                return;
            }
            // Only whileTrue: / whileFalse: inline their receiver block; the
            // receiver of the other shapes is an ordinary expression, so a
            // block literal there (`[ x ] and: [ ... ]`) is a real closure
            // and its free variables are captured.
            const bool receiverInlined = shape == Compiler::InlineShape::WhileTrue;
            std::vector<InlinedFree> blocks;
            for (size_t i = 0; i < n.children.size(); ++i) {
                const auto& child = n.children[i];
                if (child->kind != NodeKind::Block || (i == 0 && !receiverInlined)) {
                    walkNode(*child, cur, out, nullptr, classes);
                    continue;
                }
                InlinedFree f;
                walkBlockScope(*child, cur, out, classes, &f);
                blocks.push_back(std::move(f));
            }
            // The send keeps its real blocks when an inner block captures an
            // argument or a temporary of one of them (a to:do: loop variable,
            // an ifNotNil: argument, a `| t |`): each evaluation of the block
            // then needs a binding of its own, which only a real block's
            // activation gives (its captured dictionary).
            bool inlined = true;
            for (size_t i = 0; i < n.children.size(); ++i) {
                const Node& blk = *n.children[i];
                if (blk.kind != NodeKind::Block || (i == 0 && !receiverInlined)) continue;
                const auto& cap = out.capturedByScope[&blk];
                for (const auto& name : blk.stringList)
                    if (cap.count(name) != 0) inlined = false;
            }
            for (auto& f : blocks) {
                if (inlined) {
                    cur.directRefs.insert(f.direct.begin(), f.direct.end());
                    cur.innerNeeds.insert(f.inner.begin(), f.inner.end());
                } else {
                    cur.innerNeeds.insert(f.direct.begin(), f.direct.end());
                    cur.innerNeeds.insert(f.inner.begin(), f.inner.end());
                }
            }
            if (inlined) out.inlinedSends.insert(&n);
            return;
        }

        case NodeKind::Cascade: {
            // A cascade's partial sends are emitted as plain sends (no
            // inlining), so their block arguments are real blocks.
            if (!n.children.empty() && n.children[0])
                walkNode(*n.children[0], cur, out, nullptr, classes);
            for (size_t i = 1; i < n.children.size(); ++i) {
                if (!n.children[i]) continue;
                for (const auto& arg : n.children[i]->children)
                    if (arg) walkNode(*arg, cur, out, nullptr, classes);
            }
            return;
        }

        case NodeKind::MethodDecl: {
            // A method is a scope boundary; treat like a block for analysis
            // purposes, but it does NOT bubble free vars up to the module.
            // n.stringList[0] = selector (skip); the rest are args+locals.
            ScopeWalker methodScope;
            for (size_t i = 1; i < n.stringList.size(); ++i) {
                methodScope.declared.insert(n.stringList[i]);
            }
            // D22: the instance variables visible in this method body — the
            // declaring class's instance variables, minus any method temp/arg
            // that shadows one (within the method that name is a local). The
            // set is local to this case but is walked entirely before it goes
            // out of scope, so every nested block's `instVars` pointer into it
            // stays valid for the whole MethodDecl subtree.
            std::unordered_set<std::string> ivarSet;
            if (classes) {
                auto cit = classes->find(n.text);
                if (cit != classes->end()) {
                    for (const auto& iv : instVarsThroughChain(*classes, n.text, n.boolFlag)) {
                        ivarSet.insert(iv);
                    }
                    // Class vars are reached through the same `_iv_<name>`
                    // attribute key (resolved on the class via chain walk)
                    // and so behave like inst vars for free-var analysis —
                    // referencing one from an inner block is NOT a capture.
                    // They inherit through the user-declared class chain.
                    std::unordered_set<std::string> seen;
                    std::string cur = n.text;
                    while (!cur.empty() && !seen.count(cur)) {
                        seen.insert(cur);
                        auto cit2 = classes->find(cur);
                        if (cit2 == classes->end()) break;
                        for (const auto& cv : cit2->second.classVarNames) {
                            ivarSet.insert(cv);
                        }
                        cur = cit2->second.superclassName;
                    }
                }
            }
            for (size_t i = 1; i < n.stringList.size(); ++i) {
                ivarSet.erase(n.stringList[i]);  // a method-local shadows it
            }
            // Explicit state II: the pre-birth initialize of a value class
            // binds its fields as temporaries of the method
            // (compilePrebirthInitialize), so a block that uses one captures
            // it like any temporary.
            if (classes && isPrebirthInitializeDecl(*classes, n)) {
                for (const auto& f : prebirthLayoutOf(*classes, n.text)) {
                    methodScope.declared.insert(f);
                    ivarSet.erase(f);
                }
            }
            methodScope.instVars = &ivarSet;
            methodScope.lateNames = classes && !chainFullyKnown(*classes, n.text);
            for (const auto& child : n.children) {
                walkNode(*child, methodScope, out, &n, classes);
            }
            out.capturedByScope[&n] = capturedOf(methodScope);
            // Intentionally do not propagate to cur — method bodies aren't
            // executed inline at module scope.
            return;
        }

        case NodeKind::CallMethodDecl: {
            // Same scope-boundary treatment as MethodDecl, with the
            // call-form layout: stringList[0]=name, then positional params,
            // then sorted named params, then user locals. children[0..nNamed)
            // are default expressions; children[nNamed..] are body statements.
            // Both default expressions and the body share the method's
            // locals/instVars scope.
            ScopeWalker methodScope;
            for (size_t i = 1; i < n.stringList.size(); ++i) {
                methodScope.declared.insert(n.stringList[i]);
            }
            std::unordered_set<std::string> ivarSet;
            if (classes) {
                auto cit = classes->find(n.text);
                if (cit != classes->end()) {
                    for (const auto& iv : instVarsThroughChain(*classes, n.text, n.boolFlag)) {
                        ivarSet.insert(iv);
                    }
                    for (const auto& cv : cit->second.classVarNames) {
                        ivarSet.insert(cv);
                    }
                }
            }
            for (size_t i = 1; i < n.stringList.size(); ++i) {
                ivarSet.erase(n.stringList[i]);
            }
            methodScope.instVars = &ivarSet;
            methodScope.lateNames = classes && !chainFullyKnown(*classes, n.text);
            for (const auto& child : n.children) {
                if (child) walkNode(*child, methodScope, out, &n, classes);
            }
            out.capturedByScope[&n] = capturedOf(methodScope);
            return;
        }

        default:
            // Generic compound node — recurse into children. Also walk any
            // stringList? No: stringList is structural (selector, var names),
            // not expressions, so children alone are correct here.
            for (const auto& child : n.children) {
                if (child) walkNode(*child, cur, out, nullptr, classes);
            }
            return;
    }
}

void walkBlockBody(const Node& blockNode, ScopeWalker& blockScope,
                   Compiler::ScopeAnalysis& out, const ClassMap* classes) {
    for (const auto& child : blockNode.children) {
        if (child) walkNode(*child, blockScope, out, &blockNode, classes);
    }
}

// ---------------------------------------------------------------------------
// Explicit state II (addendum §5.2, C1): sealed closure environments.
//
// A scope's captured environment can be one immutable object, built once per
// activation right before the first block that needs it, when no assignment
// to any of its names can run after that block exists. The check below is
// conservative: whatever it cannot prove keeps today's mutable environment.
// It walks the scope's code in emission order (children in order, which is
// the order the compiler emits them), with the inlined sends exactly as the
// analysis above decided them (inlinedSends).

// Whether `n` names one of `names` (a read or an assignment) at any depth.
// A nested declaration of the same name (shadowing) is ignored, which only
// ever answers yes more often.
bool namesAny(const Node& n, const std::unordered_set<std::string>& names) {
    if ((n.kind == NodeKind::Identifier || n.kind == NodeKind::Assignment)
        && names.count(n.text) != 0)
        return true;
    for (const auto& c : n.children)
        if (c && namesAny(*c, names)) return true;
    return false;
}

// Whether child `i` of the inlined send `send` is one of its inlined block
// bodies (as walkNode and the emission treat them): every block argument, and
// the receiver block of whileTrue: / whileFalse:; for to:do: only the body
// (its bounds are ordinary expressions).
bool isInlinedBody(const Node& send, std::size_t i) {
    const Node* c = send.children[i].get();
    if (!c || c->kind != NodeKind::Block) return false;
    switch (Compiler::inlineShapeOf(send)) {
        case Compiler::InlineShape::WhileTrue: return true;
        case Compiler::InlineShape::ToDo:      return i == 2;
        case Compiler::InlineShape::None:      return false;
        default:                               return i >= 1;
    }
}

class SealCheck {
public:
    SealCheck(const Compiler::ScopeAnalysis& an, const std::unordered_set<std::string>& names,
              const std::unordered_set<std::string>& temps)
        : an_(an), names_(names), temps_(temps) {}

    // Walks the statements of the scope; answers whether it is sealable.
    bool run(const std::vector<NodePtr>& body) {
        for (const auto& st : body)
            if (st && ok_) walk(*st);
        return ok_;
    }
    // The real blocks the scope makes in its own frame that name a captured
    // name: SEAL_CAPTURED precedes each.
    const std::vector<const Node*>& points() const { return points_; }

private:
    void walk(const Node& n) {
        if (!ok_) return;
        switch (n.kind) {
            case NodeKind::Assignment:
                // The value is computed before the store.
                if (!n.children.empty() && n.children[0]) walk(*n.children[0]);
                if (temps_.count(n.text) != 0
                    && (realDepth_ > 0          // rule 2a: in a real block
                        || deoptArms_ > 0       // in an inlined block that may become real
                        || sawCapture_          // rule 2b, scope-wide
                        || capturingLoops_ > 0)) // rule 2c
                    ok_ = false;
                return;
            case NodeKind::Block:
                // A real block: inlined bodies are walked by walkInlinedSend.
                if (realDepth_ == 0 && namesAny(n, names_)) {
                    points_.push_back(&n);
                    sawCapture_ = true;
                }
                ++realDepth_;
                for (const auto& c : n.children)
                    if (c) walk(*c);
                --realDepth_;
                return;
            case NodeKind::KeywordSend:
                if (an_.inlinedSends.count(&n) != 0) { walkInlinedSend(n); return; }
                break;
            case NodeKind::MethodDecl:
            case NodeKind::CallMethodDecl:
                return;   // never nested in a method or a block
            default:
                break;
        }
        for (const auto& c : n.children)
            if (c) walk(*c);
    }

    void walkInlinedSend(const Node& send) {
        const Compiler::InlineShape shape = Compiler::inlineShapeOf(send);
        const bool loop = shape == Compiler::InlineShape::WhileTrue
                       || shape == Compiler::InlineShape::ToDo;
        // The arms of a value conditional are de-optimised copies when the
        // receiver is not a Boolean (pre-flight ruling C10).
        const bool valueConditional = shape == Compiler::InlineShape::IfTrue
                                   || shape == Compiler::InlineShape::IfTrueIfFalse
                                   || shape == Compiler::InlineShape::AndOr;
        const bool capturing = loop && realDepth_ == 0 && makesCapturingBlock(send);
        if (capturing) ++capturingLoops_;
        for (std::size_t i = 0; i < send.children.size(); ++i) {
            const Node* c = send.children[i].get();
            if (!c) continue;
            if (!isInlinedBody(send, i)) { walk(*c); continue; }
            if (valueConditional) ++deoptArms_;
            for (const auto& st : c->children)
                if (st) walk(*st);
            if (valueConditional) --deoptArms_;
        }
        if (capturing) --capturingLoops_;
    }

    // Whether `n`, read as code of the scope's own frame, makes a real block
    // that names a captured name.
    bool makesCapturingBlock(const Node& n) const {
        if (n.kind == NodeKind::Block) return namesAny(n, names_);
        const bool inlined = n.kind == NodeKind::KeywordSend && an_.inlinedSends.count(&n) != 0;
        for (std::size_t i = 0; i < n.children.size(); ++i) {
            const Node* c = n.children[i].get();
            if (!c) continue;
            if (inlined && isInlinedBody(n, i)) {
                for (const auto& st : c->children)
                    if (st && makesCapturingBlock(*st)) return true;
            } else if (makesCapturingBlock(*c)) {
                return true;
            }
        }
        return false;
    }

    const Compiler::ScopeAnalysis&         an_;
    const std::unordered_set<std::string>& names_;   // the scope's captured names
    const std::unordered_set<std::string>& temps_;   // those that are not arguments
    std::vector<const Node*> points_;
    bool ok_          = true;
    bool sawCapture_  = false;
    int  realDepth_   = 0;
    int  deoptArms_   = 0;
    int  capturingLoops_ = 0;
};

// Decides sealableByScope and sealPoints for every method and real block
// whose captured set is not empty. The module scope is never sealed (its
// variables are the module dictionary's).
void analyseSealing(Compiler::ScopeAnalysis& an, const ClassMap& classes) {
    std::vector<std::pair<const Node*, const std::unordered_set<std::string>*>> scopes;
    for (const auto& [node, captured] : an.capturedByScope)
        if (node && !captured.empty()) scopes.emplace_back(node, &captured);
    for (const auto& [node, captured] : scopes) {
        const Node& n = *node;
        // The scope's arguments, and every name it declares.
        std::unordered_set<std::string> args, declared;
        bool eligible = true;
        switch (n.kind) {
            case NodeKind::Block:
                for (std::size_t i = 0; i < n.stringList.size(); ++i) {
                    declared.insert(n.stringList[i]);
                    if (static_cast<long long>(i) < n.intValue) args.insert(n.stringList[i]);
                }
                break;
            case NodeKind::MethodDecl:
            case NodeKind::CallMethodDecl:
                // A call-form method with named parameters stores their
                // defaults into argument slots in its prologue, around
                // expressions that may make blocks: not sealed.
                if (n.kind == NodeKind::CallMethodDecl && n.intValue2 != 0) eligible = false;
                for (std::size_t i = 1; i < n.stringList.size(); ++i) {
                    declared.insert(n.stringList[i]);
                    if (static_cast<long long>(i) <= n.intValue) args.insert(n.stringList[i]);
                }
                // The fields of a pre-birth initialize are temporaries bound
                // before the body runs (addendum §5.2, A6).
                if (isPrebirthInitializeDecl(classes, n))
                    for (const auto& f : prebirthLayoutOf(classes, n.text)) declared.insert(f);
                break;
            default:
                eligible = false;
                break;
        }
        std::unordered_set<std::string> temps;
        for (const auto& name : *captured) {
            if (declared.count(name) == 0) eligible = false;   // an undeclared name (a compile error)
            if (args.count(name) == 0) temps.insert(name);
        }
        bool sealable = false;
        if (eligible) {
            SealCheck check(an, *captured, temps);
            sealable = check.run(n.children);
            if (sealable)
                for (const Node* b : check.points()) an.sealPoints[b] = &n;
        }
        an.sealableByScope[&n] = sealable;
    }
}

} // namespace

void Compiler::analyseClosures(const Node& mod) {
    analysis_ = ScopeAnalysis{};
    ScopeWalker moduleScope;
    // F7-REPL: in REPL mode a top-level assignment is not a declaration of a
    // module local — it binds a persistent global. Marking the module scope
    // as a "block" makes the analysis treat `x := ...` as a reference, so the
    // name is never added to `declared` and therefore never enters the
    // module captured dict. Inner blocks that reference it then fall through
    // to PUSH_GLOBAL, consistent with the STORE_GLOBAL emitted below.
    moduleScope.isBlock = replMode_;
    // Module-level: walk every statement under the module node. `classes_` is
    // populated by collectClasses() (run first in compileModule), so the
    // MethodDecl walk can resolve each method's class to its instance
    // variables — see D22 / ScopeWalker::instVars.
    for (const auto& child : mod.children) {
        if (child) walkNode(*child, moduleScope, analysis_, nullptr, &classes_);
    }
    analysis_.moduleCaptured = capturedOf(moduleScope);
    // Also expose the module-level captured set under the nullptr key
    // (matches the documented contract on ScopeAnalysis::capturedByScope
    // for the module scope).
    analysis_.capturedByScope[nullptr] = analysis_.moduleCaptured;
    analyseSealing(analysis_, classes_);
}

std::vector<std::string>
Compiler::resolveClassVarsFor(const std::string& className) const {
    std::vector<std::string> out;
    std::unordered_set<std::string> seenNames;
    std::unordered_set<std::string> seenClasses;
    std::string cur = className;
    while (!cur.empty() && !seenClasses.count(cur)) {
        seenClasses.insert(cur);
        auto it = classes_.find(cur);
        if (it == classes_.end()) break;
        for (const auto& cv : it->second.classVarNames) {
            if (seenNames.insert(cv).second) out.push_back(cv);
        }
        cur = it->second.superclassName;
    }
    return out;
}

// The class in `classes`, on `className`'s chain, that declares the instance
// variable `name` (searched as instVarsThroughChain walks: each class, its
// mixins, then its superclass); `out` receives that declaration's modifier.
static bool findModifierThroughChain(
        const std::unordered_map<std::string, Compiler::ClassInfo>& classes,
        const std::string& className, const std::string& name, IvarModifier& out,
        std::unordered_set<std::string>& seenClasses) {
    std::string cur = className;
    while (!cur.empty() && seenClasses.insert(cur).second) {
        auto it = classes.find(cur);
        if (it == classes.end()) return false;
        const Compiler::ClassInfo& info = it->second;
        if (std::find(info.instVarNames.begin(), info.instVarNames.end(), name)
            != info.instVarNames.end()) {
            auto m = info.modifiers.find(name);
            out = m == info.modifiers.end() ? IvarModifier::Plain : m->second;
            return true;
        }
        for (const auto& mixin : info.mixinNames)
            if (findModifierThroughChain(classes, mixin, name, out, seenClasses)) return true;
        cur = info.superclassName;
    }
    return false;
}

// The constants of `className`'s instances as the runtime orders them
// (constantNamesOf, IvarModifiers.h): the superclass's (recursively), then each
// mixin's in listed order, then the class's own in source order, every name
// once. Only meaningful for a class whose chain is fully known.
static void constantsThroughChain(
        const std::unordered_map<std::string, Compiler::ClassInfo>& classes,
        const std::string& className, std::vector<std::string>& out,
        std::unordered_set<std::string>& seenClasses) {
    if (className.empty() || !seenClasses.insert(className).second) return;
    auto it = classes.find(className);
    if (it == classes.end()) return;
    const Compiler::ClassInfo& info = it->second;
    constantsThroughChain(classes, info.superclassName, out, seenClasses);
    for (const auto& mixin : info.mixinNames)
        constantsThroughChain(classes, mixin, out, seenClasses);
    for (const auto& iv : info.instVarNames) {
        auto m = info.modifiers.find(iv);
        if (m != info.modifiers.end() && m->second == IvarModifier::Constant
            && std::find(out.begin(), out.end(), iv) == out.end())
            out.push_back(iv);
    }
}

// Whether `className` or a class on its chain was composed with addBehavior:
// (ClassInfo::behaviorAdded): its constants are then not all in view.
static bool chainHasAddedBehavior(
        const std::unordered_map<std::string, Compiler::ClassInfo>& classes,
        const std::string& className) {
    std::unordered_set<std::string> seen;
    std::vector<std::string> todo{className};
    while (!todo.empty()) {
        const std::string cur = todo.back();
        todo.pop_back();
        if (cur.empty() || !seen.insert(cur).second) continue;
        auto it = classes.find(cur);
        if (it == classes.end()) continue;
        if (it->second.behaviorAdded) return true;
        todo.push_back(it->second.superclassName);
        for (const auto& m : it->second.mixinNames) todo.push_back(m);
    }
    return false;
}

// The selector of the generated constructor of the value class `className`
// (explicit-state spec §5.2: every non-derived field, the root value class's
// first), or "" when it is not a value class or the compiler does not see its
// whole chain of value classes (an expression superclass or `uses:`, or a
// class it does not know): the install-time check judges those.
static std::string valueConstructorInView(
        const std::unordered_map<std::string, Compiler::ClassInfo>& classes,
        const std::string& className) {
    std::vector<const Compiler::ClassInfo*> chain;
    std::unordered_set<std::string> seen;
    for (std::string cur = className;;) {
        auto it = classes.find(cur);
        if (it == classes.end() || !seen.insert(cur).second) return {};
        const Compiler::ClassInfo& info = it->second;
        if (!info.isValue) {
            if (chain.empty()) return {};
            break;   // a superclass without fields (V1)
        }
        if (info.mixinsUnknown) return {};
        chain.push_back(&info);
        cur = info.superclassName;
    }
    std::vector<std::string> fields;
    for (auto k = chain.rbegin(); k != chain.rend(); ++k)
        fields.insert(fields.end(), (*k)->valueFields.begin(), (*k)->valueFields.end());
    return fields.empty() ? std::string("new") : constructorSelectorFor(fields);
}

// Whether `selector` is a generated update (`withAll:`, or the withX: of a
// non-derived field, own or inherited) of the value class `className`, when
// the compiler sees its whole chain of value classes (V8, spec §5.2). A class
// it cannot see whole is left to the install-time check.
static bool isValueUpdateInView(const std::unordered_map<std::string, Compiler::ClassInfo>& classes,
                                const std::string& className, const std::string& selector) {
    if (selector.compare(0, 4, "with") != 0 || valueConstructorInView(classes, className).empty())
        return false;
    if (selector == "withAll:") return true;
    std::unordered_set<std::string> seen;
    for (std::string cur = className;;) {
        auto it = classes.find(cur);
        if (it == classes.end() || !it->second.isValue || !seen.insert(cur).second) return false;
        for (const std::string& f : it->second.valueFields)
            if (valueWithSelectorFor(f) == selector) return true;
        cur = it->second.superclassName;
    }
}

IvarModifier Compiler::modifierThroughChain(const std::string& cls, const std::string& name) const {
    IvarModifier out = IvarModifier::Plain;
    std::unordered_set<std::string> seen;
    if (!classes_.empty()) {
        findModifierThroughChain(classes_, cls, name, out, seen);
        return out;
    }
    // Before collectClasses: the classes it would start from.
    auto inView = sharedClassRegistrySnapshot();
    for (const auto& [n, info] : knownClasses_) inView[n] = info;
    findModifierThroughChain(inView, cls, name, out, seen);
    return out;
}

std::unordered_map<std::string, Compiler::ClassInfo> Compiler::sharedClassRegistrySnapshot() {
    std::lock_guard<std::mutex> lock(g_classRegistryMutex);
    return classRegistry();
}

void Compiler::publishNativeClasses(const std::vector<std::string>& names) {
    std::lock_guard<std::mutex> lock(g_classRegistryMutex);
    for (const auto& name : names) {
        // A class compiled from source under the same name keeps its entry.
        if (classRegistry().count(name)) continue;
        ClassInfo info;
        info.name = name;
        classRegistry()[name] = std::move(info);
    }
}

// Explicit-state spec §5.1 (Proposed there), addendum A7: a top-level
// message-form statement whose selector starts with `valueSubclass:` and whose
// class name is a literal symbol declares a value class the compiler knows.
// The name, or nullptr for any other statement.
static const std::string* valueMessageFormName(const Node& n) {
    if (n.kind != NodeKind::KeywordSend || n.text.rfind("valueSubclass:", 0) != 0
        || n.children.size() < 2 || !n.children[1] || n.children[1]->kind != NodeKind::SymbolLit)
        return nullptr;
    return &n.children[1]->text;
}

// The ClassInfo of a message-form value-class declaration (valueMessageFormName).
static Compiler::ClassInfo valueMessageFormInfo(const Node& n) {
    Compiler::ClassInfo info;
    info.name = n.children[1]->text;
    info.isValue = true;
    const Node* recv = n.children[0].get();
    if (recv && recv->kind == NodeKind::Identifier) {
        info.superclassName = recv->text;
    } else {
        // The superclass is an expression: the fields it gives the class are
        // unknown here, so the class's methods resolve them when installed
        // (S37), as for a class whose mixins are unknown.
        info.mixinsUnknown = true;
    }
    // The keywords after valueSubclass:, each with its argument.
    std::vector<std::string> keywords;
    std::string kw;
    for (char c : n.text) {
        kw += c;
        if (c == ':') { keywords.push_back(kw); kw.clear(); }
    }
    for (size_t k = 1; k < keywords.size() && k + 1 < n.children.size(); ++k) {
        const Node* arg = n.children[k + 1].get();
        if (!arg) continue;
        if (keywords[k] == "instanceVariableNames:" || keywords[k] == "derivedNames:") {
            if (arg->kind != NodeKind::StringLit) { info.mixinsUnknown = true; continue; }
            auto& out = keywords[k] == "derivedNames:" ? info.valueDerived : info.valueFields;
            for (auto& name : splitNames(arg->text)) out.push_back(std::move(name));
        } else if (keywords[k] == "uses:") {
            if (arg->kind != NodeKind::DynArrayLit && arg->kind != NodeKind::ArrayLit) {
                info.mixinsUnknown = true;
                continue;
            }
            for (const auto& el : arg->children) {
                if (el && (el->kind == NodeKind::Identifier || el->kind == NodeKind::SymbolLit))
                    info.mixinNames.push_back(el->text);
                else
                    info.mixinsUnknown = true;
            }
        }
    }
    info.instVarNames = info.valueFields;
    info.instVarNames.insert(info.instVarNames.end(), info.valueDerived.begin(),
                             info.valueDerived.end());
    return info;
}

void Compiler::publishToSharedClassRegistry(const Node& module) {
    if (module.kind != NodeKind::Module) return;
    std::lock_guard<std::mutex> lock(g_classRegistryMutex);
    for (const auto& topPtr : module.children) {
        if (!topPtr) continue;
        const std::string* name = topPtr->kind == NodeKind::ClassDecl ? &topPtr->text
                                                                     : valueMessageFormName(*topPtr);
        if (!name) continue;
        auto it = classes_.find(*name);
        if (it != classes_.end()) classRegistry()[it->first] = it->second;
    }
    // A class of another module that this one composes keeps the mark.
    for (const auto& [name, info] : classes_) {
        if (!info.behaviorAdded) continue;
        auto it = classRegistry().find(name);
        if (it != classRegistry().end()) it->second.behaviorAdded = true;
    }
}

void Compiler::collectClasses(const Node& module) {
    // Classes compiled before this module -- the kernel's, modules already
    // imported -- so a subclass of one of them sees the instance variables
    // it inherits; then the REPL's session classes; then this module's own,
    // which win on a name clash.
    classes_ = sharedClassRegistrySnapshot();
    for (const auto& [name, info] : knownClasses_) classes_[name] = info;
    if (module.kind != NodeKind::Module) return;
    for (const auto& topPtr : module.children) {
        if (!topPtr || topPtr->kind != NodeKind::ClassDecl) continue;
        const auto& cd = *topPtr;
        ClassInfo info;
        info.name = cd.text;
        // ClassDecl AST shape (see Parser::parseClassDecl and AST.h):
        //   stringList[0]                         = superclass name
        //   intValue                              = inst-var count
        //   stringList[1..1+intValue]             = inst-var names
        //   stringList[1+intValue..]              = class-var names
        if (!cd.stringList.empty()) info.superclassName = cd.stringList[0];
        const size_t ivCount = static_cast<size_t>(cd.intValue);
        const size_t ivEnd   = 1 + ivCount;
        for (size_t i = 1; i < ivEnd && i < cd.stringList.size(); ++i) {
            const std::string& iv = cd.stringList[i];
            if (std::find(info.instVarNames.begin(), info.instVarNames.end(), iv)
                != info.instVarNames.end())
                error("instance variable '" + iv + "' is declared twice in " + info.name);
            info.instVarNames.push_back(iv);
            // Explicit-state spec §6.1: only the non-plain variables are
            // recorded; a name declared twice keeps its first modifier.
            if (i - 1 < cd.ivarModifiers.size() && cd.ivarModifiers[i - 1] != IvarModifier::Plain)
                info.modifiers.emplace(iv, cd.ivarModifiers[i - 1]);
        }
        const std::string atLine = " (line " + std::to_string(cd.line) + ")";
        if (cd.isValueDecl) {
            // Explicit-state spec §5.1: the fields of a value class, its
            // non-derived ones first, then its derived ones (addendum A2).
            info.isValue = true;
            info.valueFields = info.instVarNames;
            for (const std::string& d : cd.derivedNames) {
                if (std::find(info.instVarNames.begin(), info.instVarNames.end(), d)
                    != info.instVarNames.end())
                    error("instance variable '" + d + "' is declared twice in " + info.name);
                info.instVarNames.push_back(d);
                info.valueDerived.push_back(d);
            }
            // V4: every field of a value is fixed at birth, so a value class
            // takes no modifier clause, even one that names nothing (the
            // first one written is named).
            if (!cd.modifierClauses.empty())
                error("the value class " + info.name + " cannot declare "
                      + modifierClauseName(cd.modifierClauses.front())
                      + ": every field of a value is fixed at birth" + atLine);
        } else if (cd.hasDerivedClause) {
            // V19 (addendum A10).
            error("derivedNames: is a clause of valueSubclass: only; " + info.name
                  + " is declared with subclass:" + atLine);
        }
        for (size_t i = ivEnd; i < cd.stringList.size(); ++i) {
            info.classVarNames.push_back(cd.stringList[i]);
        }
        if (!cd.children.empty() && cd.children[0]
            && (cd.children[0]->kind == NodeKind::DynArrayLit
                || cd.children[0]->kind == NodeKind::ArrayLit)) {
            for (const auto& el : cd.children[0]->children) {
                if (el && (el->kind == NodeKind::Identifier || el->kind == NodeKind::SymbolLit))
                    info.mixinNames.push_back(el->text);
                else
                    info.mixinsUnknown = true;
            }
        } else if (!cd.children.empty() && cd.children[0]) {
            info.mixinsUnknown = true;
        }
        classes_[info.name] = std::move(info);
    }
    // Message-form value-class declarations with a literal name (§5.1).
    for (const auto& topPtr : module.children) {
        if (topPtr && valueMessageFormName(*topPtr)) {
            ClassInfo info = valueMessageFormInfo(*topPtr);
            classes_[info.name] = std::move(info);
        }
    }
    // Class-instance variables: `Name class instanceVariableNames: 'a b'.`
    for (const auto& topPtr : module.children) {
        if (!topPtr || topPtr->kind != NodeKind::KeywordSend
            || topPtr->text != "instanceVariableNames:" || topPtr->children.size() != 2)
            continue;
        const Node& recv = *topPtr->children[0];
        const Node& names = *topPtr->children[1];
        if (recv.kind != NodeKind::UnarySend || recv.text != "class" || recv.children.empty()
            || recv.children[0]->kind != NodeKind::Identifier || names.kind != NodeKind::StringLit)
            continue;
        auto it = classes_.find(recv.children[0]->text);
        if (it == classes_.end()) continue;
        std::string word;
        for (char c : names.text + " ") {
            if (std::isspace(static_cast<unsigned char>(c))) {
                if (!word.empty()) it->second.classInstVarNames.push_back(word);
                word.clear();
            } else {
                word += c;
            }
        }
    }
    // A subclass may not redeclare an instance variable it inherits (as in
    // Smalltalk): both would name the same slot of the object. Only the
    // classes this module declares are checked: the registry also holds
    // classes of other modules -- of the program that is importing this one,
    // for instance -- whose errors are theirs (a class whose superclass the
    // compiler could not see is checked when it is built, S37).
    for (const auto& topPtr : module.children) {
        if (!topPtr || topPtr->kind != NodeKind::ClassDecl) continue;
        const std::string& name = topPtr->text;
        const ClassInfo& info = classes_.at(name);
        std::unordered_set<std::string> seen;
        std::string sup = info.superclassName;
        while (!sup.empty() && !seen.count(sup)) {
            seen.insert(sup);
            auto it = classes_.find(sup);
            if (it == classes_.end()) break;
            for (const auto& iv : info.instVarNames)
                if (std::find(it->second.instVarNames.begin(), it->second.instVarNames.end(), iv)
                    != it->second.instVarNames.end())
                    error("instance variable '" + iv + "' of " + name
                          + " is already defined in its superclass " + sup);
            sup = it->second.superclassName;
        }
    }
    // A class this module composes at run time (`Name addBehavior: …`,
    // `Name addParent: …`) gains parents the compiler does not see, and with
    // them constants: its generated constructor's selector is known only at
    // run time, so the compile-time M9 leaves it to the install-time check.
    markBehaviorAdded(module);
    publishToSharedClassRegistry(module);
}

void Compiler::markBehaviorAdded(const Node& n) {
    if (n.kind == NodeKind::KeywordSend && (n.text == "addBehavior:" || n.text == "addParent:")
        && !n.children.empty() && n.children[0] && n.children[0]->kind == NodeKind::Identifier) {
        auto it = classes_.find(n.children[0]->text);
        if (it != classes_.end()) it->second.behaviorAdded = true;
    }
    for (const auto& c : n.children)
        if (c) markBehaviorAdded(*c);
}

std::unique_ptr<BytecodeModule> Compiler::compileModule(const Node& mod) {
    // F4-U2: gather per-class info before emission so MethodDecl emission
    // (F4-U3+) can resolve instance-variable names to slot indices.
    collectClasses(mod);
    // Run closure analysis up-front so that emission can decide between
    // slot-based and captured-dict-based variable access.
    analyseClosures(mod);

    auto bc = std::make_unique<BytecodeModule>();
    scopes_.clear();
    scopes_.emplace_back();
    {
        auto& s = scopes_.back();
        s.astNode = nullptr; // module scope
        s.capturedNames = analysis_.moduleCaptured;
    }
    if (mod.children.empty()) {
        bc->emit(Op::PUSH_NIL, 0, currentLine_);
    } else {
        for (size_t i = 0; i < mod.children.size(); ++i) {
            emitStatement(*bc, *mod.children[i]);
            // For all but the last statement, discard the result.
            if (i + 1 != mod.children.size()) bc->emit(Op::POP, 0, currentLine_);
        }
    }
    bc->emit(Op::RETURN_TOP, 0, currentLine_);
    recordLocalNames(*bc);
    bc->routeSharedLocals();
    bc->setDebugName("<module>");
    return bc;
}

void Compiler::emitStatement(BytecodeModule& m, const Node& n) {
    // F8-1: track the current source line for instruction line-mapping.
    if (n.line > 0) currentLine_ = n.line;
    if (n.kind == NodeKind::Return) {
        if (&m == prebirthModule_) {
            // A `^` in the pre-birth initialize's own code (inlined blocks
            // included) ends the initializer: its value is dropped and the
            // code jumps to the one epilogue. The value is computed only for
            // its effects, so a bare `^` or a `^ nil` / `^ true` / `^ false`
            // emits nothing before the jump. The jump is three words wide
            // (EXTEND EXTEND JUMP) so no later widening changes its size; its
            // operand is written once the epilogue exists.
            const Node* value = n.children.empty() ? nullptr : n.children[0].get();
            if (value && value->kind != NodeKind::NilLit && value->kind != NodeKind::TrueLit
                && value->kind != NodeKind::FalseLit) {
                emitExpr(m, *value);
                m.emit(Op::POP, 0, currentLine_);
            }
            m.addPrebirthExit(m.pos());
            m.emit(Op::EXTEND, 0, currentLine_);
            m.emit(Op::EXTEND, 0, currentLine_);
            m.emit(Op::JUMP, 0, currentLine_);
            return;
        }
        if (!n.children.empty()) emitExpr(m, *n.children[0]);
        else                     m.emit(Op::PUSH_NIL, 0, currentLine_);
        m.emit(Op::RETURN, 0, currentLine_);
        return;
    }
    if (n.kind == NodeKind::ClassDecl && n.isValueDecl) {
        emitValueClassDecl(m, n);
        return;
    }
    if (n.kind == NodeKind::ClassDecl) {
        // F4-U2: at runtime, materialize the new class by sending #newChild
        // to the superclass global, then bind it under the class name in
        // globals. We DUP before STORE_GLOBAL so the value remains on the
        // stack as this statement's result (matching the Assignment pattern;
        // the module-level loop will POP it between statements).
        const std::string& superName =
            n.stringList.empty() ? std::string("Object") : n.stringList[0];
        auto classNameIdx = m.internSymbol(n.text);

        // T3-b: multiple inheritance / mixins. A `uses: { … }` clause is
        // stored as the ClassDecl node's single child (an expression yielding
        // a collection of class objects). When present, the new class must be
        // assembled with ALL its parents baked into the prototype chain BEFORE
        // any instance is created — protoCore freezes an object's parent chain
        // at construction, so a parent added afterwards is invisible to
        // instances. The class is therefore built by the `subclass:uses:`
        // runtime primitive, which assembles the full chain in one shot.
        // The textual form desugars to a genuine message send to the
        // superclass: `superGlobal subclass: #Name uses: <mixins>`.
        if (!n.children.empty() && n.children[0]) {
            auto superIdx = m.internSymbol(superName);
            m.emitWide(Op::PUSH_GLOBAL,
                       static_cast<unsigned int>(superIdx), currentLine_);
            // arg 0: the class name (a symbol literal — emitted exactly as a
            // SymbolLit node would: an interned symbol pushed via PUSH_CONST).
            auto nameSymIdx = m.internSymbol(n.text);
            m.emitWide(Op::PUSH_CONST,
                       static_cast<unsigned int>(nameSymIdx), currentLine_);
            const size_t ivCount = static_cast<size_t>(n.intValue);
            const bool modified = hasIvarModifiers(n);
            std::string selector;
            if (modified) {
                // With modifiers, the variables are declared once, with
                // their modifiers, by the primitive that builds the class
                // (pre-flight ruling C8), before it binds the class (M11).
                std::vector<std::string> declared(n.stringList.begin() + 1,
                                                  n.stringList.begin() + 1 + static_cast<long>(ivCount));
                std::string ivars;
                for (size_t i = 0; i < ivCount; ++i) {
                    if (i > 0) ivars += ' ';
                    ivars += declared[i];
                }
                auto ivStrIdx = m.addString(ivars);
                auto kindsIdx = m.addString(encodeModifiers(declared, n.ivarModifiers));
                m.emitWide(Op::PUSH_CONST, static_cast<unsigned int>(ivStrIdx), currentLine_);
                m.emitWide(Op::PUSH_CONST, static_cast<unsigned int>(kindsIdx), currentLine_);
                selector = "__subclass:instanceVariableNames:modifiers:uses:";
            } else if (ivCount > 0) {
                // declared instance variables → subclass:instanceVariableNames:uses:
                std::string ivars;
                for (size_t i = 0; i < ivCount; ++i) {
                    if (i > 0) ivars += ' ';
                    ivars += n.stringList[1 + i];
                }
                auto ivStrIdx = m.addString(ivars);
                m.emitWide(Op::PUSH_CONST,
                           static_cast<unsigned int>(ivStrIdx), currentLine_);
                selector = "subclass:instanceVariableNames:uses:";
            } else {
                selector = "subclass:uses:";
            }
            // final arg: the mixin collection expression
            emitExpr(m, *n.children[0]);
            auto selIdx = m.internSymbol(selector);
            m.emitWide(Op::SEND_KEYWORD,
                       static_cast<unsigned int>(selIdx), currentLine_);
            if (!modified) emitSetInstVarNames(m, n);
            // D19 (2026-06-13): install class-var initial values on the new
            // class. Class is on the stack as the SEND's result; the primitive
            // walks the packed name string, sets `_iv_<name>` = nil for each,
            // and returns the class (so the stack invariant is preserved).
            const size_t cvCount = (n.stringList.size() > 1 + ivCount)
                ? n.stringList.size() - (1 + ivCount) : 0;
            if (cvCount > 0) {
                std::string cvs;
                for (size_t i = 0; i < cvCount; ++i) {
                    if (i > 0) cvs += ' ';
                    cvs += n.stringList[1 + ivCount + i];
                }
                auto cvStrIdx = m.addString(cvs);
                auto initCvsIdx = m.internSymbol("__initClassVars:");
                m.emitWide(Op::PUSH_CONST,
                           static_cast<unsigned int>(cvStrIdx), currentLine_);
                m.emitWide(Op::SEND_KEYWORD,
                           static_cast<unsigned int>(initCvsIdx), currentLine_);
            }
            // The primitive already binds the class as a global under its
            // name; DUP keeps it on the stack as this statement's value and
            // STORE_GLOBAL rebinds it (idempotent), matching the plain form.
            m.emit(Op::DUP, 0, currentLine_);
            m.emitWide(Op::STORE_GLOBAL,
                       static_cast<unsigned int>(classNameIdx), currentLine_);
            return;
        }

        auto superIdx     = m.internSymbol(superName);
        auto subclassIdx  = m.internSymbol("__subclassNamed:");
        auto declNameIdx  = m.addString(n.text);
        // BL-2: indices may exceed 255 — emitWide prefixes EXTEND words as
        // needed, so there is no longer a 256-symbol ceiling.
        m.emitWide(Op::PUSH_GLOBAL,  static_cast<unsigned int>(superIdx), currentLine_);
        m.emitWide(Op::PUSH_CONST,   static_cast<unsigned int>(declNameIdx), currentLine_);
        m.emitWide(Op::SEND_KEYWORD, static_cast<unsigned int>(subclassIdx), currentLine_);
        // BL-3: stamp the declared class name onto the fresh class object so
        // printString can render instances as "a Counter". We send
        // `__setClassName:` (a keyword primitive on objectProto) with the name
        // as a string literal; the send leaves the class object on the stack
        // (the primitive returns its receiver). DUP then keeps a copy as the
        // statement's value while STORE_GLOBAL binds the class under its name.
        {
            auto setNameIdx = m.internSymbol("__setClassName:");
            auto nameStrIdx = m.addString(n.text);
            m.emitWide(Op::PUSH_CONST,   static_cast<unsigned int>(nameStrIdx), currentLine_);
            m.emitWide(Op::SEND_KEYWORD, static_cast<unsigned int>(setNameIdx), currentLine_);
        }
        emitSetInstVarNames(m, n);
        // D19 (2026-06-13): install class-var initial values (nil) on the
        // freshly-created class. Mirrors the mixin branch above.
        {
            const size_t ivCount = static_cast<size_t>(n.intValue);
            const size_t cvCount = (n.stringList.size() > 1 + ivCount)
                ? n.stringList.size() - (1 + ivCount) : 0;
            if (cvCount > 0) {
                std::string cvs;
                for (size_t i = 0; i < cvCount; ++i) {
                    if (i > 0) cvs += ' ';
                    cvs += n.stringList[1 + ivCount + i];
                }
                auto cvStrIdx   = m.addString(cvs);
                auto initCvsIdx = m.internSymbol("__initClassVars:");
                m.emitWide(Op::PUSH_CONST,
                           static_cast<unsigned int>(cvStrIdx), currentLine_);
                m.emitWide(Op::SEND_KEYWORD,
                           static_cast<unsigned int>(initCvsIdx), currentLine_);
            }
        }
        m.emit(Op::DUP,          0, currentLine_);
        m.emitWide(Op::STORE_GLOBAL, static_cast<unsigned int>(classNameIdx), currentLine_);
        return;
    }
    if (n.kind == NodeKind::MethodDecl) {
        // The install instructions belong to the header line: at the body's
        // last line they took a breakpoint meant for the method's last
        // statement.
        const int headerLine = currentLine_;
        // F4-U3: compile the method body as a sub-BytecodeModule and emit
        // module-level bytecode that, at runtime, installs the resulting
        // method wrapper on the target class.
        //
        // AST shape (see Parser::parseMethodDecl):
        //   n.text                            = class name
        //   n.stringList[0]                   = selector
        //   n.stringList[1..n.intValue]       = arg names
        //   n.stringList[n.intValue+1..]      = local names
        //   n.children                        = body statements
        //   n.boolFlag                        = true if class-side method
        //
        // F4-U3 v1 ignores n.boolFlag (class-side methods get installed on
        // the class proto, same as instance-side). F4-v2 will split via a
        // proper classside parent.

        // F4-U5: record the current method's class + its instance-variable
        // names BEFORE emitting the body, so that emitExpr/emitStatement
        // can resolve identifiers against this class's inst vars before
        // falling back to globals.
        enterMethodClass(n);
        // M9 (explicit-state spec §6.2, §12): a class-side method may not
        // take the selector of the class's generated constructor. For a class
        // whose chain the compiler cannot see whole, __installClassMethod:as:
        // refuses it when it is installed.
        if (n.boolFlag && !currentMethodLate_ && !n.stringList.empty()) {
            std::vector<std::string> constants;
            std::unordered_set<std::string> seen;
            constantsThroughChain(classes_, n.text, constants, seen);
            if (!constants.empty() && !chainHasAddedBehavior(classes_, n.text)
                && n.stringList[0] == constructorSelectorFor(constants))
                error(constructorRedefinitionText(n.stringList[0], n.text)
                      + " (line " + std::to_string(headerLine) + ")");
        }
        // V8 (explicit-state spec §5.2, §12): nor that of a value class's
        // generated constructor.
        if (n.boolFlag && !currentMethodLate_ && !n.stringList.empty()
            && n.stringList[0] == valueConstructorInView(classes_, n.text))
            error(valueConstructorRedefinitionText(n.stringList[0], n.text)
                  + " (line " + std::to_string(headerLine) + ")");
        // V8: nor, instance side, a generated withX: or withAll:.
        if (!n.boolFlag && !currentMethodLate_ && !n.stringList.empty()
            && isValueUpdateInView(classes_, n.text, n.stringList[0]))
            error(valueUpdateRedefinitionText(n.stringList[0], n.text)
                  + " (line " + std::to_string(headerLine) + ")");
        currentMethodDebugName_     = n.text + ">>" + (n.stringList.empty() ? std::string("<method>") : n.stringList[0]);
        reportDuplicateNames(n.stringList, 1,
                             n.text + ">>" + (n.stringList.empty() ? std::string() : n.stringList[0]));
        // An argument or temporary may not reuse an instance variable's name
        // (as in Pharo): the method would silently write the object's state.
        for (size_t i = 1; i < n.stringList.size(); ++i)
            for (const auto& iv : currentInstVars_)
                if (iv == n.stringList[i])
                    error("'" + iv + "' is already defined as an instance variable of "
                          + n.text + " (in " + n.text + ">>" + n.stringList[0] + ")");

        // Explicit state II (spec §5.3, addendum A6): the initialize of a
        // value class is compiled before birth.
        if (isPrebirthInitializeDecl(classes_, n)) {
            auto sub = compilePrebirthInitialize(n, prebirthLayoutOf(classes_, n.text));
            sub->setHeaderLine(headerLine);
            currentMethodDebugName_ = sub->debugName();
            size_t blkIdx = m.addBlockModule(std::move(sub));
            auto classIdx    = m.internSymbol(n.text);
            auto selectorIdx = m.internSymbol(n.stringList[0]);
            auto installIdx  = m.internSymbol("__installMethod:as:");
            currentLine_ = headerLine;
            m.emitWide(Op::PUSH_GLOBAL,  static_cast<unsigned int>(classIdx), currentLine_);
            m.emitWide(Op::PUSH_BLOCK,   static_cast<unsigned int>(blkIdx), currentLine_);
            m.emitWide(Op::PUSH_CONST,   static_cast<unsigned int>(selectorIdx), currentLine_);
            m.emitWide(Op::SEND_KEYWORD, static_cast<unsigned int>(installIdx), currentLine_);
            currentMethodDebugName_.clear();
            leaveMethodClass();
            return;
        }

        // Build sub-BytecodeModule for the method body.
        auto sub = std::make_unique<BytecodeModule>();

        // Open fresh scope; slot 0 = "self", slots 1..nArgs = args,
        // remaining slots = method locals.
        scopes_.emplace_back();
        {
            auto& s = scopes_.back();
            // CLO Part 2: a method IS a closure scope boundary. Load the set
            // of names that inner blocks capture from this method so that
            // isCaptured() routes those names to PUSH_CAPTURED/STORE_CAPTURED.
            s.astNode = &n;
            loadCapturedNames(s, n);
        }
        int nArgs = static_cast<int>(n.intValue);
        declareLocal("self");                              // slot 0
        for (int i = 0; i < nArgs; ++i) {
            // CLO Part 2: a captured argument keeps a real local slot too —
            // pushFrame binds the incoming value there and the prologue
            // copies it into the captured dict. Declaring it unconditionally
            // keeps slot numbering stable for the copy-in PUSH_LOCAL.
            declareLocal(n.stringList[1 + i]);             // slots 1..nArgs
            scopes_.back().args.insert(n.stringList[1 + i]);
        }
        for (size_t i = static_cast<size_t>(1 + nArgs); i < n.stringList.size(); ++i) {
            declareLocal(n.stringList[i]);                 // method locals
        }
        sub->setArgCount(nArgs + 1);  // +1 for self

        // CLO Part 2: method prologue. If any name is captured by an inner
        // block, allocate the method's captured dict (MAKE_CAPTURED) and copy
        // each captured ARGUMENT's incoming value from its local slot into
        // the dict. Captured method locals/temps need no copy — the body
        // assigns them via STORE_CAPTURED.
        emitCaptureProlog(*sub, /*isMethod=*/true, n.stringList, /*nArgs=*/nArgs,
                          /*argNameOffset=*/1);

        // Emit body statements.
        if (n.children.empty()) {
            sub->emit(Op::PUSH_NIL, 0, currentLine_);
        }
        // ST-80 default return: a method returns `self` if there is no
        // explicit `^`. If the last statement is already a Return, the
        // body's RETURN was already emitted by emitStatement.
        bool endsWithReturn = !n.children.empty()
            && n.children.back()->kind == NodeKind::Return;
        const bool lastLeftValue =
            emitStatements(*sub, n.children, 0, n.children.size(), !endsWithReturn);
        if (!endsWithReturn) {
            // Discard the last expression's value, push self, and return.
            if (!n.children.empty() && lastLeftValue) sub->emit(Op::POP, 0, currentLine_);
            sub->emit(Op::PUSH_LOCAL, 0, currentLine_);  // self
            sub->emit(Op::RETURN, 0, currentLine_);
        }

        recordLocalNames(*sub);
        sub->routeSharedLocals();
        sub->setDebugName(n.text + ">>" +
                          (n.stringList.empty() ? std::string("<method>")
                                                : n.stringList[0]));
        currentMethodDebugName_ = sub->debugName();
        // BL-1: record the defining class so the engine can resolve `super`
        // sends inside this method body (lookup starts at the class's parent).
        sub->setDefiningClass(n.text);
        sub->setHeaderLine(headerLine);
        if (currentMethodLate_)
            sub->setLateBinding(replMode_, std::vector<std::string>(
                                               n.stringList.begin() + 1, n.stringList.end()));
        scopes_.pop_back();

        // Attach the method module as a sub-block of the outer (module) bytecode.
        size_t blkIdx = m.addBlockModule(std::move(sub));

        // Module-level emission: load class, push method wrapper, push selector
        // symbol, send the install selector to the class. The send returns the
        // class (the receiver), leaving it on the stack. The surrounding module
        // loop's POP separator (or RETURN_TOP) consumes it cleanly.
        //
        // D5 (MNT-b2): an instance-side method is installed via
        // `__installMethod:as:`; a `ClassName class >> sel` (n.boolFlag) via
        // `__installClassMethod:as:`, which installs it on the class's
        // metaclass (K14, D52, runtime/Bootstrap.h): the method holder of the
        // class object, which its instances never reach. One selector can
        // name a method on each side.
        auto classIdx    = m.internSymbol(n.text);
        auto selectorIdx = m.internSymbol(n.stringList[0]);
        auto installIdx  = m.internSymbol(
            n.boolFlag ? "__installClassMethod:as:" : "__installMethod:as:");

        currentLine_ = headerLine;
        m.emitWide(Op::PUSH_GLOBAL,  static_cast<unsigned int>(classIdx), currentLine_);    // class
        m.emitWide(Op::PUSH_BLOCK,   static_cast<unsigned int>(blkIdx), currentLine_);      // method wrapper
        m.emitWide(Op::PUSH_CONST,   static_cast<unsigned int>(selectorIdx), currentLine_); // selector symbol
        m.emitWide(Op::SEND_KEYWORD, static_cast<unsigned int>(installIdx), currentLine_);  // → class

        // F4-U5: clear the method-body name-resolution context.
        currentMethodDebugName_.clear();
        leaveMethodClass();
        return;
    }
    if (n.kind == NodeKind::CallMethodDecl) {
        // The install instructions belong to the header line: at the body's
        // last line they took a breakpoint meant for the method's last
        // statement.
        const int headerLine = currentLine_;
        // protoCore-style call-form method body. Mirrors MethodDecl's
        // structure with two added responsibilities:
        //  1. The bytecode module carries an explicit call-form signature
        //     (`setCallFormSignature`) so the SEND_CALL dispatcher can
        //     arity-check and sentinel-fill omitted named slots.
        //  2. The body opens with a default-evaluation prologue: for each
        //     declared named param, if its slot still holds the unset
        //     sentinel after dispatch, the prologue evaluates the
        //     declared default expression and stores it into the slot.
        //
        // AST layout (see Parser::parseCallMethodDecl):
        //   n.text                                       = class name
        //   n.intValue                                   = nPos
        //   n.intValue2                                  = nNamed
        //   n.stringList[0]                              = method name
        //   n.stringList[1..1+nPos]                      = positional params
        //   n.stringList[1+nPos..1+nPos+nNamed]          = named params (sorted)
        //   n.stringList[1+nPos+nNamed..]                = user locals
        //   n.children[0..nNamed-1]                      = default exprs
        //                                                  (sorted-key order)
        //   n.children[nNamed..]                         = body statements
        //   n.boolFlag                                   = classSide
        const int nPos   = static_cast<int>(n.intValue);
        const int nNamed = static_cast<int>(n.intValue2);
        const int nArgs  = nPos + nNamed;

        enterMethodClass(n);
        reportDuplicateNames(n.stringList, 1,
                             n.text + ">>" + (n.stringList.empty() ? std::string() : n.stringList[0]));
        // An argument or temporary may not reuse an instance variable's name
        // (as in Pharo): the method would silently write the object's state.
        for (size_t i = 1; i < n.stringList.size(); ++i)
            for (const auto& iv : currentInstVars_)
                if (iv == n.stringList[i])
                    error("'" + iv + "' is already defined as an instance variable of "
                          + n.text + " (in " + n.text + ">>" + n.stringList[0] + ")");

        auto sub = std::make_unique<BytecodeModule>();

        scopes_.emplace_back();
        {
            auto& s = scopes_.back();
            s.astNode = &n;
            loadCapturedNames(s, n);
        }
        declareLocal("self");                              // slot 0
        for (int i = 0; i < nArgs; ++i) {
            declareLocal(n.stringList[1 + i]);             // slots 1..nArgs
                                                           // (pos first,
                                                           //  then named)
            scopes_.back().args.insert(n.stringList[1 + i]);
        }
        // User locals — start at index 1 + nArgs in stringList.
        for (size_t i = static_cast<size_t>(1 + nArgs); i < n.stringList.size(); ++i) {
            declareLocal(n.stringList[i]);
        }
        sub->setArgCount(nArgs + 1);

        // Record the declared call-form signature on the module — the
        // SEND_CALL dispatcher will read this to bind named values to
        // sorted slots and to fill omitted ones with the unset sentinel.
        std::vector<std::string> sortedNamed;
        sortedNamed.reserve(nNamed);
        for (int i = 0; i < nNamed; ++i) {
            sortedNamed.push_back(n.stringList[1 + nPos + i]);
        }
        sub->setCallFormSignature(nPos, std::move(sortedNamed));

        // Captured-arg prologue: same routine as MethodDecl. It copies
        // any captured ARGUMENT (positional or named) into the captured
        // dict; captured user locals/temps need no copy.
        emitCaptureProlog(*sub, /*isMethod=*/true, n.stringList, /*nArgs=*/nArgs,
                          /*argNameOffset=*/1);

        // Default-eval prologue: for each named arg slot, compare against
        // the unset sentinel and, on match, evaluate the declared default
        // and store it back into the slot. The sentinel pre-fill happens
        // in the SEND_CALL dispatcher, so every named slot is either a
        // genuine caller value or the sentinel by the time we get here.
        //
        // The default expression is allowed to read earlier method
        // locals (`self`, positional params, earlier named params with
        // already-evaluated defaults), so we walk named slots in
        // declared-sorted order — exactly the order the slots appear in
        // locals[1+nPos..1+nPos+nNamed).
        //
        // Bytecode shape per named slot:
        //   PUSH_LOCAL slot
        //   PUSH_CONST <unset-marker>
        //   SEND_BINARY ==
        //   JUMP_IF_FALSE skip
        //   <default expr>
        //   STORE_LOCAL slot
        // emitExpr on the default expression leaves the value on TOS;
        // STORE_LOCAL pops it into the slot, so no POP follows.
        for (int i = 0; i < nNamed; ++i) {
            const int slot = 1 + nPos + i;
            // Load current slot value (after dispatcher pre-fill).
            sub->emitWide(Op::PUSH_LOCAL,
                          static_cast<unsigned int>(slot), currentLine_);
            // Push the unset sentinel.
            auto unsetIdx = sub->addUnsetMarker();
            sub->emitWide(Op::PUSH_CONST,
                          static_cast<unsigned int>(unsetIdx), currentLine_);
            // Identity-equality: `==` is the Smalltalk identity selector.
            auto eqSym = sub->internSymbol("==");
            sub->emitWide(Op::SEND_BINARY,
                          static_cast<unsigned int>(eqSym), currentLine_);
            // If the result is not PROTO_TRUE, skip the default.
            // JUMP_IF_FALSE branches only when the value is exactly
            // PROTO_FALSE — so we want JUMP_IF_FALSE-style "fall through
            // when true". Compiler convention here: emit a JUMP_IF_FALSE
            // with placeholder, then back-patch after the default body.
            // (The protoST opcode set offers JUMP_IF_TRUE / JUMP_IF_FALSE;
            // we use JUMP_IF_FALSE so the JUMP fires when `==` returned
            // false — but we want the OPPOSITE: jump-when-NOT-equal. So
            // we use JUMP_IF_FALSE which branches on false, i.e. branches
            // when the slot value is not the sentinel — which is the
            // "default-not-needed" case. That is exactly the semantics
            // we want: jump over the default eval when the value is not
            // the sentinel.)
            //
            // Implementation note: JUMP_IF_FALSE's arg is a *forward
            // offset in 2-byte instructions*. Compute it after emitting
            // the default body and back-patch.
            const size_t jumpInstr = emitForwardJump(*sub, Op::JUMP_IF_FALSE);  // resolved below
            // Default body: evaluate, then STORE_LOCAL pops it into slot.
            if (n.children[i]) {
                emitExpr(*sub, *n.children[i]);
            } else {
                sub->emit(Op::PUSH_NIL, 0, currentLine_);
            }
            sub->emitWide(Op::STORE_LOCAL,
                          static_cast<unsigned int>(slot), currentLine_);
            // JUMP_IF_FALSE lands at the end of this slot's section.
            resolveForwardJumps(*sub, {{jumpInstr, sub->pos()}});
        }

        // Body statements (children[nNamed..]).
        bool bodyEmpty = (static_cast<int>(n.children.size()) <= nNamed);
        if (bodyEmpty) {
            sub->emit(Op::PUSH_NIL, 0, currentLine_);
        }
        bool endsWithReturn = !bodyEmpty
            && n.children.back()->kind == NodeKind::Return;
        const bool lastLeftValue = emitStatements(
            *sub, n.children, static_cast<size_t>(nNamed), n.children.size(), !endsWithReturn);
        if (!endsWithReturn) {
            if (!bodyEmpty && lastLeftValue) sub->emit(Op::POP, 0, currentLine_);
            sub->emit(Op::PUSH_LOCAL, 0, currentLine_);  // self
            sub->emit(Op::RETURN, 0, currentLine_);
        }

        recordLocalNames(*sub);
        sub->routeSharedLocals();
        sub->setDebugName(n.text + ">>" + n.stringList[0] + "(...)");
        currentMethodDebugName_ = sub->debugName();
        sub->setDefiningClass(n.text);
        sub->setHeaderLine(headerLine);
        if (currentMethodLate_)
            sub->setLateBinding(replMode_, std::vector<std::string>(
                                               n.stringList.begin() + 1, n.stringList.end()));
        scopes_.pop_back();

        size_t blkIdx = m.addBlockModule(std::move(sub));

        // Install on the class. We reuse `__installMethod:as:` (or its
        // class-side cousin) — they are selector-agnostic, so a bare-name
        // selector binds the call-form method module under the bare name
        // attribute on the class. The dispatcher recognises the module as
        // call-form via isCallForm() at SEND_CALL time.
        auto classIdx    = m.internSymbol(n.text);
        auto selectorIdx = m.internSymbol(n.stringList[0]);
        auto installIdx  = m.internSymbol(
            n.boolFlag ? "__installClassMethod:as:" : "__installMethod:as:");

        currentLine_ = headerLine;
        m.emitWide(Op::PUSH_GLOBAL,  static_cast<unsigned int>(classIdx), currentLine_);
        m.emitWide(Op::PUSH_BLOCK,   static_cast<unsigned int>(blkIdx), currentLine_);
        m.emitWide(Op::PUSH_CONST,   static_cast<unsigned int>(selectorIdx), currentLine_);
        m.emitWide(Op::SEND_KEYWORD, static_cast<unsigned int>(installIdx), currentLine_);

        currentMethodDebugName_.clear();
        leaveMethodClass();
        return;
    }
    if (n.kind == NodeKind::Assignment) {
        // A statement whose value is discarded stores without the DUP
        // (emitStatements omits the POP; 0.10.0).
        const bool discard = discardValueOf_ == &n;
        if (discard) discardValueOf_ = nullptr;
        auto dupUnlessDiscarded = [&] {
            if (discard) valueDiscarded_ = true;
            else         m.emit(Op::DUP, 0, currentLine_);
        };
        // Statement-level assignment. If the name is captured-by-an-inner-block,
        // it lives in the shared captured dict; otherwise it gets a local slot.
        // In both cases we DUP after evaluating the RHS so the assigned value
        // remains on the stack for the top-level POP separator (or RETURN_TOP,
        // when it is the last statement).
        if (reportArgumentAssignment(n.text)) return;
        if (isCaptured(n.text)) {
            if (reportUndeclaredInMethod(n.text)) return;
            emitExpr(m, *n.children[0]);
            auto sym = m.internSymbol(n.text);
            dupUnlessDiscarded();
            m.emitWide(Op::STORE_CAPTURED, static_cast<unsigned int>(sym), currentLine_);
            return;
        }
        // A temporary or argument of an enclosing block or of the method
        // itself wins over an instance variable of the same name.
        if (int slot = resolveLocal(n.text); slot >= 0) {
            emitExpr(m, *n.children[0]);
            dupUnlessDiscarded();
            m.emitWide(Op::STORE_LOCAL, static_cast<unsigned int>(slot), currentLine_);
            return;
        }
        // F4-U5: instance variable of the current method's class, stored
        // by its modifier (STORE_INSTVAR, STORE_CONST_INSTVAR or
        // STORE_ONCE_INSTVAR). STORE_ONCE_INSTVAR replaces the DUPed copy
        // with the value the variable holds afterwards, so it always keeps
        // the DUP; this statement's POP drops a discarded value (pre-flight
        // ruling C2).
        for (const auto& iv : currentInstVars_) {
            if (iv == n.text) {
                const Op store = instVarStoreOp(n.text);
                emitExpr(m, *n.children[0]);
                auto sym = m.internSymbol(n.text);
                if (store == Op::STORE_ONCE_INSTVAR) m.emit(Op::DUP, 0, currentLine_);
                else                                 dupUnlessDiscarded();
                m.emitWide(store, static_cast<unsigned int>(sym), currentLine_);
                return;
            }
        }
        // D19: class variable of the current method's class, written from
        // either side through STORE_CLASSVAR (see emitExpr's Assignment case).
        for (const auto& cv : currentClassVars_) {
            if (cv == n.text) {
                emitExpr(m, *n.children[0]);
                auto sym = m.internSymbol(n.text);
                dupUnlessDiscarded();
                m.emitWide(Op::STORE_CLASSVAR, static_cast<unsigned int>(sym), currentLine_);
                return;
            }
        }
        // S37: see emitExpr's Identifier case. A late store always keeps
        // its value (DUP; the caller pops a discarded one): install time may
        // turn it into STORE_ONCE_INSTVAR, which replaces the top of the
        // stack instead of popping it (pre-flight ruling C2).
        if (currentMethodLate_ && !n.text.empty()) {
            emitExpr(m, *n.children[0]);
            m.emit(Op::DUP, 0, currentLine_);
            emitLateVar(m, Op::STORE_LATE_VAR, n.text);
            return;
        }
        // F7-REPL: at module scope, a top-level assignment binds a persistent
        // global so it is visible to subsequently-compiled REPL inputs. S10:
        // the same holds inside a block of module-level code for a name that
        // no enclosing scope binds — declaring a block local there shadowed
        // the session global that reads of the name resolve to.
        if ((replMode_ && atModuleScope()) || assignsReplGlobalInBlock(n.text)) {
            emitExpr(m, *n.children[0]);
            auto sym = m.internSymbol(n.text);
            dupUnlessDiscarded();
            m.emitWide(Op::STORE_GLOBAL, static_cast<unsigned int>(sym), currentLine_);
            return;
        }
        if (reportUndeclaredInMethod(n.text)) return;
        int slot = declareLocal(n.text);
        emitExpr(m, *n.children[0]);
        dupUnlessDiscarded();
        m.emitWide(Op::STORE_LOCAL, static_cast<unsigned int>(slot), currentLine_);
        return;
    }
    emitExpr(m, n);
}

void Compiler::emitExpr(BytecodeModule& m, const Node& n) {
    // F8-1: track the current source line for instruction line-mapping.
    if (n.line > 0) currentLine_ = n.line;
    switch (n.kind) {
        case NodeKind::IntegerLit: {
            // A literal beyond the 64-bit range carries its digits (boolFlag,
            // radix in intValue) and becomes a LargeInteger constant.
            auto idx = n.boolFlag ? m.addLargeInteger(n.text, static_cast<int>(n.intValue))
                                  : m.addInteger(n.intValue);
            // BL-2: constant-pool indices may exceed 255 — emitWide prefixes
            // EXTEND words as needed, lifting the old 256-constant ceiling.
            m.emitWide(Op::PUSH_CONST, static_cast<unsigned int>(idx), currentLine_);
            return;
        }
        case NodeKind::FloatLit: {
            auto idx = m.addFloat(n.floatValue);
            m.emitWide(Op::PUSH_CONST, static_cast<unsigned int>(idx), currentLine_);
            return;
        }
        case NodeKind::StringLit: {
            auto idx = m.addString(n.text);
            m.emitWide(Op::PUSH_CONST, static_cast<unsigned int>(idx), currentLine_);
            return;
        }
        case NodeKind::SymbolLit: {
            auto idx = m.internSymbol(n.text);
            m.emitWide(Op::PUSH_CONST, static_cast<unsigned int>(idx), currentLine_);
            return;
        }
        case NodeKind::CharLit: {
            auto idx = m.addChar(n.text);
            m.emitWide(Op::PUSH_CONST, static_cast<unsigned int>(idx), currentLine_);
            return;
        }
        case NodeKind::ByteArrayLit: {
            auto idx = m.addBytes(n.text);
            m.emitWide(Op::PUSH_CONST, static_cast<unsigned int>(idx), currentLine_);
            return;
        }
        case NodeKind::TrueLit:  m.emit(Op::PUSH_TRUE, 0, currentLine_); return;
        case NodeKind::FalseLit: m.emit(Op::PUSH_FALSE, 0, currentLine_); return;
        case NodeKind::NilLit:   m.emit(Op::PUSH_NIL, 0, currentLine_); return;
        case NodeKind::Self:
            // V10: before birth there is no value to be self.
            if (prebirthModule_)
                error(prebirthPseudoVariableText("self", currentMethodClass_, currentLine_));
            m.emit(Op::PUSH_SELF, 0, currentLine_);
            return;
        // `super` as a value is self; as the receiver of a send it makes
        // that one send a SEND_SUPER (the send cases below).
        case NodeKind::Super:
            if (prebirthModule_)
                error(prebirthPseudoVariableText("super", currentMethodClass_, currentLine_));
            m.emit(Op::PUSH_SELF, 0, currentLine_);
            return;
        case NodeKind::Identifier: {
            // Captured-dict path: any ancestor scope marked this name as
            // captured by an inner block.
            if (isCaptured(n.text)) {
                auto sym = m.internSymbol(n.text);
                m.emitWide(Op::PUSH_CAPTURED, static_cast<unsigned int>(sym), currentLine_);
                return;
            }
            int slot = resolveLocal(n.text);
            if (slot >= 0) {
                m.emitWide(Op::PUSH_LOCAL, static_cast<unsigned int>(slot), currentLine_);
                return;
            }
            // F4-U5: instance variable of the current method's class.
            // Only consulted while emitting a method body (currentInstVars_
            // is populated by the MethodDecl branch in emitStatement). A
            // class-side method's instance variables are the class object's
            // own slots: read own-only, so a subclass does not see its
            // superclass's value.
            // A constant is read by PUSH_CONST_INSTVAR, which signals M14
            // when it is unset (explicit-state spec §6.2); every other
            // variable keeps its unchecked read.
            for (const auto& iv : currentInstVars_) {
                if (iv == n.text) {
                    auto sym = m.internSymbol(n.text);
                    m.emitWide(currentMethodIsClassSide_ ? Op::PUSH_OWN_INSTVAR
                               : isConstantInstVar(n.text) ? Op::PUSH_CONST_INSTVAR
                                                           : Op::PUSH_INSTVAR,
                               static_cast<unsigned int>(sym), currentLine_);
                    return;
                }
            }
            // D19 (2026-06-13): class variable of the current method's class.
            // The same `_iv_<name>` mangle as inst vars — PUSH_INSTVAR walks
            // the receiver's prototype chain via getAttribute, so an instance
            // method reading a class var finds the value installed on the
            // class object by ClassDecl emission.
            for (const auto& cv : currentClassVars_) {
                if (cv == n.text) {
                    auto sym = m.internSymbol(n.text);
                    m.emitWide(Op::PUSH_INSTVAR, static_cast<unsigned int>(sym), currentLine_);
                    return;
                }
            }
            // F4-U3: fall back to the global namespace.
            // ST-80 semantics: free identifiers in expressions resolve through
            // the scope chain, then globals. A failed runtime lookup will
            // throw "undefined global: X" with the actual name. Inside a method
            // of a script, a lowercase name that nothing declares is a typo or
            // a missing temporary (globals are capitalised; file-level
            // variables are not visible in methods): report it now instead of
            // failing when the method first runs. The REPL keeps the runtime
            // lookup, since its session variables are lowercase globals.
            // S37: in a method of a class whose chain is not known here the
            // name may be a variable the class inherits; it is resolved when
            // the method is installed, and reported there if it is not one.
            // Every such name, whatever its first character: an instance
            // variable may be named `_x` or `X`; one that is not a variable
            // becomes the global lookup (or the error) below, at install.
            if (currentMethodLate_ && !n.text.empty()) {
                emitLateVar(m, Op::PUSH_LATE_VAR, n.text);
                return;
            }
            if (!replMode_ && !currentMethodClass_.empty() && !n.text.empty()
                && std::islower(static_cast<unsigned char>(n.text[0]))) {
                error("undeclared variable '" + n.text + "' in " + currentMethodClass_
                      + " (line " + std::to_string(currentLine_) + ")");
                m.emit(Op::PUSH_NIL, 0, currentLine_);
                return;
            }
            auto symIdx = m.internSymbol(n.text);
            m.emitWide(Op::PUSH_GLOBAL, static_cast<unsigned int>(symIdx), currentLine_);
            return;
        }
        case NodeKind::Assignment: {
            // Expression-position assignment. If the name is captured, write
            // into the shared captured dict; otherwise use a local slot.
            // In both cases we DUP so the value is left on the stack as the
            // expression's result.
            // A statement whose value is discarded stores without the DUP
            // (emitStatements omits the POP). Only this node: an assignment
            // nested in its value is an expression.
            const bool discard = discardValueOf_ == &n;
            if (discard) discardValueOf_ = nullptr;
            auto dupUnlessDiscarded = [&] {
                if (discard) valueDiscarded_ = true;
                else         m.emit(Op::DUP, 0, currentLine_);
            };
            if (reportArgumentAssignment(n.text)) { m.emit(Op::PUSH_NIL, 0, currentLine_); return; }
            if (isCaptured(n.text)) {
                if (reportUndeclaredInMethod(n.text)) { m.emit(Op::PUSH_NIL, 0, currentLine_); return; }
                emitExpr(m, *n.children[0]);
                auto sym = m.internSymbol(n.text);
                dupUnlessDiscarded();
                m.emitWide(Op::STORE_CAPTURED, static_cast<unsigned int>(sym), currentLine_);
                return;
            }
            // A temporary or argument wins over an instance variable.
            if (int slot = resolveLocal(n.text); slot >= 0) {
                emitExpr(m, *n.children[0]);
                dupUnlessDiscarded();
                m.emitWide(Op::STORE_LOCAL, static_cast<unsigned int>(slot), currentLine_);
                return;
            }
            // F4-U5: instance variable of the current method's class, stored
            // by its modifier (STORE_INSTVAR, STORE_CONST_INSTVAR or
            // STORE_ONCE_INSTVAR, which always keeps its DUP: see
            // emitStatement).
            for (const auto& iv : currentInstVars_) {
                if (iv == n.text) {
                    const Op store = instVarStoreOp(n.text);
                    emitExpr(m, *n.children[0]);
                    auto sym = m.internSymbol(n.text);
                    if (store == Op::STORE_ONCE_INSTVAR) m.emit(Op::DUP, 0, currentLine_);
                    else                                 dupUnlessDiscarded();
                    m.emitWide(store, static_cast<unsigned int>(sym), currentLine_);
                    return;
                }
            }
            // D19: class variable of the current method's class. The write
            // goes to the declaring class — the object up the prototype chain
            // that owns the `_iv_<name>` slot — from an instance-side or a
            // class-side method alike (STORE_CLASSVAR), so the class, its
            // subclasses and every instance share one variable.
            for (const auto& cv : currentClassVars_) {
                if (cv == n.text) {
                    emitExpr(m, *n.children[0]);
                    auto sym = m.internSymbol(n.text);
                    dupUnlessDiscarded();
                    m.emitWide(Op::STORE_CLASSVAR, static_cast<unsigned int>(sym), currentLine_);
                    return;
                }
            }
            // S37: see the Identifier case. Always DUP, as in emitStatement
            // (pre-flight ruling C2); the caller pops a discarded value.
            if (currentMethodLate_ && !n.text.empty()) {
                emitExpr(m, *n.children[0]);
                m.emit(Op::DUP, 0, currentLine_);
                emitLateVar(m, Op::STORE_LATE_VAR, n.text);
                return;
            }
            // F7-REPL: module-scope assignment-expression binds a global, and
            // so does one in a module-level block to a name no enclosing scope
            // binds (S10; see emitStatement).
            if ((replMode_ && atModuleScope()) || assignsReplGlobalInBlock(n.text)) {
                emitExpr(m, *n.children[0]);
                auto sym = m.internSymbol(n.text);
                dupUnlessDiscarded();
                m.emitWide(Op::STORE_GLOBAL, static_cast<unsigned int>(sym), currentLine_);
                return;
            }
            if (reportUndeclaredInMethod(n.text)) { m.emit(Op::PUSH_NIL, 0, currentLine_); return; }
            int slot = declareLocal(n.text);
            emitExpr(m, *n.children[0]);
            dupUnlessDiscarded();
            m.emitWide(Op::STORE_LOCAL, static_cast<unsigned int>(slot), currentLine_);
            return;
        }
        case NodeKind::UnarySend: {
            emitExpr(m, *n.children[0]);
            auto sym = m.internSymbol(n.text);
            m.emitWide(isSuperReceiver(n) ? Op::SEND_SUPER : Op::SEND_UNARY,
                       static_cast<unsigned int>(sym), currentLine_);
            return;
        }
        case NodeKind::BinarySend: {
            // receiver, then arg, then SEND_BINARY (or a SmallInt fast-path
            // opcode that tag-checks both operands and falls back to
            // SEND_BINARY on a miss — see Op::BIN_INT_* in Opcodes.h).
            emitExpr(m, *n.children[0]);
            if (n.children.size() < 2) { error("binary send missing argument"); return; }
            emitExpr(m, *n.children[1]);
            auto sym = m.internSymbol(n.text);
            // Pick the fast opcode for the common SmallInt selectors. The
            // runtime fall-back rewrites `op` to SEND_BINARY and re-enters
            // the shared SEND handler, so user-defined `+` / `<` etc. on
            // non-Integer receivers still dispatch normally.
            Op send = Op::SEND_BINARY;
            if (isSuperReceiver(n))  send = Op::SEND_SUPER;
            else if (n.text == "+")  send = Op::BIN_INT_ADD;
            else if (n.text == "-")  send = Op::BIN_INT_SUB;
            else if (n.text == "<=") send = Op::BIN_INT_LE;
            else if (n.text == "<")  send = Op::BIN_INT_LT;
            else if (n.text == ">=") send = Op::BIN_INT_GE;
            else if (n.text == ">")  send = Op::BIN_INT_GT;
            else if (n.text == "=")  send = Op::BIN_INT_EQ;
            else if (n.text == "*")  send = Op::BIN_INT_MUL;
            else if (n.text == "\\\\") send = Op::BIN_INT_MOD;
            else if (n.text == "//") send = Op::BIN_INT_QUO;
            else if (n.text == "==") {
                // `==` is identity and is never looked up, as in Pharo
                // (ProtoObject>>== "No Lookup. Do not override"): one
                // instruction, no send (0.10.0).
                m.emit(Op::IDENTICAL, 0, currentLine_);
                return;
            }
            m.emitWide(send, static_cast<unsigned int>(sym), currentLine_);
            return;
        }
        case NodeKind::KeywordSend: {
            // 2026-05-24: doYielding: compiler-desugar. When the source
            // is exactly `<receiver> doYielding: [ :elem | <body> ]`
            // (one keyword, one arg, the arg a literal one-parameter
            // block), emit a bytecode loop using `at:` + `value:`
            // instead of dispatching `doYielding:` as a normal SEND.
            // The block's `value:` send hits the engine's inline
            // block-frame fast path (yieldable), so a `wait` inside
            // the block parks correctly mid-iteration.
            //
            // Receivers that do not support `at:` and `size` will
            // surface doesNotUnderstand at runtime — fail-fast, by
            // design. `do:` itself is untouched: callers using `do:`
            // get the unchanged polymorphic primitive.
            //
            // Any non-matching shape (variable as block, wrong
            // arity, etc.) falls through to the normal SEND_KEYWORD
            // path. Since no primitive is bound for `doYielding:`,
            // that surfaces doesNotUnderstand at runtime.
            //
            // See docs/archive/design-specs/2026-05-24-doyielding-design.md.
            if (n.text == "doYielding:" && !isSuperReceiver(n)
                && n.children.size() == 2
                && n.children[1]->kind == NodeKind::Block
                && n.children[1]->intValue == 1) {
                emitDoYieldingLoop(m, *n.children[0], *n.children[1]);
                return;
            }
            // 2026-05-24 Tier-S: inline ifTrue:/ifFalse:/ifTrue:ifFalse:/
            // and:/or:/whileTrue:/whileFalse: when their block argument(s) are
            // zero-arg block literals with no local declarations. See
            // the helper for why.
            if (tryEmitInlinedControl(m, n)) return;
            // receiver, then each arg in order, then SEND_KEYWORD
            emitExpr(m, *n.children[0]);
            for (size_t i = 1; i < n.children.size(); ++i) {
                emitExpr(m, *n.children[i]);
            }
            auto sym = m.internSymbol(n.text);
            Op kop = isSuperReceiver(n) ? Op::SEND_SUPER : Op::SEND_KEYWORD;
            if (kop == Op::SEND_KEYWORD && n.children.size() == 2) {
                // SmallInteger fast paths of the two one-keyword special
                // selectors of Pharo (0.10.0); a miss sends the keyword
                // message. rem: is not one, so it is always a send.
                if (n.text == "bitAnd:")      kop = Op::BIN_INT_AND;
                else if (n.text == "bitOr:")  kop = Op::BIN_INT_OR;
            }
            m.emitWide(kop, static_cast<unsigned int>(sym), currentLine_);
            return;
        }
        case NodeKind::CallSend: {
            // Call-form send: `recv name(p1, p2, k1=v1, k2=v2)`. AST layout:
            //   children[0]                              = receiver
            //   children[1..1+nPos]                      = positional values
            //                                              (source order)
            //   children[1+nPos..1+nPos+nNamed]          = named values
            //                                              (sorted-key order)
            //   stringList[0..nNamed-1]                  = named keys (sorted)
            //   intValue  = nPos, intValue2 = nNamed
            //
            // Stack layout we emit (top-of-stack last): receiver, then
            // positional values, then named values — same order as in the
            // children vector. The dispatcher in ExecutionEngine reads the
            // mangled selector to recover nPos / sortedKeys and pops in
            // that order. See docs/archive/design-specs/2026-06-13-protocore-call-syntax.md.
            const int nPos   = static_cast<int>(n.intValue);
            const int nNamed = static_cast<int>(n.intValue2);
            if (isSuperReceiver(n) && prebirthModule_) {
                error(prebirthPseudoVariableText("super", currentMethodClass_, currentLine_));
                m.emit(Op::PUSH_NIL, 0, currentLine_);
                return;
            }
            if (isSuperReceiver(n)) {
                // SEND_CALL has no super form; sending to self instead would
                // run the override the programmer meant to skip.
                error("a call-form send cannot have super as its receiver: super "
                      + n.text + "(...) (line " + std::to_string(currentLine_) + ")");
                m.emit(Op::PUSH_NIL, 0, currentLine_);
                return;
            }
            // Receiver, then args in children order (positionals first,
            // then named in sorted order — matches dispatcher expectation).
            emitExpr(m, *n.children[0]);
            for (int i = 0; i < nPos + nNamed; ++i) {
                emitExpr(m, *n.children[1 + i]);
            }
            // Mangled selector: `<name>#<nPos>[#<sortedKey1>...]`.
            std::string mangled = n.text;
            mangled += '#';
            mangled += std::to_string(nPos);
            for (int i = 0; i < nNamed; ++i) {
                mangled += '#';
                mangled += n.stringList[i];
            }
            auto sym = m.internSymbol(mangled);
            m.emitWide(Op::SEND_CALL, static_cast<unsigned int>(sym),
                       currentLine_);
            return;
        }
        case NodeKind::Cascade: {
            // children[0] is the receiver; children[1..] are partial sends.
            // Every message of a cascade to super is a super send.
            const bool toSuper = isSuperReceiver(n);
            emitExpr(m, *n.children[0]);
            int tmp = declareHiddenLocal("__cascade_tmp_" + std::to_string(scopes_.back().nextSlot));
            for (size_t i = 1; i < n.children.size(); ++i) {
                auto& msg = *n.children[i];
                // For all but the last partial, duplicate receiver before evaluating the send,
                // then POP the result. For the last partial we keep the result.
                bool isLast = (i + 1 == n.children.size());
                m.emit(Op::DUP, 0, currentLine_); // duplicate receiver for this send
                // emit args; receiver is already on stack just below the args
                if (msg.kind == NodeKind::UnarySend) {
                    auto sym = m.internSymbol(msg.text);
                    m.emitWide(toSuper ? Op::SEND_SUPER : Op::SEND_UNARY,
                               static_cast<unsigned int>(sym), currentLine_);
                } else if (msg.kind == NodeKind::BinarySend) {
                    if (msg.children.empty()) { error("cascade binary missing arg"); }
                    else emitExpr(m, *msg.children[0]);
                    auto sym = m.internSymbol(msg.text);
                    m.emitWide(toSuper ? Op::SEND_SUPER : Op::SEND_BINARY,
                               static_cast<unsigned int>(sym), currentLine_);
                } else if (msg.kind == NodeKind::KeywordSend) {
                    for (auto& a : msg.children) emitExpr(m, *a);
                    auto sym = m.internSymbol(msg.text);
                    m.emitWide(toSuper ? Op::SEND_SUPER : Op::SEND_KEYWORD,
                               static_cast<unsigned int>(sym), currentLine_);
                } else {
                    error("unexpected node in cascade");
                }
                if (isLast) {
                    // stack: [receiver, last_result]; stash result, pop receiver, push result back
                    m.emitWide(Op::STORE_LOCAL, static_cast<unsigned int>(tmp), currentLine_);
                    m.emit(Op::POP, 0, currentLine_);            // discard receiver
                    m.emitWide(Op::PUSH_LOCAL, static_cast<unsigned int>(tmp), currentLine_);
                } else {
                    m.emit(Op::POP, 0, currentLine_);            // discard this result, keep receiver
                }
            }
            return;
        }
        case NodeKind::ArrayLit:
        case NodeKind::DynArrayLit:
        case NodeKind::ValueSeqLit: {
            // COL-a: collection literals lower to a sequence of element
            // pushes followed by MAKE_ARRAY N. The MAKE_ARRAY engine handler
            // pops the N values (oldest-first → element 0) and pushes a fresh
            // Array instance.
            //
            //   #(...) — the parser only admits compile-time literals
            //            (IntegerLit/FloatLit/StringLit/SymbolLit; a bare
            //            identifier was already turned into a SymbolLit). Each
            //            child is therefore an ordinary literal expression and
            //            emitExpr emits a single PUSH_CONST for it.
            //   {...}  — each child is an arbitrary expression evaluated at
            //            runtime; emitExpr emits whatever it needs.
            //
            // Explicit state II (addendum §5.3, C2): a literal `#(...)` ends
            // with MAKE_LITERAL_ARRAY N instead, a read-only Array that
            // creates no mutable; a nested literal is an ArrayLit child, so
            // it is read-only too. A brace keeps MAKE_ARRAY (a mutable Array).
            //
            // Explicit state II (addendum §5.6, C5, D78): a value literal
            // `#{...}` evaluates its children as a brace does and ends with
            // MAKE_VALUE_SEQUENCE N, one immutable ValueSequence birth.
            for (const auto& child : n.children) {
                if (child) emitExpr(m, *child);
            }
            m.emitWide(n.kind == NodeKind::ArrayLit      ? Op::MAKE_LITERAL_ARRAY
                       : n.kind == NodeKind::ValueSeqLit ? Op::MAKE_VALUE_SEQUENCE
                                                         : Op::MAKE_ARRAY,
                       static_cast<unsigned int>(n.children.size()),
                       currentLine_);
            return;
        }
        case NodeKind::Block: {
            // The outer code around a block literal stays on the line the
            // block starts on: at the body's last line it took a breakpoint
            // meant for the body's last statement.
            const int blockLine = currentLine_;
            auto sub = compileBlockModule(n, /*deoptBoundary=*/false, nullptr);
            size_t blkIdx = m.addBlockModule(std::move(sub));
            currentLine_ = blockLine;
            // Explicit state II (addendum §5.2, C1): a block that reads a
            // sealed name of the scope whose frame makes it is preceded by
            // the seal of that scope's environment (only the first one an
            // activation runs builds it). Never in a de-optimised copy: its
            // analysis has no seal points, and its frame is not the scope's.
            if (auto sp = analysis_.sealPoints.find(&n); sp != analysis_.sealPoints.end()) {
                const Scope& fs = scopes_.back();
                if (fs.sealEntry >= 0 && fs.astNode == sp->second)
                    m.emitWide(Op::SEAL_CAPTURED, static_cast<unsigned int>(fs.sealEntry),
                               currentLine_);
            }
            m.emitWide(Op::PUSH_BLOCK, static_cast<unsigned int>(blkIdx), currentLine_);
            return;
        }
        case NodeKind::ThisContext:
            // V10 first (pre-flight ruling C23): in a pre-birth initialize
            // the reason is the missing value, not D17.
            if (prebirthModule_)
                error(prebirthPseudoVariableText("thisContext", currentMethodClass_, currentLine_));
            else
                error("thisContext is not supported in protoST (it is reserved; see STATUS D17)");
            m.emit(Op::PUSH_NIL, 0, currentLine_);
            return;
        default:
            error("expression kind not yet supported");
            m.emit(Op::PUSH_NIL, 0, currentLine_);
            return;
    }
}

std::unique_ptr<BytecodeModule>
Compiler::compileBlockModule(const Node& n, bool deoptBoundary,
                             std::vector<std::pair<std::string, int>>* boxedOut) {
    auto sub = std::make_unique<BytecodeModule>();
    // A block inside a method sends `super` on behalf of that method's
    // class (Pharo allows super in blocks).
    if (!currentMethodClass_.empty()) sub->setDefiningClass(currentMethodClass_);
    // open fresh scope for block
    scopes_.emplace_back();
    {
        auto& s = scopes_.back();
        s.astNode = &n;
        s.deoptBoundary = deoptBoundary;
        loadCapturedNames(s, n);
    }
    reportDuplicateNames(n.stringList, 0, "a block");
    int nArgs = static_cast<int>(n.intValue);
    sub->setArgCount(nArgs);
    // declare args first (slots 0..nArgs-1), then locals
    for (size_t i = 0; i < n.stringList.size(); ++i) {
        declareLocal(n.stringList[i]);
        if (static_cast<int>(i) < nArgs) scopes_.back().args.insert(n.stringList[i]);
    }
    // A block that declares captured names opens its own captured
    // dict (see emitCaptureProlog). The block's stringList is all
    // args+locals; the first nArgs entries are the arguments.
    emitCaptureProlog(*sub, /*isMethod=*/false, n.stringList,
                      /*nArgs=*/nArgs, /*argNameOffset=*/0);
    // emit body statements; last value implicitly returned
    if (n.children.empty()) sub->emit(Op::PUSH_NIL, 0, currentLine_);
    emitStatements(*sub, n.children, 0, n.children.size());
    sub->emit(Op::RETURN_TOP, 0, currentLine_);
    if (boxedOut) *boxedOut = scopes_.back().boxed;
    recordLocalNames(*sub);
    sub->routeSharedLocals();
    sub->setDebugName(currentMethodDebugName_.empty()
                          ? std::string("<block>")
                          : "[] in " + currentMethodDebugName_);
    scopes_.pop_back();
    return sub;
}

void Compiler::compileDeoptBlock(BytecodeModule& m, const Node& blk, size_t blockIdx,
                                 std::vector<std::pair<std::string, int>>& boxedOut) {
    // The copy is a real block, so the closure analysis is redone for it
    // with nothing inlined: a block nested in it that the enclosing code
    // inlines is a real block here, and the variables of the copy that such
    // a block uses must be captured. Names the copy takes from the enclosing
    // scopes resolve through those scopes (isCaptured): captured ones through
    // the captured dict, which is the box's parent, and frame locals through
    // the box. The enclosing code was compiled first, so it reported any
    // compile error in these statements already; the copy's are dropped.
    ScopeAnalysis cold;
    {
        ScopeWalker enclosing;
        const bool saved = t_analyseWithoutInlining;
        t_analyseWithoutInlining = true;
        walkBlockScope(blk, enclosing, cold, &classes_);
        t_analyseWithoutInlining = saved;
    }
    cold.moduleCaptured = analysis_.moduleCaptured;
    std::swap(analysis_, cold);
    const std::size_t errorCount = errors_.size();
    const int line = currentLine_;
    ++deoptDepth_;
    auto sub = compileBlockModule(blk, /*deoptBoundary=*/true, &boxedOut);
    --deoptDepth_;
    currentLine_ = line;
    // Dropping the copy's errors is sound because every de-optimised copy
    // has an inlined twin: the enclosing code compiled the same statements
    // first, with the blocks it inlines inlined, and reported their errors.
    // The copy is never more permissive than the twin, only stricter (a
    // block inlined in the twin can be a real block in the copy), so a
    // refusal only the copy would make, such as M2 for that block, is not
    // one the source deserves. Install-time resolution relies on the same
    // twin (object_prims.cpp, LateSite::inDeoptCopy).
    errors_.resize(errorCount);
    std::swap(analysis_, cold);
    sub->setDebugName(sub->debugName() + " (not inlined)");
    sub->setDeoptCopy(true);
    m.replaceBlockModule(blockIdx, std::move(sub));
}

// Inside a method, assigning to a name that is not an argument, temporary,
// block parameter, instance or class variable is a compile error, as in Pharo;
// declaring it implicitly let a typo (`cuont := count + 1`) leave the real
// variable unchanged. Top-level scripts keep implicit globals.
// Record a class declaration's instance-variable names on the class object on
// top of the stack (reflection: instVarNames, instVarAt:, deepCopy).
std::unique_ptr<BytecodeModule>
Compiler::compilePrebirthInitialize(const Node& n, const std::vector<std::string>& layout) {
    auto sub = std::make_unique<BytecodeModule>();
    scopes_.emplace_back();
    {
        auto& s = scopes_.back();
        s.astNode = &n;
        loadCapturedNames(s, n);
    }
    // Slot 0 = self (the class: no code reads it, V10, but a class
    // variable's lookup starts there); slots 1..n = the fields, received as
    // arguments but assignable; then the method's temporaries.
    declareLocal("self");
    std::vector<std::string> names{n.stringList[0]};
    for (const auto& f : layout) {
        if (resolveLocal(f) >= 0) continue;   // a duplicate name, reported at declaration
        declareLocal(f);
        names.push_back(f);
    }
    for (size_t i = 1; i < n.stringList.size(); ++i) {
        for (const auto& f : layout)
            if (f == n.stringList[i])
                error("'" + f + "' is already defined as an instance variable of "
                      + n.text + " (in " + n.text + ">>initialize)");
        declareLocal(n.stringList[i]);
        names.push_back(n.stringList[i]);
    }
    const int nFields = static_cast<int>(layout.size());
    sub->setArgCount(nFields + 1);
    // A field a block captures is copied into the captured dictionary.
    emitCaptureProlog(*sub, /*isMethod=*/true, names, /*nArgs=*/nFields, /*argNameOffset=*/1);

    BytecodeModule* const enclosing = prebirthModule_;
    prebirthModule_ = sub.get();
    const bool endsWithReturn = !n.children.empty() && n.children.back()->kind == NodeKind::Return;
    const bool lastLeftValue =
        emitStatements(*sub, n.children, 0, n.children.size(), !endsWithReturn);
    if (!endsWithReturn && !n.children.empty() && lastLeftValue)
        sub->emit(Op::POP, 0, currentLine_);
    // The epilogue: each field through its binding, then RETURN_FIELDS.
    const std::size_t epilogue = sub->pos();
    for (const auto& f : layout) {
        if (isCaptured(f)) {
            auto sym = sub->internSymbol(f);
            sub->emitWide(Op::PUSH_CAPTURED, static_cast<unsigned int>(sym), currentLine_);
        } else {
            sub->emitWide(Op::PUSH_LOCAL, static_cast<unsigned int>(resolveLocal(f)), currentLine_);
        }
    }
    sub->emitWide(Op::RETURN_FIELDS, static_cast<unsigned int>(nFields), currentLine_);
    prebirthModule_ = enclosing;
    // Every `^` jumps to it: the operand counts words from the one after the
    // JUMP word, which follows two EXTEND words.
    for (const std::size_t exit : sub->prebirthExits())
        sub->patchWideArg(exit, 2, static_cast<unsigned int>(
            (epilogue - (exit + 3 * kInstrSize)) / kInstrSize));
    sub->setPrebirth(true);
    sub->setPrebirthFields(layout);
    sub->setPrebirthEpilogue(epilogue);

    recordLocalNames(*sub);
    sub->routeSharedLocals();
    sub->setDebugName(n.text + ">>initialize");
    sub->setDefiningClass(n.text);
    // The method's own temporaries (the fields are the class's variables).
    if (currentMethodLate_)
        sub->setLateBinding(replMode_, std::vector<std::string>(n.stringList.begin() + 1,
                                                                n.stringList.end()));
    scopes_.pop_back();
    return sub;
}

void Compiler::enterMethodClass(const Node& n) {
    currentMethodClass_       = n.text;
    currentMethodIsClassSide_ = n.boolFlag;
    currentMethodSelector_    = n.stringList.empty() ? std::string() : n.stringList[0];
    if (classes_.find(n.text) != classes_.end()) {
        currentInstVars_  = instVarsThroughChain(classes_, n.text, n.boolFlag);
        currentClassVars_ = resolveClassVarsFor(n.text);
    } else {
        currentInstVars_.clear();
        currentClassVars_.clear();
    }
    currentMethodLate_ = !chainFullyKnown(classes_, n.text);
    auto cls = classes_.find(n.text);
    currentMethodIsValue_ = !n.boolFlag && cls != classes_.end() && cls->second.isValue;
}

void Compiler::leaveMethodClass() {
    currentMethodClass_.clear();
    currentInstVars_.clear();
    currentClassVars_.clear();
    currentMethodIsClassSide_ = false;
    currentMethodLate_        = false;
    currentMethodIsValue_     = false;
    currentMethodSelector_.clear();
}

bool Compiler::insideRealBlock() const {
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        if (isMethodScope(*it)) return false;
        if (!it->deoptBoundary) return true;
    }
    return false;
}

bool Compiler::isConstantInstVar(const std::string& name) const {
    // A class-side method's instance variables are class-instance variables,
    // which take no modifiers (plan ruling G1).
    return !currentMethodIsClassSide_
           && modifierThroughChain(currentMethodClass_, name) == IvarModifier::Constant;
}

Op Compiler::instVarStoreOp(const std::string& name) {
    // A class-side method's instance variables are the class object's own
    // (class-instance variables), which take no modifiers (plan ruling G1).
    if (currentMethodIsClassSide_) return Op::STORE_INSTVAR;
    // V12 (spec §5.5): a field of a value is complete at birth. (The
    // pre-birth initialize binds its fields as temporaries, so its
    // assignments never reach here.)
    if (currentMethodIsValue_) {
        bool derived = false;
        std::unordered_set<std::string> seen;
        for (std::string cur = currentMethodClass_; !cur.empty() && seen.insert(cur).second;) {
            auto it = classes_.find(cur);
            if (it == classes_.end() || !it->second.isValue) break;
            const auto& d = it->second.valueDerived;
            if (std::find(d.begin(), d.end(), name) != d.end()) { derived = true; break; }
            cur = it->second.superclassName;
        }
        error(valueFieldAssignmentText(name, currentMethodClass_, derived, currentLine_));
        return Op::STORE_INSTVAR;
    }
    switch (modifierThroughChain(currentMethodClass_, name)) {
        case IvarModifier::Constant:
            // A de-optimised copy inlines nothing, so a block the enclosing
            // code inlined can be a real block in it; the enclosing code,
            // compiled first, already judged the assignment, and the copy's
            // errors are dropped (compileDeoptBlock). The copy stores the
            // constant as the inlined code does.
            if (currentMethodSelector_ != "initialize")
                error(assignmentRefusalText(AssignmentRefusal::ConstantOutsideInitialize, name,
                                            currentMethodClass_, currentLine_));
            else if (insideRealBlock())
                error(assignmentRefusalText(AssignmentRefusal::ConstantInsideBlock, name,
                                            currentMethodClass_, currentLine_));
            return Op::STORE_CONST_INSTVAR;
        case IvarModifier::Atomic:
            error(assignmentRefusalText(AssignmentRefusal::AtomicAssigned, name,
                                        currentMethodClass_, currentLine_));
            return Op::STORE_INSTVAR;
        case IvarModifier::WriteOnce:
            // Allowed anywhere (spec §6.3): a CAS from unset, judged by the
            // installed value's = when it finds the variable set.
            return Op::STORE_ONCE_INSTVAR;
        default:
            return Op::STORE_INSTVAR;
    }
}

// S37: an instance or class variable of a class whose chain the compiler
// cannot see. The operand names the variable; `__installMethod:as:` and
// `__installClassMethod:as:` turn the instruction into the access the class
// declares (PUSH_INSTVAR, PUSH_OWN_INSTVAR, STORE_INSTVAR, STORE_CLASSVAR) or
// signal `undeclared variable` when the class has no such variable, before
// the method can run (object_prims.cpp, resolveLateVariables).
void Compiler::emitLateVar(BytecodeModule& m, Op op, const std::string& name) {
    auto sym = m.internSymbol(name);
    m.emitWide(op, static_cast<unsigned int>(sym), currentLine_);
}

// Explicit-state spec §5.1, plan decision D-a: a textual valueSubclass:
// declaration builds the class (`__valueSubclassNamed:`, which reuses a value
// class of that name and superclass, or `__valueSubclass:uses:`), then declares
// it with ONE `__declareValueClass:fields:derived:` send, which records the
// fields and applies the declaration checks before anything is recorded, then
// initializes the class variables and binds the class. A refused declaration
// stops before the STORE_GLOBAL, so no half-built class is bound. The stack
// holds the class throughout, as in the plain form.
void Compiler::emitValueClassDecl(BytecodeModule& m, const Node& n) {
    const std::string superName = n.stringList.empty() ? std::string("Object") : n.stringList[0];
    const size_t ivCount = static_cast<size_t>(n.intValue);
    auto joined = [](auto first, auto last) {
        std::string out;
        for (auto it = first; it != last; ++it) {
            if (!out.empty()) out += ' ';
            out += *it;
        }
        return out;
    };
    auto pushString = [&](const std::string& text) {
        m.emitWide(Op::PUSH_CONST, static_cast<unsigned int>(m.addString(text)), currentLine_);
    };
    auto send = [&](const char* selector) {
        m.emitWide(Op::SEND_KEYWORD, static_cast<unsigned int>(m.internSymbol(selector)),
                   currentLine_);
    };
    m.emitWide(Op::PUSH_GLOBAL, static_cast<unsigned int>(m.internSymbol(superName)), currentLine_);
    if (!n.children.empty() && n.children[0]) {
        m.emitWide(Op::PUSH_CONST, static_cast<unsigned int>(m.internSymbol(n.text)), currentLine_);
        emitExpr(m, *n.children[0]);
        send("__valueSubclass:uses:");
    } else {
        pushString(n.text);
        send("__valueSubclassNamed:");
    }
    m.emitWide(Op::PUSH_GLOBAL, static_cast<unsigned int>(m.internSymbol(superName)), currentLine_);
    pushString(joined(n.stringList.begin() + 1, n.stringList.begin() + 1 + static_cast<long>(ivCount)));
    pushString(joined(n.derivedNames.begin(), n.derivedNames.end()));
    send("__declareValueClass:fields:derived:");
    if (n.stringList.size() > 1 + ivCount) {
        pushString(joined(n.stringList.begin() + 1 + static_cast<long>(ivCount), n.stringList.end()));
        send("__initClassVars:");
    }
    m.emit(Op::DUP, 0, currentLine_);
    m.emitWide(Op::STORE_GLOBAL, static_cast<unsigned int>(m.internSymbol(n.text)), currentLine_);
}

bool Compiler::hasIvarModifiers(const Node& classDecl) {
    for (IvarModifier mod : classDecl.ivarModifiers)
        if (mod != IvarModifier::Plain) return true;
    return false;
}

void Compiler::emitSetInstVarNames(BytecodeModule& m, const Node& classDecl) {
    const size_t ivCount = static_cast<size_t>(classDecl.intValue);
    if (ivCount == 0) return;
    std::vector<std::string> declared;
    std::string names;
    for (size_t i = 0; i < ivCount && 1 + i < classDecl.stringList.size(); ++i) {
        if (i > 0) names += ' ';
        names += classDecl.stringList[1 + i];
        declared.push_back(classDecl.stringList[1 + i]);
    }
    auto namesIdx = m.addString(names);
    m.emitWide(Op::PUSH_CONST,   static_cast<unsigned int>(namesIdx), currentLine_);
    // A declaration without modifiers keeps the one-argument form, so its
    // listing is the one it always was.
    if (!hasIvarModifiers(classDecl)) {
        auto selIdx = m.internSymbol("__setInstVarNames:");
        m.emitWide(Op::SEND_KEYWORD, static_cast<unsigned int>(selIdx), currentLine_);
        return;
    }
    // Plan decision D-a: the modifiers travel as the class records them,
    // `kind:name` words for the non-plain variables.
    auto kindsIdx = m.addString(encodeModifiers(declared, classDecl.ivarModifiers));
    auto selIdx   = m.internSymbol("__setInstVarNames:modifiers:");
    m.emitWide(Op::PUSH_CONST,   static_cast<unsigned int>(kindsIdx), currentLine_);
    m.emitWide(Op::SEND_KEYWORD, static_cast<unsigned int>(selIdx), currentLine_);
}

// A method's or block's arguments and temporaries must have distinct names.
void Compiler::reportDuplicateNames(const std::vector<std::string>& names, size_t from,
                                    const std::string& where) {
    std::unordered_set<std::string> seen;
    for (size_t i = from; i < names.size(); ++i)
        if (!seen.insert(names[i]).second)
            error("'" + names[i] + "' is declared twice in " + where);
}

bool Compiler::reportArgumentAssignment(const std::string& name) {
    // Resolve the name as a read would, then ask whether that binding is an
    // argument: a declared one, or the argument of an inlined block (a to:do:
    // loop variable, an ifNotNil: arm's argument) bound in that very scope
    // and not hidden by an inlined block's temporary of the same name.
    bool isArgument = false;
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        if (auto f = it->slots.find(name); f != it->slots.end()) {
            isArgument = it->args.count(name) != 0;
            for (const auto& a : inlinedLoopArgs_)
                if (a.scope == &*it && a.name == name && a.slot == f->second) isArgument = true;
            break;
        }
        if (isMethodScope(*it)) break;
    }
    if (!isArgument) return false;
    error("cannot assign to the argument '" + name + "' (line "
          + std::to_string(currentLine_) + "); arguments are read-only");
    return true;
}

bool Compiler::reportUndeclaredInMethod(const std::string& name) {
    if (currentMethodClass_.empty() || resolveLocal(name) >= 0) return false;
    error("undeclared variable '" + name + "' in " + currentMethodClass_
          + " (line " + std::to_string(currentLine_)
          + "); declare it as a temporary: | " + name + " |"
          + " (if this line belongs to the top level, end the method before it with a blank line)");
    return true;
}

bool Compiler::assignsReplGlobalInBlock(const std::string& name) const {
    if (!replMode_ || atModuleScope()) return false;
    for (const auto& s : scopes_) {
        if (s.astNode && (s.astNode->kind == NodeKind::MethodDecl ||
                          s.astNode->kind == NodeKind::CallMethodDecl))
            return false;   // inside a method body: method temporaries apply
    }
    return resolveLocal(name) < 0;
}

// A slot the compiler itself uses (a deopt box, a loop counter, the sealed
// environment, ...). It is recorded under `name` for the listings and the
// debugger, but outside the scope's name table, so no identifier of the
// program reaches it: a user temporary spelled the same way is a different
// slot. The same hidden name in one frame answers the same slot.
int Compiler::declareHiddenLocal(const std::string& name) {
    auto& s = scopes_.back();
    auto it = s.hiddenSlots.find(name);
    if (it != s.hiddenSlots.end()) return it->second;
    int slot = s.nextSlot++;
    s.hiddenSlots[name] = slot;
    return slot;
}

int Compiler::declareLocal(const std::string& name) {
    auto& s = scopes_.back();
    auto it = s.slots.find(name);
    if (it != s.slots.end()) return it->second;
    int slot = s.nextSlot++;
    s.slots[name] = slot;
    return slot;
}

// A method body is a lexical boundary: its blocks close over the method's
// temporaries and arguments, never over the file-level variables of the
// module that declares it (as in Smalltalk, where a method cannot see a
// workspace's temporaries). Name lookups stop at the innermost method scope.
bool Compiler::isMethodScope(const Scope& s) {
    return s.astNode && (s.astNode->kind == NodeKind::MethodDecl ||
                         s.astNode->kind == NodeKind::CallMethodDecl);
}

int Compiler::resolveLocal(const std::string& name) const {
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        auto f = it->slots.find(name);
        if (f != it->slots.end()) return f->second;
        if (isMethodScope(*it)) break;
    }
    return -1;
}

bool Compiler::isCaptured(const std::string& name) const {
    // A name is captured-at-use if some enclosing scope marked it as captured
    // by an inner block. Walk innermost-first; honour shadowing: if a closer
    // scope already binds this name as a non-captured local slot, that wins
    // and the use is NOT captured.
    //
    // Past a de-optimised copy of an inlined block (deoptBoundary), a local
    // slot of an enclosing scope belongs to another frame: the copy reaches
    // it through its box, as a captured name. It is recorded on the boundary
    // nearest the slot's scope.
    //
    // A sealed name (explicit state II, addendum §5.2) is a frame local of
    // its scope: a local in the scope's own code, captured (read through the
    // sealed environment) in a real block nested in it, and boxed like any
    // frame local in a de-optimised copy made in the scope's frame (the copy
    // may run before the environment is sealed).
    const Scope* boundary = nullptr;
    const Scope* inner = nullptr;   // the scope visited just before `it`
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        if (it->capturedNames.count(name) != 0) return true;
        if (auto f = it->slots.find(name); f != it->slots.end()) {
            if (inner && !inner->deoptBoundary && it->sealedNames.count(name) != 0)
                return true;
            if (!boundary) return false;
            bool known = false;
            for (const auto& [n, slot] : boundary->boxed) known = known || n == name;
            if (!known) boundary->boxed.emplace_back(name, f->second);
            return true;
        }
        if (isMethodScope(*it)) break;
        if (it->deoptBoundary) boundary = &*it;
        inner = &*it;
    }
    return false;
}

void Compiler::loadCapturedNames(Scope& s, const Node& n) const {
    auto it = analysis_.capturedByScope.find(&n);
    if (it == analysis_.capturedByScope.end()) return;
    auto sealed = analysis_.sealableByScope.find(&n);
    if (sealed != analysis_.sealableByScope.end() && sealed->second)
        s.sealedNames = it->second;
    else
        s.capturedNames = it->second;
}

void Compiler::recordLocalNames(BytecodeModule& m) const {
    // The innermost scope's `slots` map is name->slot; invert it into a
    // slot-indexed vector sized to the highest slot in use. Captured names
    // live in the closure dict rather than a local slot, but they never
    // appear in `slots`, so the inversion only covers real local slots.
    const auto& s = scopes_.back();
    std::vector<std::string> names(static_cast<size_t>(s.nextSlot));
    // Hidden slots first: a program name bound to one (an inlined loop
    // variable still in scope) names it instead.
    for (const auto& [name, slot] : s.hiddenSlots) {
        if (slot >= 0 && static_cast<size_t>(slot) < names.size())
            names[static_cast<size_t>(slot)] = name;
    }
    for (const auto& [name, slot] : s.slots) {
        if (slot >= 0 && static_cast<size_t>(slot) < names.size())
            names[static_cast<size_t>(slot)] = name;
    }
    m.setLocalNames(std::move(names));
}

void Compiler::emitCaptureProlog(BytecodeModule& m, bool isMethod,
                                 const std::vector<std::string>& argNames,
                                 int nArgs, int argNameOffset) {
    auto& s = scopes_.back();
    // Explicit state II (addendum §5.2, C1): a sealed scope has no prologue.
    // Its captured names stay in their frame locals; its seal entry lists
    // them, in declaration order, for the SEAL_CAPTURED emitted before each
    // block that reads one (the Block case of emitExpr).
    if (!s.sealedNames.empty()) {
        BytecodeModule::SealEntry e;
        e.rootParent = isMethod;
        for (size_t i = static_cast<size_t>(argNameOffset); i < argNames.size(); ++i) {
            if (s.sealedNames.count(argNames[i]) == 0) continue;
            const int slot = resolveLocal(argNames[i]);
            if (slot < 0) continue;   // defensive: the analysis saw it declared
            e.names.emplace_back(static_cast<uint32_t>(m.internSymbol(argNames[i])),
                                 static_cast<uint32_t>(slot));
        }
        e.sealedSlot = declareHiddenLocal("__sealed__");
        s.sealEntry = static_cast<int>(m.addSealEntry(std::move(e)));
        return;
    }
    if (s.capturedNames.empty()) return;
    // The names this scope DECLARES (arguments and temporaries) that inner
    // blocks capture. Each activation needs its own binding for them.
    std::vector<std::pair<std::string, bool>> declared;   // (name, isArgument)
    for (size_t i = static_cast<size_t>(argNameOffset); i < argNames.size(); ++i) {
        if (s.capturedNames.count(argNames[i]) == 0) continue;
        declared.emplace_back(argNames[i],
                              static_cast<int>(i) - argNameOffset < nArgs);
    }
    // A method gets a fresh root captured dict. A block that declares captured
    // names gets a fresh dict whose parent is the dict it inherited through
    // PUSH_BLOCK (MAKE_CAPTURED 1): each activation -- each loop iteration of
    // `to:do:`, each call of a block factory -- then has its own binding,
    // while names of enclosing activations are still reached through the
    // parent chain (the scope chain is the prototype chain). A block that
    // declares none keeps the inherited dict.
    if (isMethod) {
        m.emit(Op::MAKE_CAPTURED, 0, currentLine_);
    } else if (!declared.empty()) {
        m.emit(Op::MAKE_CAPTURED, 1, currentLine_);
    } else {
        return;
    }
    // Bind every declared captured name in this activation's own dict: an
    // argument with its incoming value, a temporary with nil. DEFINE_CAPTURED
    // creates the binding here even when an enclosing activation binds the
    // same name (shadowing), and a later write from an inner block then finds
    // this activation as the owner (STORE_CAPTURED writes to the dict that
    // owns the name).
    for (const auto& [name, isArgument] : declared) {
        auto sym = m.internSymbol(name);
        if (isArgument) {
            int slot = resolveLocal(name);
            if (slot < 0) continue;  // defensive — should always resolve
            m.emitWide(Op::PUSH_LOCAL, static_cast<unsigned int>(slot), currentLine_);
        } else {
            m.emit(Op::PUSH_NIL, 0, currentLine_);
        }
        m.emitWide(Op::DEFINE_CAPTURED, static_cast<unsigned int>(sym), currentLine_);
    }
}

// 2026-05-24: Emit the bytecode loop for `<recv> doYielding: [ :elem | body ]`.
//
// Layout (offsets in 2-byte instruction units; assumes no EXTEND-widened
// opcodes in the loop body — see "Constraints" below):
//
//   [ receiver expr ... ]
//   STORE_LOCAL coll                    ; cache receiver in a fresh local
//   PUSH_LOCAL coll
//   SEND_UNARY size
//   STORE_LOCAL n                       ; n := coll size
//   PUSH_CONST 1                        ; (1 added to constant pool)
//   STORE_LOCAL i
// LOOP_TEST:
//   PUSH_LOCAL i
//   PUSH_LOCAL n
//   SEND_BINARY <=
//   JUMP_IF_FALSE -> LOOP_END           ; patched once body length is known
//   PUSH_LOCAL coll
//   PUSH_LOCAL i
//   SEND_KEYWORD at:
//   [ block expr ... ]                  ; emits PUSH_BLOCK
//   SEND_KEYWORD value:                 ; yieldable — engine inline frame push
//   POP                                  ; discard block result
//   PUSH_LOCAL i
//   PUSH_CONST 1
//   SEND_BINARY +
//   STORE_LOCAL i
//   JUMP_BACK -> LOOP_TEST              ; backward offset
// LOOP_END:
//   PUSH_LOCAL coll                     ; do:'s return value is the receiver
//
// Constraints (v1):
//   * The forward JUMP_IF_FALSE and the backward JUMP_BACK use 8-bit args.
//     If the body grows past 255 instructions, the compiler will detect it
//     (`bytePos` arithmetic) and surface an error. Both offsets are well
//     under that bound for realistic loop bodies.
//   * `instrStartPc()` is consulted to convert byte positions back into
//     instruction indices — that handles any EXTEND prefixes inside the
//     body's nested expressions (e.g. a STORE_LOCAL with slot index > 255
//     in the block body) by counting them as one logical instruction.
void Compiler::emitDoYieldingLoop(BytecodeModule& m,
                                  const ast::Node& receiverNode,
                                  const ast::Node& blockNode) {
    // Reserve fresh locals — mangled with the next-slot count so each
    // nested doYielding: in the same scope gets distinct names.
    int baseSlot = scopes_.back().nextSlot;
    int slotColl = declareHiddenLocal("__dy_coll_" + std::to_string(baseSlot));
    int slotBlk  = declareHiddenLocal("__dy_blk_"  + std::to_string(baseSlot));
    int slotN    = declareHiddenLocal("__dy_n_"    + std::to_string(baseSlot));
    int slotI    = declareHiddenLocal("__dy_i_"    + std::to_string(baseSlot));

    // The interned `1` constant — reused for the i++ at loop tail.
    size_t oneConstIdx = m.addInteger(1);

    // ---- Setup: coll := receiver; blk := the block (hoisted, 1 PUSH_BLOCK
    // for the whole loop instead of one per iter); n := coll size; i := 1.
    emitExpr(m, receiverNode);
    m.emitWide(Op::STORE_LOCAL, static_cast<unsigned int>(slotColl), currentLine_);
    emitExpr(m, blockNode);  // → PUSH_BLOCK
    m.emitWide(Op::STORE_LOCAL, static_cast<unsigned int>(slotBlk),  currentLine_);
    m.emitWide(Op::PUSH_LOCAL,  static_cast<unsigned int>(slotColl), currentLine_);
    m.emitWide(Op::SEND_UNARY,  static_cast<unsigned int>(m.internSymbol("size")), currentLine_);
    m.emitWide(Op::STORE_LOCAL, static_cast<unsigned int>(slotN),    currentLine_);
    m.emitWide(Op::PUSH_CONST,  static_cast<unsigned int>(oneConstIdx), currentLine_);
    m.emitWide(Op::STORE_LOCAL, static_cast<unsigned int>(slotI),    currentLine_);

    // ---- LOOP_TEST:
    const size_t loopTest = m.pos();

    m.emitWide(Op::PUSH_LOCAL, static_cast<unsigned int>(slotI), currentLine_);
    m.emitWide(Op::PUSH_LOCAL, static_cast<unsigned int>(slotN), currentLine_);
    m.emitWide(Op::SEND_BINARY,
               static_cast<unsigned int>(m.internSymbol("<=")), currentLine_);

    // JUMP_IF_FALSE to LOOP_END, resolved by closeLoop.
    const size_t jumpFalse = emitForwardJump(m, Op::JUMP_IF_FALSE);

    // ---- Body:  blk value: (coll at: i)
    // Stack discipline: SEND_KEYWORD `value:` pops 1 arg then receiver from
    // top — so receiver (the block) must be pushed FIRST, then the arg.
    m.emitWide(Op::PUSH_LOCAL, static_cast<unsigned int>(slotBlk),  currentLine_);
    m.emitWide(Op::PUSH_LOCAL, static_cast<unsigned int>(slotColl), currentLine_);
    m.emitWide(Op::PUSH_LOCAL, static_cast<unsigned int>(slotI),    currentLine_);
    m.emitWide(Op::SEND_KEYWORD,
               static_cast<unsigned int>(m.internSymbol("at:")), currentLine_);
    m.emitWide(Op::SEND_KEYWORD,
               static_cast<unsigned int>(m.internSymbol("value:")), currentLine_);
    m.emit(Op::POP, 0, currentLine_);

    // ---- Increment: i := i + 1
    m.emitWide(Op::PUSH_LOCAL, static_cast<unsigned int>(slotI), currentLine_);
    m.emitWide(Op::PUSH_CONST, static_cast<unsigned int>(oneConstIdx), currentLine_);
    m.emitWide(Op::SEND_BINARY,
               static_cast<unsigned int>(m.internSymbol("+")), currentLine_);
    m.emitWide(Op::STORE_LOCAL, static_cast<unsigned int>(slotI), currentLine_);

    // ---- JUMP_BACK to LOOP_TEST; LOOP_END follows it.
    closeLoop(m, loopTest, jumpFalse);

    // ---- do:'s return value is the receiver.
    m.emitWide(Op::PUSH_LOCAL, static_cast<unsigned int>(slotColl), currentLine_);
}

// 2026-05-24 Tier-S perf: inline ifTrue:/ifFalse:/ifTrue:ifFalse: and
// whileTrue:/whileFalse: when their argument(s) are zero-arg, no-local
// block literals (and:/or: since 0.10.0). The win is structural, not micro: each non-inlined
// `cond ifTrue: [^expr]` runs the block through `prim_True_ifTrue` →
// `invokeBlock` → a NESTED ExecutionEngine on the C++ stack, and an
// `^expr` from inside that block throws NonLocalReturn to unwind the
// nested engine back to the parent runLoop. On fib(25) that is ~75K
// C++ throws (one per leaf call), each one walking the personality
// routine and the unwind FDE tables — measured at ~11 % of fib CPU
// before this inlining. Inlining the body emits its instructions into
// the current frame so `^expr` becomes a plain local RETURN with no
// stack unwind.
//
// A block that declares temporaries is inlined too (0.10.0): they become
// hidden slots of the enclosing frame, as in Pharo (emitInlinedBlockBody).
// The closure analysis keeps the real blocks when an inner block captures
// an argument or a temporary of one of them (walkNode, KeywordSend). The
// caller falls back to a normal SEND_KEYWORD when inlining declines.
bool Compiler::isInlinableBlock(const ast::Node* b, int maxArgs) {
    return b && b->kind == NodeKind::Block
        && b->intValue >= 0 && b->intValue <= maxArgs
        && b->stringList.size() >= static_cast<size_t>(b->intValue);
}

Compiler::InlineShape Compiler::inlineShapeOf(const ast::Node& n) {
    using ast::NodeKind;
    if (n.kind != NodeKind::KeywordSend) return InlineShape::None;
    // `super ifTrue: [...]` is a super send of ifTrue:, not a conditional.
    if (isSuperReceiver(n)) return InlineShape::None;
    if (n.children.size() == 2 && isInlinableBlock(n.children[1].get())
        && (n.text == "ifTrue:" || n.text == "ifFalse:"))
        return InlineShape::IfTrue;
    if (n.children.size() == 3 && isInlinableBlock(n.children[1].get())
        && isInlinableBlock(n.children[2].get())
        && (n.text == "ifTrue:ifFalse:" || n.text == "ifFalse:ifTrue:"))
        return InlineShape::IfTrueIfFalse;
    if (n.children.size() == 2 && isInlinableBlock(n.children[1].get())
        && (n.text == "and:" || n.text == "or:"))
        return InlineShape::AndOr;
    // The nil tests, as Pharo's compiler inlines them (RBMessageNode>>
    // isInlineIfNil): literal blocks, the nil arm without arguments, the
    // non-nil arm with none or one, the receiver not a block literal.
    if (n.children[0]->kind != NodeKind::Block) {
        auto nilArm = [](const ast::Node* b) { return isInlinableBlock(b); };
        auto notNilArm = [](const ast::Node* b) { return isInlinableBlock(b, 1); };
        if (n.children.size() == 2 && n.text == "ifNil:" && nilArm(n.children[1].get()))
            return InlineShape::IfNil;
        if (n.children.size() == 2 && n.text == "ifNotNil:" && notNilArm(n.children[1].get()))
            return InlineShape::IfNil;
        if (n.children.size() == 3 && n.text == "ifNil:ifNotNil:"
            && nilArm(n.children[1].get()) && notNilArm(n.children[2].get()))
            return InlineShape::IfNil;
        if (n.children.size() == 3 && n.text == "ifNotNil:ifNil:"
            && notNilArm(n.children[1].get()) && nilArm(n.children[2].get()))
            return InlineShape::IfNil;
    }
    if (n.text == "to:do:" && n.children.size() == 3
        && isInlinableBlock(n.children[2].get(), 1)
        && n.children[2]->intValue == 1)
        return InlineShape::ToDo;
    if (n.children.size() == 2 && isInlinableBlock(n.children[0].get())
        && isInlinableBlock(n.children[1].get())
        && (n.text == "whileTrue:" || n.text == "whileFalse:"))
        return InlineShape::WhileTrue;
    return InlineShape::None;
}

bool Compiler::tryEmitInlinedControl(BytecodeModule& m, const ast::Node& n) {
    using ast::NodeKind;
    // Inline exactly the sends the closure analysis treated as inlined: it
    // left the variables their blocks use out of the captured sets, so a
    // send emitted as a real block here would find them uncaptured.
    if (deoptDepth_ > 0 || analysis_.inlinedSends.count(&n) == 0) return false;

    // The value conditionals: an inlined ifTrue:, ifFalse:, ifTrue:ifFalse:,
    // ifFalse:ifTrue:, and: or or: (emitInlinedConditional). The receiver
    // is tested once; a non-Boolean receiver gets the real send, with
    // closures for the block literals (2026-05-24: without the guard,
    // `123 ifTrue: [x]` ran `[x]`, because JUMP_IF_FALSE branches only on
    // false; until 0.10.0 it got doesNotUnderstand: without arguments and a
    // resumed value was taken as the condition).
    if (n.children.size() == 2
        && isInlinableBlock(n.children[1].get())
        && (n.text == "ifTrue:" || n.text == "ifFalse:")) {
        // The body runs on the polarity named by the selector; the other
        // case answers nil.
        const ast::Node& body = *n.children[1];
        emitInlinedConditional(m, n,
            n.text == "ifFalse:" ? Op::JUMP_IF_TRUE : Op::JUMP_IF_FALSE,
            [&] { emitInlinedBlockBody(m, body); },
            [&] { m.emit(Op::PUSH_NIL, 0, currentLine_); });
        return true;
    }
    if (n.children.size() == 3
        && isInlinableBlock(n.children[1].get())
        && isInlinableBlock(n.children[2].get())
        && (n.text == "ifTrue:ifFalse:" || n.text == "ifFalse:ifTrue:")) {
        const bool ifFalseFirst = (n.text == "ifFalse:ifTrue:");
        const ast::Node& trueBranch  = ifFalseFirst ? *n.children[2] : *n.children[1];
        const ast::Node& falseBranch = ifFalseFirst ? *n.children[1] : *n.children[2];
        emitInlinedConditional(m, n, Op::JUMP_IF_FALSE,
            [&] { emitInlinedBlockBody(m, trueBranch); },
            [&] { emitInlinedBlockBody(m, falseBranch); });
        return true;
    }
    // The short-circuit forms of Boolean (bool_prims.cpp): `and:` answers
    // false without evaluating the block when the receiver is false, else
    // the block's value; `or:` answers true when the receiver is true, else
    // the block's value. The block's value is not checked to be a Boolean,
    // as the primitive does not check it.
    if (n.children.size() == 2
        && isInlinableBlock(n.children[1].get())
        && (n.text == "and:" || n.text == "or:")) {
        const bool isAnd = (n.text == "and:");
        const ast::Node& rest = *n.children[1];
        emitInlinedConditional(m, n, isAnd ? Op::JUMP_IF_FALSE : Op::JUMP_IF_TRUE,
            [&] { emitInlinedBlockBody(m, rest); },
            [&] { m.emit(isAnd ? Op::PUSH_FALSE : Op::PUSH_TRUE, 0, currentLine_); });
        return true;
    }

    // The nil tests. `r ifNil: [a]` answers r when r is not nil;
    // `r ifNotNil: [:x | b]` answers nil when r is nil; the arm that runs
    // answers its value. The test is identity with nil (no send), as in
    // Pharo, so a class's own ifNil: is not reached by an inlined form.
    //       <r>                               <r>
    //       JUMP_IF_NOT_NIL end               JUMP_IF_NIL nilArm   (peek)
    //       POP                               STORE_LOCAL x | POP
    //       <a>                               <b>
    //   end:                                  JUMP end
    //                                     nilArm:
    //                                         POP
    //                                         <a>             (or nothing
    //                                     end:                 for ifNotNil:)
    if (inlineShapeOf(n) == InlineShape::IfNil) {
        const bool nilFirst = n.text == "ifNil:" || n.text == "ifNil:ifNotNil:";
        const ast::Node* nilArm = nullptr;
        const ast::Node* notNilArm = nullptr;
        if (n.text == "ifNil:") nilArm = n.children[1].get();
        else if (n.text == "ifNotNil:") notNilArm = n.children[1].get();
        else {
            nilArm    = (nilFirst ? n.children[1] : n.children[2]).get();
            notNilArm = (nilFirst ? n.children[2] : n.children[1]).get();
        }
        emitExpr(m, *n.children[0]);
        if (!notNilArm) {
            const size_t jEnd = emitForwardJump(m, Op::JUMP_IF_NOT_NIL);
            m.emit(Op::POP, 0, currentLine_);
            emitInlinedBlockBody(m, *nilArm);
            resolveForwardJumps(m, {{jEnd, m.pos()}});
            return true;
        }
        const size_t jNil = emitForwardJump(m, Op::JUMP_IF_NIL);
        if (notNilArm->intValue == 0) {
            m.emit(Op::POP, 0, currentLine_);
            emitInlinedBlockBody(m, *notNilArm);
        } else {
            // The argument is a hidden slot bound to the receiver for the
            // arm, as an inlined to:do: binds its loop variable (no inner
            // block captures it, or the send would not be inlined).
            auto& s = scopes_.back();
            const std::string& argName = notNilArm->stringList[0];
            const int slot = declareHiddenLocal("__nn_" + std::to_string(s.nextSlot));
            m.emitWide(Op::STORE_LOCAL, static_cast<unsigned int>(slot), currentLine_);
            const size_t from = m.pos();
            auto saved = s.slots.find(argName);
            const bool hadBinding = saved != s.slots.end();
            const int savedSlot = hadBinding ? saved->second : -1;
            s.slots[argName] = slot;
            const bool hidesCaptured = s.capturedNames.erase(argName) != 0;
            inlinedLoopArgs_.push_back({&s, argName, slot});
            emitInlinedBlockBody(m, *notNilArm);
            inlinedLoopArgs_.pop_back();
            if (hidesCaptured) s.capturedNames.insert(argName);
            if (hadBinding) s.slots[argName] = savedSlot;
            else            s.slots.erase(argName);
            m.addScopedLocal(static_cast<size_t>(slot), argName, from, m.pos());
        }
        if (!nilArm) {
            resolveForwardJumps(m, {{jNil, m.pos()}});
            return true;
        }
        const size_t jEnd = emitForwardJump(m, Op::JUMP);
        const size_t nilPos = m.pos();
        m.emit(Op::POP, 0, currentLine_);
        emitInlinedBlockBody(m, *nilArm);
        resolveForwardJumps(m, {{jNil, nilPos}, {jEnd, m.pos()}});
        return true;
    }

    // start to: end do: [:i | body]
    // The block has exactly one argument (and any temporaries); neither may
    // be captured by an inner block (otherwise each iteration would need a
    // binding of its own; the analysis then keeps the real block). int_sum_loop's `1 to: 100000 do: [:i| total := total
    // + i]` matches this pattern; the inlining replaces the
    // PUSH_BLOCK + SEND_KEYWORD + prim_Integer_toDo:do: + invokeBlock
    // chain with a direct bytecode loop using SmallInt arithmetic.
    if (inlineShapeOf(n) == InlineShape::ToDo) {
        // The analysis inlined this loop only if no inner block captures its
        // argument (inlinedSends, checked above).
        const ast::Node* blk = n.children[2].get();
        {
            // Reserve fresh internal slots — mangled with nextSlot so nested
            // to:do: in the same scope produce distinct names.
            // `s` stays valid across the emission below, which may push
            // block scopes: scopes_ is a std::deque (see Compiler.h, D29).
            auto& s = scopes_.back();
            int baseSlot = s.nextSlot;
            int slotI   = declareHiddenLocal("__td_i_"   + std::to_string(baseSlot));
            int slotEnd = declareHiddenLocal("__td_end_" + std::to_string(baseSlot));
            // Setup: i := start; end := endExpr. The receiver is evaluated
            // once: a copy stays on the operand stack under the loop as the
            // value of the whole expression (to:do: answers its receiver).
            emitExpr(m, *n.children[0]);
            m.emit(Op::DUP, 0, currentLine_);
            m.emitWide(Op::STORE_LOCAL, static_cast<unsigned int>(slotI), currentLine_);
            emitExpr(m, *n.children[1]);
            m.emitWide(Op::STORE_LOCAL, static_cast<unsigned int>(slotEnd), currentLine_);
            // Temporarily rebind the user's iter-var name to our slot so
            // body references resolve correctly.
            const std::string& iterName = blk->stringList[0];
            auto savedIt = s.slots.find(iterName);
            int savedSlot = (savedIt != s.slots.end()) ? savedIt->second : -1;
            bool hadBinding = (savedIt != s.slots.end());
            s.slots[iterName] = slotI;
            // isCaptured() reads a scope's capturedNames before its slots, so
            // a captured variable of the enclosing scope with the loop
            // variable's name would win over the slot. In the body the name
            // means the loop variable (no inner block captures it, or the
            // loop would not be inlined): hide the outer one meanwhile.
            const bool hidesCaptured = s.capturedNames.erase(iterName) != 0;
            inlinedLoopArgs_.push_back({&s, iterName, slotI});
            // loopTest:
            const size_t loopFromPc = m.bytes().size();
            m.emitWide(Op::PUSH_LOCAL, static_cast<unsigned int>(slotI),   currentLine_);
            m.emitWide(Op::PUSH_LOCAL, static_cast<unsigned int>(slotEnd), currentLine_);
            // SmallInt fast-path `<=` — both operands are user-typed
            // Integer expressions in `to: end`, so the hot path lands
            // every iteration (no SEND dispatch).
            m.emitWide(Op::BIN_INT_LE,
                       static_cast<unsigned int>(m.internSymbol("<=")), currentLine_);
            const size_t jExit = emitForwardJump(m, Op::JUMP_IF_FALSE);
            // body (the block's children) — inlined.
            if (emitInlinedBlockBody(m, *blk, /*discardValue=*/true))
                m.emit(Op::POP, 0, currentLine_);
            // i := i + 1   (SmallInt fast-path `+`).
            size_t oneConstIdx = m.addInteger(1);
            m.emitWide(Op::PUSH_LOCAL, static_cast<unsigned int>(slotI), currentLine_);
            m.emitWide(Op::PUSH_CONST, static_cast<unsigned int>(oneConstIdx), currentLine_);
            m.emitWide(Op::BIN_INT_ADD,
                       static_cast<unsigned int>(m.internSymbol("+")), currentLine_);
            m.emitWide(Op::STORE_LOCAL, static_cast<unsigned int>(slotI), currentLine_);
            // JUMP_BACK loopTest; the exit lands after it.
            closeLoop(m, loopFromPc, jExit);
            // The debugger shows the counter slot as the block's argument.
            m.addScopedLocal(static_cast<size_t>(slotI), iterName, loopFromPc, m.bytes().size());
            // Restore the user's iter-var binding.
            inlinedLoopArgs_.pop_back();
            if (hidesCaptured) s.capturedNames.insert(iterName);
            if (hadBinding) s.slots[iterName] = savedSlot;
            else            s.slots.erase(iterName);
            // The receiver's copy, pushed before the loop, is the value.
            return true;
        }
    }

    // [cond] whileTrue: [body]  / [cond] whileFalse: [body]
    if (n.children.size() == 2
        && isInlinableBlock(n.children[0].get())
        && isInlinableBlock(n.children[1].get())
        && (n.text == "whileTrue:" || n.text == "whileFalse:")) {
        bool invert = (n.text == "whileFalse:");
        auto selSym = m.internSymbol(n.text);
        // loopTest:
        const size_t loopTest = m.pos();
        emitInlinedBlockBody(m, *n.children[0]);  // cond → top of stack
        // Guard non-Boolean cond results — same correctness fix as for
        // ifTrue:/ifFalse: above. The cond block re-evaluates every
        // iteration, so the guard is at loopTest:, not pre-loop.
        m.emitWide(Op::ASSERT_LOOP_BOOL,
                   static_cast<unsigned int>(selSym), currentLine_);
        // Exit loop when cond does NOT match polarity.
        const size_t jExit = emitForwardJump(m, invert ? Op::JUMP_IF_TRUE : Op::JUMP_IF_FALSE);
        // body, discard its value, loop back.
        if (emitInlinedBlockBody(m, *n.children[1], /*discardValue=*/true))
            m.emit(Op::POP, 0, currentLine_);
        closeLoop(m, loopTest, jExit);
        // exit target — whileTrue: returns nil.
        m.emit(Op::PUSH_NIL, 0, currentLine_);
        return true;
    }

    return false;
}

// An inlined value conditional, `receiver selector: [...]`:
//
//       <receiver>
//       JUMP_IF_NOT_BOOL    slow
//       <jumpOp>            second        JUMP_IF_FALSE or JUMP_IF_TRUE
//       <first>
//       JUMP                end
//   slow:                                 the receiver is not a Boolean:
//       DEOPT_ENTER         k             send the message for real
//       PUSH_LOCAL          box
//       PUSH_DEOPT_BLOCK    copy of the 1st block literal
//      [PUSH_LOCAL          box
//       PUSH_DEOPT_BLOCK    copy of the 2nd block literal]
//       SEND_KEYWORD        #selector
//       DEOPT_EXIT          k
//       JUMP                end
//   second:
//       <second>
//   end:
//
// The slow path is out of line, so a Boolean receiver costs the same two
// dispatches as one guard and one conditional jump. Any other receiver gets
// the message the source wrote, with closures for the block literals
// (compiled after the rest, compileDeoptBlock), as if nothing were inlined:
// its own method, or doesNotUnderstand: with the whole Message.
void Compiler::emitInlinedConditional(BytecodeModule& m, const ast::Node& send, Op jumpOp,
                                      const std::function<void()>& first,
                                      const std::function<void()>& second) {
    emitExpr(m, *send.children[0]);
    // `a == b` (IDENTICAL) always answers a Boolean: no guard, no slow path.
    const ast::Node& recv = *send.children[0];
    if (recv.kind == NodeKind::BinarySend && recv.text == "==" && !isSuperReceiver(recv)) {
        const size_t jSecond = emitForwardJump(m, jumpOp);
        first();
        const size_t jDone = emitForwardJump(m, Op::JUMP);
        const size_t secondPos = m.pos();
        second();
        resolveForwardJumps(m, {{jSecond, secondPos}, {jDone, m.pos()}});
        return;
    }
    const int line = currentLine_;
    const auto selSym = static_cast<unsigned int>(m.internSymbol(send.text));
    const int boxSlot = declareHiddenLocal("__deopt_box__");
    const size_t entry = m.addDeoptEntry();
    std::vector<std::pair<const ast::Node*, size_t>> copies;   // (literal, sub-module)
    for (size_t i = 1; i < send.children.size(); ++i)
        copies.emplace_back(send.children[i].get(), m.reserveBlockModule());
    const size_t jNotBool = emitForwardJump(m, Op::JUMP_IF_NOT_BOOL);
    const size_t jSecond  = emitForwardJump(m, jumpOp);
    first();
    const size_t jDone1 = emitForwardJump(m, Op::JUMP);
    const size_t slow = m.pos();
    currentLine_ = line;
    m.emitWide(Op::DEOPT_ENTER, static_cast<unsigned int>(entry), currentLine_);
    for (const auto& [literal, idx] : copies) {
        (void)literal;
        m.emitWide(Op::PUSH_LOCAL, static_cast<unsigned int>(boxSlot), currentLine_);
        m.emitWide(Op::PUSH_DEOPT_BLOCK, static_cast<unsigned int>(idx), currentLine_);
    }
    m.emitWide(Op::SEND_KEYWORD, selSym, currentLine_);
    m.emitWide(Op::DEOPT_EXIT, static_cast<unsigned int>(entry), currentLine_);
    const size_t jDone2 = emitForwardJump(m, Op::JUMP);
    const size_t secondPos = m.pos();
    second();
    const size_t end = m.pos();
    resolveForwardJumps(m, {{jNotBool, slow}, {jSecond, secondPos},
                            {jDone1, end}, {jDone2, end}});
    // The copies, and the locals their box carries.
    std::vector<std::pair<std::string, int>> boxed;
    for (const auto& [literal, idx] : copies) {
        std::vector<std::pair<std::string, int>> used;
        compileDeoptBlock(m, *literal, idx, used);
        for (const auto& u : used)
            if (std::find(boxed.begin(), boxed.end(), u) == boxed.end()) boxed.push_back(u);
    }
    // The locals the copies use. A temporary is shared through the
    // dictionary of the scope that declares it: the frame's own (scope 0) or
    // an enclosing inlined block with temporaries (scope k, the k-th of
    // fs.inlineScopes). An argument cannot be assigned: the copies get its
    // value. Each name resolves here as it did in the copy (the same
    // bindings are live).
    auto& fs = scopes_.back();
    auto& e = m.deoptEntry(entry);
    e.boxSlot = static_cast<uint32_t>(boxSlot);
    int32_t deepest = BytecodeModule::DeoptLocal::kReadOnly;
    for (const auto& [name, slot] : boxed) {
        BytecodeModule::DeoptLocal l;
        l.nameConst = static_cast<uint32_t>(m.internSymbol(name));
        l.slot = static_cast<uint32_t>(slot);
        bool readOnly = fs.args.count(name) != 0;
        for (const auto& a : inlinedLoopArgs_)
            readOnly = readOnly || (a.scope == &fs && a.slot == slot);
        if (!readOnly) {
            l.scope = 0;
            for (size_t k = 0; k < fs.inlineScopes.size(); ++k) {
                const auto& sl = fs.inlineScopes[k].slots;
                if (std::find(sl.begin(), sl.end(), slot) != sl.end())
                    l.scope = static_cast<int32_t>(k + 1);
            }
            deepest = std::max(deepest, l.scope);
        }
        e.locals.push_back(l);
    }
    // The dictionaries of scopes 0 .. deepest, outermost first. Copies that
    // share no temporary need none.
    if (deepest >= 0) {
        if (fs.frameDictSlot < 0) fs.frameDictSlot = declareHiddenLocal("__deopt_scope__");
        e.scopeDictSlots.push_back(static_cast<uint32_t>(fs.frameDictSlot));
        for (int32_t k = 1; k <= deepest; ++k) {
            // Every inlined block with temporaries that contains a value
            // conditional has a dictionary slot (emitInlinedBlockBody).
            const int dictSlot = fs.inlineScopes[static_cast<size_t>(k - 1)].dictSlot;
            assert(dictSlot >= 0);
            e.scopeDictSlots.push_back(static_cast<uint32_t>(dictSlot));
        }
    }
}

namespace {
// Whether `n` contains a value conditional (ifTrue:, ifFalse:,
// ifTrue:ifFalse:, ifFalse:ifTrue:, and:, or:) anywhere, in nested blocks
// included: such a conditional may de-optimise and share the temporaries of
// the inlined blocks around it (DEOPT_ENTER). Over-approximating costs one
// RESET_LOCAL per entry of the block; missing one would be wrong.
bool containsValueConditional(const ast::Node& n) {
    if (n.kind == NodeKind::KeywordSend
        && (n.text == "ifTrue:" || n.text == "ifFalse:" || n.text == "ifTrue:ifFalse:"
            || n.text == "ifFalse:ifTrue:" || n.text == "and:" || n.text == "or:"))
        return true;
    for (const auto& c : n.children)
        if (c && containsValueConditional(*c)) return true;
    return false;
}
} // namespace

bool Compiler::emitInlinedBlockBody(BytecodeModule& m, const ast::Node& block,
                                    bool discardValue) {
    // The block's temporaries (after its arguments, which the caller binds).
    // Each is a fresh hidden slot of the enclosing frame, set to nil here, on
    // every entry: a loop body or a conditional arm in a loop runs this code
    // once per evaluation, and every evaluation of a block starts with its
    // temporaries nil (LANGUAGE.md 6.3; Pharo resets only those of loop
    // bodies, OCASTTranslator>>visitInlinedBlockNode:). For the body the name
    // denotes the slot, hiding a variable of the enclosing scope with the
    // same name (an argument, a temporary, a captured variable, as the
    // to:do: loop variable does above); no inner block captures it, or the
    // send would not be inlined.
    struct Hoisted {
        std::string name;
        int  slot;
        bool hadBinding;
        int  savedSlot;
        bool hidesCaptured;
        bool hidesArgument;
    };
    const std::size_t nArgs = static_cast<std::size_t>(block.intValue);
    reportDuplicateNames(block.stringList, 0, "a block");
    std::vector<Hoisted> hoisted;
    auto& s = scopes_.back();   // stable across nested scopes: a deque (D29)
    // A hidden slot: one a finished sibling block released, else a new one.
    auto acquire = [&]() {
        if (!s.freeHidden.empty()) {
            const int slot = s.freeHidden.back();
            s.freeHidden.pop_back();
            return slot;
        }
        return declareHiddenLocal("__bt_" + std::to_string(s.nextSlot));
    };
    Scope::InlineScope scope;
    for (std::size_t i = nArgs; i < block.stringList.size(); ++i) {
        const std::string& name = block.stringList[i];
        const int slot = acquire();
        // RESET_LOCAL, not a store: a closure that shares the previous
        // entry's variable (DEOPT_ENTER) keeps it, and this entry starts a
        // fresh one.
        m.emitWide(Op::RESET_LOCAL, static_cast<unsigned int>(slot), currentLine_);
        scope.slots.push_back(slot);
        Hoisted h{name, slot, false, -1, false, false};
        if (auto it = s.slots.find(name); it != s.slots.end()) {
            h.hadBinding = true;
            h.savedSlot = it->second;
        }
        s.slots[name] = slot;
        h.hidesCaptured = s.capturedNames.erase(name) != 0;
        h.hidesArgument = s.args.erase(name) != 0;
        hoisted.push_back(std::move(h));
    }
    // The scope's dictionary, which a de-optimised value conditional inside
    // the block fills with the temporaries its closures share (DEOPT_ENTER):
    // reset on every entry with them.
    if (!scope.slots.empty() && containsValueConditional(block)) {
        scope.dictSlot = acquire();
        m.emitWide(Op::RESET_LOCAL, static_cast<unsigned int>(scope.dictSlot), currentLine_);
    }
    if (!scope.slots.empty()) s.inlineScopes.push_back(scope);
    const std::size_t from = m.pos();
    bool leftValue = true;
    if (block.children.empty()) {
        m.emit(Op::PUSH_NIL, 0, currentLine_);
    } else {
        leftValue = emitStatements(m, block.children, 0, block.children.size(), discardValue);
    }
    if (!scope.slots.empty()) {
        s.inlineScopes.pop_back();
        // The block's code ends here, so its slots are free for the next
        // inlined block; that block's entry resets them.
        for (int slot : scope.slots) s.freeHidden.push_back(slot);
        if (scope.dictSlot >= 0) s.freeHidden.push_back(scope.dictSlot);
    }
    for (auto it = hoisted.rbegin(); it != hoisted.rend(); ++it) {
        if (it->hidesArgument) s.args.insert(it->name);
        if (it->hidesCaptured) s.capturedNames.insert(it->name);
        if (it->hadBinding) s.slots[it->name] = it->savedSlot;
        else                s.slots.erase(it->name);
        // The debugger shows the slot under the temporary's name.
        m.addScopedLocal(static_cast<size_t>(it->slot), it->name, from, m.pos());
    }
    return leftValue;
}

bool Compiler::emitStatements(BytecodeModule& m, const std::vector<ast::NodePtr>& stmts,
                              std::size_t from, std::size_t end, bool discardLast) {
    bool lastLeftValue = true;
    for (std::size_t i = from; i < end; ++i) {
        bool leftValue = true;
        if (std::size_t run = tryEmitInstVarGroup(m, stmts, i, end); run > 0) {
            i += run - 1;
        } else if ((i + 1 != end || discardLast)
                   && stmts[i]->kind == NodeKind::Assignment) {
            // `x := e.` as a statement: store, no DUP, no POP (0.10.0).
            discardValueOf_ = stmts[i].get();
            valueDiscarded_ = false;
            emitStatement(m, *stmts[i]);
            leftValue = !valueDiscarded_;
            discardValueOf_ = nullptr;
            valueDiscarded_ = false;
        } else {
            emitStatement(m, *stmts[i]);
        }
        if (i + 1 != end) {
            if (leftValue) m.emit(Op::POP, 0, currentLine_);
        } else {
            lastLeftValue = leftValue;
        }
    }
    return lastLeftValue;
}

// ---------------------------------------------------------------------------
// Instance-variable write groups
//
// Every STORE_INSTVAR publishes a new version of `self` into protoCore's
// mutable table (a new immutable snapshot plus a path copy in the table).
// `x := ax. y := ay. z := 0.` therefore publishes three versions, and a
// reader on another thread can see the first write without the others. When
// nothing between the writes can run code, nobody can observe `self` between
// them, so the run is compiled as the immutable-style program it is
// equivalent to: compute the values in order, derive the new version from
// the current one, publish it once (ProtoObject::setAttributes). Other
// threads see the whole run or none of it.
//
// The first statement's value runs before the run starts, so it may be any
// expression. The values after it must be inert (isInertGroupValue). A
// SmallInteger operator is inert only on its fast path: when it misses (an
// operand is not a SmallInteger, or the result overflows) it sends a
// message, and the engine first publishes the writes of the run made so far,
// one by one, so the message sees what the per-write path would show
// (ExecutionEngine.cpp, "Instance-variable write groups").
//
// Which writes of a group survive if the thread is terminated in the middle
// of it is indeterminate: none, as for a thread terminated just before the
// run, or all of them.
// ---------------------------------------------------------------------------

bool Compiler::isInstVarAssignment(const Node& n) const {
    if (n.kind != NodeKind::Assignment || n.children.empty()) return false;
    // The order of emitStatement's Assignment case: a captured name, then a
    // temporary or argument, wins over an instance variable.
    if (isCaptured(n.text) || resolveLocal(n.text) >= 0) return false;
    if (std::find(currentInstVars_.begin(), currentInstVars_.end(), n.text)
        == currentInstVars_.end())
        return false;
    // A value's field is never assigned (V12, reported by instVarStoreOp
    // through the plain path).
    if (currentMethodIsValue_) return false;
    // Only a plain variable joins a run: a constant or write-once store is a
    // CAS, its own publication, and an atomic one is refused (plan D-g,
    // spec §6.6). Class-instance variables are always plain (G1).
    return currentMethodIsClassSide_
           || modifierThroughChain(currentMethodClass_, n.text) == IvarModifier::Plain;
}

bool Compiler::isInertGroupValue(const Node& e,
                                 const std::unordered_set<std::string>& written) const {
    switch (e.kind) {
        case NodeKind::IntegerLit: case NodeKind::FloatLit: case NodeKind::StringLit:
        case NodeKind::SymbolLit:  case NodeKind::CharLit:  case NodeKind::ByteArrayLit:
        case NodeKind::TrueLit:    case NodeKind::FalseLit: case NodeKind::NilLit:
        case NodeKind::Self:
            return true;
        case NodeKind::Identifier: {
            if (isCaptured(e.text) || resolveLocal(e.text) >= 0) return true;
            const bool instVar = std::find(currentInstVars_.begin(), currentInstVars_.end(),
                                           e.text) != currentInstVars_.end();
            const bool classVar = std::find(currentClassVars_.begin(), currentClassVars_.end(),
                                            e.text) != currentClassVars_.end();
            // A constant's read can signal UnsetConstantError, so it is not
            // inert: it ends the run, and the writes before it are published
            // before it runs (plan D-g, spec §6.6).
            if (instVar && isConstantInstVar(e.text)) return false;
            return (instVar || classVar) && written.count(e.text) == 0;
        }
        case NodeKind::BinarySend: {
            static const char* const fast[] = {"+", "-", "<=", "<", ">=", ">", "=", "=="};
            if (e.children.size() < 2) return false;
            bool isFast = false;   // `==` (IDENTICAL) never sends at all
            for (const char* op : fast) if (e.text == op) isFast = true;
            return isFast && isInertGroupValue(*e.children[0], written)
                   && isInertGroupValue(*e.children[1], written);
        }
        default:
            return false;
    }
}

std::size_t Compiler::tryEmitInstVarGroup(BytecodeModule& m,
                                          const std::vector<ast::NodePtr>& stmts,
                                          std::size_t i, std::size_t end) {
    if (!instVarGroups_ || currentInstVars_.empty()) return 0;
    if (!isInstVarAssignment(*stmts[i])) return 0;
    std::unordered_set<std::string> written{stmts[i]->text};
    std::size_t j = i + 1;
    while (j < end && j - i < BytecodeModule::kMaxInstVarGroup) {
        const Node& s = *stmts[j];
        if (!isInstVarAssignment(s) || !isInertGroupValue(*s.children[0], written)) break;
        written.insert(s.text);
        ++j;
    }
    const std::size_t n = j - i;
    if (n < 2) return 0;
    for (std::size_t k = 0; k < n; ++k) {
        const Node& s = *stmts[i + k];
        if (s.line > 0) currentLine_ = s.line;
        emitExpr(m, *s.children[0]);
        const auto sym = m.internSymbol(s.text);
        const size_t entry = m.addInstVarGroupEntry(static_cast<uint32_t>(sym),
                                                    static_cast<uint16_t>(k),
                                                    static_cast<uint16_t>(n));
        m.emitWide(k + 1 < n ? Op::IVAR_GROUP : Op::IVAR_GROUP_END,
                   static_cast<unsigned int>(entry), currentLine_);
    }
    return n;
}

std::size_t Compiler::emitForwardJump(BytecodeModule& m, Op op) {
    const std::size_t pos = m.pos();
    m.emit(op, 0, currentLine_);
    return pos;
}

void Compiler::resolveForwardJumps(BytecodeModule& m, std::vector<ForwardJump> jumps) {
    // Last jump first: widening a jump inserts words at its position, which
    // moves every later position but none before it, so the jumps still to
    // be resolved (all before it) keep their positions and only a target past
    // the insertion moves.
    std::sort(jumps.begin(), jumps.end(),
              [](const ForwardJump& a, const ForwardJump& b) { return a.pos > b.pos; });
    for (std::size_t i = 0; i < jumps.size(); ++i) {
        const ForwardJump& j = jumps[i];
        // The operand counts words from the one after the jump word; EXTEND
        // words inserted in front of the jump do not change it.
        const auto offset = static_cast<unsigned int>((j.target - (j.pos + kInstrSize)) / kInstrSize);
        const unsigned int prefixes = BytecodeModule::extendPrefixesFor(offset);
        m.insertExtendPrefixes(j.pos, prefixes);
        m.patchWideArg(j.pos, prefixes, offset);
        for (std::size_t k = i + 1; k < jumps.size(); ++k)
            if (jumps[k].target > j.pos) jumps[k].target += prefixes * kInstrSize;
    }
}

void Compiler::closeLoop(BytecodeModule& m, std::size_t loopStart, std::size_t exitPos) {
    // The exit jump lands just past the JUMP_BACK, whose own width (one to
    // three words) depends on the distance back. Widen the exit jump first,
    // assuming the widest JUMP_BACK: a widening after the JUMP_BACK exists
    // would lengthen the loop under it. An EXTEND carrying 0 is harmless.
    const auto bodyWords = static_cast<unsigned int>((m.pos() - (exitPos + kInstrSize)) / kInstrSize);
    const unsigned int prefixes = BytecodeModule::extendPrefixesFor(bodyWords + 3);
    m.insertExtendPrefixes(exitPos, prefixes);
    // JUMP_BACK subtracts its operand, in words, from the pc after it: the
    // words from the loop start up to and including the JUMP_BACK and its
    // own EXTEND prefixes.
    const auto span = static_cast<unsigned int>((m.pos() - loopStart) / kInstrSize);
    unsigned int back = span + 1;
    while (back != span + 1 + BytecodeModule::extendPrefixesFor(back))
        back = span + 1 + BytecodeModule::extendPrefixesFor(back);
    m.emitWide(Op::JUMP_BACK, back, currentLine_);
    const std::size_t jumpWord = exitPos + prefixes * kInstrSize;
    m.patchWideArg(exitPos, prefixes,
                   static_cast<unsigned int>((m.pos() - (jumpWord + kInstrSize)) / kInstrSize));
}

bool Compiler::instVarGroupsDefault() {
    static const bool enabled = [] {
        const char* v = std::getenv("PROTOST_IVAR_GROUPS");
        return !(v && std::string(v) == "off");
    }();
    return enabled;
}

void Compiler::error(const std::string& msg) { errors_.push_back(msg); }

} // namespace protoST
