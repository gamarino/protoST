#pragma once
// The kinds of instance-variable modifier (explicit-state spec §6) and the
// text forms the compiler and the runtime share: the names, the `kind:name`
// record of plan decision D-a, and the generated constructor's selector.
// Header-only and free of protoCore, so the frontend (AST.h, the compiler)
// can use it without depending on the runtime library. The run-time lookups
// on class objects are in IvarModifiers.h, which includes this header.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace protoST {

enum class IvarModifier : uint8_t { Plain, Constant, WriteOnce, Atomic };

// "plain", "constant", "writeOnce", "atomic".
inline const char* modifierName(IvarModifier m) {
    switch (m) {
    case IvarModifier::Plain:     return "plain";
    case IvarModifier::Constant:  return "constant";
    case IvarModifier::WriteOnce: return "writeOnce";
    case IvarModifier::Atomic:    return "atomic";
    }
    return "plain";
}

// The declaration clause that declares a variable with `m`:
// "instanceVariableNames:", "constantNames:", "writeOnceNames:", "atomicNames:".
inline const char* modifierClauseName(IvarModifier m) {
    switch (m) {
    case IvarModifier::Plain:     return "instanceVariableNames:";
    case IvarModifier::Constant:  return "constantNames:";
    case IvarModifier::WriteOnce: return "writeOnceNames:";
    case IvarModifier::Atomic:    return "atomicNames:";
    }
    return "instanceVariableNames:";
}

// The inverse of modifierName; false for any other text.
inline bool parseModifierName(std::string_view text, IvarModifier& out) {
    for (IvarModifier m : {IvarModifier::Plain, IvarModifier::Constant, IvarModifier::WriteOnce,
                           IvarModifier::Atomic}) {
        if (text == modifierName(m)) {
            out = m;
            return true;
        }
    }
    return false;
}

// The whitespace-separated words of `text`, in order: the names of a
// declaration clause, or the entries of a `__ivar_modifiers__` record.
inline std::vector<std::string> splitNames(std::string_view text) {
    std::vector<std::string> out;
    std::string word;
    for (char c : text) {
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v') {
            if (!word.empty()) out.push_back(std::move(word));
            word.clear();
        } else {
            word += c;
        }
    }
    if (!word.empty()) out.push_back(std::move(word));
    return out;
}

// One `kind:name` entry of a class's `__ivar_modifiers__`.
struct ModifiedIvar {
    std::string name;
    IvarModifier modifier;
};

// The modifier `records` give `name`; Plain when they do not list it.
inline IvarModifier modifierIn(const std::vector<ModifiedIvar>& records, std::string_view name) {
    for (const ModifiedIvar& e : records)
        if (e.name == name) return e.modifier;
    return IvarModifier::Plain;
}

// The `__ivar_modifiers__` text for `names` and the aligned `modifiers`
// (plain variables are left out; empty when every variable is plain).
inline std::string encodeModifiers(const std::vector<std::string>& names,
                                   const std::vector<IvarModifier>& modifiers) {
    std::string out;
    for (std::size_t i = 0; i < names.size() && i < modifiers.size(); ++i) {
        if (modifiers[i] == IvarModifier::Plain) continue;
        if (!out.empty()) out += ' ';
        out += modifierName(modifiers[i]);
        out += ':';
        out += names[i];
    }
    return out;
}

// The keyword selector over `constants`: {"number","owner"} -> "number:owner:".
// Empty for no constants.
inline std::string constructorSelectorFor(const std::vector<std::string>& constants) {
    std::string sel;
    for (const auto& c : constants) {
        sel += c;
        sel += ':';
    }
    return sel;
}

// M9's text (explicit-state spec §12), without the line: `number:owner: is the
// generated constructor of Account and cannot be redefined; give your
// constructor another name`. The compiler and the install-time check share it.
inline std::string constructorRedefinitionText(const std::string& selector,
                                               const std::string& className) {
    return selector + " is the generated constructor of " + className
           + " and cannot be redefined; give your constructor another name";
}

// V8's text for the generated constructor of a value class (explicit-state
// spec §12), without the line: `x:y: is the generated constructor of the value
// class Pt and cannot be redefined; give your constructor another name`. The
// compiler and the install-time check share it.
inline std::string valueConstructorRedefinitionText(const std::string& selector,
                                                    const std::string& className) {
    return selector + " is the generated constructor of the value class " + className
           + " and cannot be redefined; give your constructor another name";
}

// V8's text for a generated update of a value class (`withX:` or `withAll:`,
// explicit-state spec §5.2, §12; the wording is this implementation's, the
// spec pins only the constructor's), without the line: `withX: is a
// generated update of the value class Pt and cannot be redefined; give your
// method another name`. The compiler and the install-time check share it.
inline std::string valueUpdateRedefinitionText(const std::string& selector,
                                               const std::string& className) {
    return selector + " is a generated update of the value class " + className
           + " and cannot be redefined; give your method another name";
}

// The selector of the one-field update of the value field `field`: "withX:",
// "withLowBound:", "with_oid:" (a leading underscore is kept, spec §5.2).
inline std::string valueWithSelectorFor(const std::string& field) {
    std::string tail = field;
    if (!tail.empty() && tail[0] >= 'a' && tail[0] <= 'z') tail[0] = static_cast<char>(tail[0] - 'a' + 'A');
    return "with" + tail + ":";
}

// V12's text (explicit-state spec §5.5, §12), with the line: `cannot assign to
// the field 'x' of the value class Pt: a value is complete at birth; answer a
// new one with withX: (line N)`. A derived field has no withX:; its text ends
// by naming who computes it. The compiler and the install-time check of a
// late method share it.
inline std::string valueFieldAssignmentText(const std::string& field, const std::string& className,
                                            bool derived, int line) {
    return "cannot assign to the field '" + field + "' of the value class " + className
           + ": a value is complete at birth; "
           + (derived ? std::string("initialize derives it")
                      : "answer a new one with " + valueWithSelectorFor(field))
           + " (line " + std::to_string(line) + ")";
}

// V10's text (spec §5.3, §12; addendum A6 for thisContext), with the line:
// `self is not available in initialize of the value class Pt: the value does
// not exist yet (line N)`; `word` is self, super or thisContext.
inline std::string prebirthPseudoVariableText(const std::string& word, const std::string& className,
                                              int line) {
    return word + " is not available in initialize of the value class " + className
           + ": the value does not exist yet (line " + std::to_string(line) + ")";
}

// Why `:=` to a modified instance variable is refused (explicit-state spec
// §12): M1, M2 and M4.
enum class AssignmentRefusal : uint8_t {
    ConstantOutsideInitialize,   // M1
    ConstantInsideBlock,         // M2
    AtomicAssigned,              // M4
};

// The text of a refused `:=` to the variable `name` in a method of the class
// `className`, with the compiler's ` (line N)` suffix. The compiler reports
// it at compile time and install-time resolution of a late method signals it,
// so both paths give the same words.
inline std::string assignmentRefusalText(AssignmentRefusal why, const std::string& name,
                                         const std::string& className, int line) {
    std::string text;
    switch (why) {
    case AssignmentRefusal::ConstantOutsideInitialize:
        text = "cannot assign to the constant '" + name + "' of " + className + " outside initialize";
        break;
    case AssignmentRefusal::ConstantInsideBlock:
        text = "cannot assign to the constant '" + name + "' of " + className
               + " inside a block: the block may run after construction";
        break;
    case AssignmentRefusal::AtomicAssigned:
        text = "cannot assign to the atomic variable '" + name + "' of " + className
               + ": use update:with: or compareAndSet:from:to:";
        break;
    }
    return text + " (line " + std::to_string(line) + ")";
}

// A variable of modifier `m` as the error texts name it: "instance variable",
// "constant", "write-once variable" or "atomic variable".
inline const char* variableKindPhrase(IvarModifier m) {
    switch (m) {
    case IvarModifier::Plain:     return "instance variable";
    case IvarModifier::Constant:  return "constant";
    case IvarModifier::WriteOnce: return "write-once variable";
    case IvarModifier::Atomic:    return "atomic variable";
    }
    return "instance variable";
}

// The refusal of a write to an immutable receiver (ModificationForbidden,
// spec §6.5), in one form on every path: `action` is "cannot assign to" for
// `:=` (the engine's stores) and "<selector> cannot write" for a message
// (reflection, the CAS family); `owner` names the receiver ("a BlockClosure").
inline std::string immutableReceiverText(const std::string& action, IvarModifier m,
                                         const std::string& name, const std::string& owner) {
    return action + " the " + variableKindPhrase(m) + " '" + name + "' of " + owner
           + ": the receiver is immutable; nothing was written";
}

} // namespace protoST
