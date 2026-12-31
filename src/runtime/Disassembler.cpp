// Disassembler: see Disassembler.h for the listing format.
#include "Disassembler.h"
#include "BytecodeModule.h"
#include "Opcodes.h"

#include <cstdio>
#include <string>
#include <vector>

namespace protoST {

namespace {

const char* opName(Op op) {
    switch (op) {
        case Op::PUSH_CONST:         return "PUSH_CONST";
        case Op::PUSH_LOCAL:         return "PUSH_LOCAL";
        case Op::STORE_LOCAL:        return "STORE_LOCAL";
        case Op::DUP:                return "DUP";
        case Op::POP:                return "POP";
        case Op::PUSH_SELF:          return "PUSH_SELF";
        case Op::PUSH_NIL:           return "PUSH_NIL";
        case Op::PUSH_TRUE:          return "PUSH_TRUE";
        case Op::PUSH_FALSE:         return "PUSH_FALSE";
        case Op::SEND_UNARY:         return "SEND_UNARY";
        case Op::SEND_BINARY:        return "SEND_BINARY";
        case Op::SEND_KEYWORD:       return "SEND_KEYWORD";
        case Op::SEND_SUPER:         return "SEND_SUPER";
        case Op::JUMP:               return "JUMP";
        case Op::JUMP_IF_TRUE:       return "JUMP_IF_TRUE";
        case Op::JUMP_IF_FALSE:      return "JUMP_IF_FALSE";
        case Op::RETURN:             return "RETURN";
        case Op::RETURN_TOP:         return "RETURN_TOP";
        case Op::PUSH_BLOCK:         return "PUSH_BLOCK";
        case Op::PUSH_CAPTURED:      return "PUSH_CAPTURED";
        case Op::STORE_CAPTURED:     return "STORE_CAPTURED";
        case Op::PUSH_GLOBAL:        return "PUSH_GLOBAL";
        case Op::STORE_GLOBAL:       return "STORE_GLOBAL";
        case Op::PUSH_INSTVAR:       return "PUSH_INSTVAR";
        case Op::STORE_INSTVAR:      return "STORE_INSTVAR";
        case Op::MAKE_CAPTURED:      return "MAKE_CAPTURED";
        case Op::MAKE_ARRAY:         return "MAKE_ARRAY";
        case Op::JUMP_BACK:          return "JUMP_BACK";
        case Op::BIN_INT_ADD:        return "BIN_INT_ADD";
        case Op::BIN_INT_SUB:        return "BIN_INT_SUB";
        case Op::BIN_INT_LE:         return "BIN_INT_LE";
        case Op::BIN_INT_LT:         return "BIN_INT_LT";
        case Op::BIN_INT_GE:         return "BIN_INT_GE";
        case Op::BIN_INT_GT:         return "BIN_INT_GT";
        case Op::BIN_INT_EQ:         return "BIN_INT_EQ";
        case Op::ASSERT_LOOP_BOOL: return "ASSERT_LOOP_BOOL";
        case Op::SEND_CALL:          return "SEND_CALL";
        case Op::DEFINE_CAPTURED:    return "DEFINE_CAPTURED";
        case Op::STORE_CLASSVAR:     return "STORE_CLASSVAR";
        case Op::PUSH_OWN_INSTVAR:   return "PUSH_OWN_INSTVAR";
        case Op::IVAR_GROUP:         return "IVAR_GROUP";
        case Op::IVAR_GROUP_END:     return "IVAR_GROUP_END";
        case Op::JUMP_IF_NOT_BOOL:   return "JUMP_IF_NOT_BOOL";
        case Op::DEOPT_ENTER:        return "DEOPT_ENTER";
        case Op::PUSH_DEOPT_BLOCK:   return "PUSH_DEOPT_BLOCK";
        case Op::DEOPT_EXIT:         return "DEOPT_EXIT";
        case Op::RESET_LOCAL:        return "RESET_LOCAL";
        case Op::PUSH_SHARED_LOCAL:  return "PUSH_SHARED_LOCAL";
        case Op::STORE_SHARED_LOCAL: return "STORE_SHARED_LOCAL";
        case Op::PUSH_LATE_VAR:      return "PUSH_LATE_VAR";
        case Op::STORE_LATE_VAR:     return "STORE_LATE_VAR";
        case Op::STORE_CONST_INSTVAR: return "STORE_CONST_INSTVAR";
        case Op::STORE_ONCE_INSTVAR: return "STORE_ONCE_INSTVAR";
        case Op::PUSH_CONST_INSTVAR: return "PUSH_CONST_INSTVAR";
        case Op::RETURN_FIELDS:      return "RETURN_FIELDS";
        case Op::SEAL_CAPTURED:      return "SEAL_CAPTURED";
        case Op::MAKE_LITERAL_ARRAY: return "MAKE_LITERAL_ARRAY";
        case Op::MAKE_VALUE_SEQUENCE: return "MAKE_VALUE_SEQUENCE";
        case Op::JUMP_IF_NIL:        return "JUMP_IF_NIL";
        case Op::JUMP_IF_NOT_NIL:    return "JUMP_IF_NOT_NIL";
        case Op::IDENTICAL:          return "IDENTICAL";
        case Op::BIN_INT_MUL:        return "BIN_INT_MUL";
        case Op::BIN_INT_MOD:        return "BIN_INT_MOD";
        case Op::BIN_INT_QUO:        return "BIN_INT_QUO";
        case Op::BIN_INT_AND:        return "BIN_INT_AND";
        case Op::BIN_INT_OR:         return "BIN_INT_OR";
        case Op::EXTEND:             return "EXTEND";
    }
    return nullptr;
}

// A string literal as Smalltalk writes it, with control characters escaped
// so a listing stays one line per constant.
std::string quoted(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'')      out += "''";
        else if (c == '\n') out += "\\n";
        else if (c == '\t') out += "\\t";
        else if (c == '\r') out += "\\r";
        else                out += c;
    }
    return out + "'";
}

std::string constText(const BytecodeModule& m, size_t i) {
    using K = BytecodeModule::ConstKind;
    char buf[64];
    switch (m.constKind(i)) {
        case K::Integer:
            return std::to_string(m.constInteger(i));
        case K::Float:
            std::snprintf(buf, sizeof buf, "%.17g", m.constFloat(i));
            return buf;
        case K::LargeInteger:
            return m.constString(i) + " (radix " + std::to_string(m.constInteger(i)) + ")";
        case K::String:      return quoted(m.constString(i));
        case K::Symbol:      return "#" + m.constSymbol(i);
        case K::Char:        return "$" + m.constString(i);
        case K::UnsetMarker: return "<unset>";
        case K::Bytes: {
            std::string out = "#[";
            for (unsigned char c : m.constString(i)) {
                if (out.size() > 2) out += ' ';
                out += std::to_string(c);
            }
            return out + "]";
        }
    }
    return "?";
}

const char* constKindName(BytecodeModule::ConstKind k) {
    using K = BytecodeModule::ConstKind;
    switch (k) {
        case K::Integer:      return "integer";
        case K::Float:        return "float";
        case K::LargeInteger: return "largeint";
        case K::String:       return "string";
        case K::Symbol:       return "symbol";
        case K::Char:         return "char";
        case K::UnsetMarker:  return "unset";
        case K::Bytes:        return "bytes";
    }
    return "?";
}

// The name of a constant used as a selector or variable name, or a note
// when the operand does not index a Symbol constant.
std::string nameAt(const BytecodeModule& m, unsigned int i) {
    if (i >= m.numConsts()) return "<constant out of range>";
    if (m.constKind(i) != BytecodeModule::ConstKind::Symbol)
        return "<not a symbol: " + constText(m, i) + ">";
    return m.constSymbol(i);
}

std::string slotText(const BytecodeModule& m, unsigned int slot) {
    const std::string& n = m.localName(slot);
    return n.empty() ? "slot " + std::to_string(slot) : n;
}

// One decoded instruction: the word it starts at, its word count (EXTEND
// prefixes included), the opcode and the combined operand.
struct Instr {
    size_t word;
    size_t words;
    Op op;
    unsigned int arg;
};

std::vector<Instr> decode(const BytecodeModule& m) {
    std::vector<Instr> out;
    const auto& bytes = m.bytes();
    size_t pc = 0;
    while (pc + 1 < bytes.size()) {
        Instr in{pc / kInstrSize, 1, static_cast<Op>(bytes[pc]), bytes[pc + 1]};
        pc += kInstrSize;
        while (in.op == Op::EXTEND && pc + 1 < bytes.size()) {
            in.op = static_cast<Op>(bytes[pc]);
            in.arg = (in.arg << 8) | bytes[pc + 1];
            pc += kInstrSize;
            ++in.words;
        }
        out.push_back(in);
    }
    return out;
}

void listModule(const BytecodeModule& m, const std::string& path, std::string& out) {
    char buf[256];
    out += "module " + path + ": "
         + (m.debugName().empty() ? std::string("<unnamed>") : m.debugName()) + "\n";

    // Frame layout. The engine floors the local count at 4 (kMinLocals in
    // ExecutionEngine.cpp) and sizes the operand stack from the module's
    // deepest point, floored at 48 (operandStackCapacity).
    const int argc = m.argCount();
    const unsigned int locals = m.cachedLocalCount(static_cast<unsigned int>(argc));
    out += "  args " + std::to_string(argc) + ", locals " + std::to_string(locals);
    if (!m.localNames().empty()) {
        out += " (";
        for (size_t i = 0; i < m.localNames().size(); ++i) {
            if (i) out += ", ";
            out += std::to_string(i) + " " + slotText(m, static_cast<unsigned int>(i));
        }
        out += ")";
    }
    out += ", stack " + std::to_string(m.operandStackCapacity())
         + " (deepest " + std::to_string(m.cachedMaxOperandDepth()) + ")\n";
    if (!m.definingClass().empty())
        out += "  defining class " + m.definingClass() + "\n";
    if (m.isPrebirth()) {
        std::string fields;
        for (const auto& f : m.prebirthFields()) fields += (fields.empty() ? "" : " ") + f;
        out += "  pre-birth initialize of the fields '" + fields + "', epilogue at word "
             + std::to_string(m.prebirthEpilogue() / kInstrSize) + "\n";
    }
    if (m.isCallForm()) {
        out += "  call form: " + std::to_string(m.callPosArity()) + " positional";
        for (const auto& k : m.callNamedKeys()) out += ", " + k + "=";
        out += "\n";
    }
    for (const auto& s : m.scopedLocals()) {
        std::snprintf(buf, sizeof buf, "  slot %zu is '%s' in words %zu..%zu\n",
                      s.slot, s.name.c_str(), s.fromPc / kInstrSize, s.toPc / kInstrSize);
        out += buf;
    }
    if (m.numInstVarGroupEntries()) {
        out += "  write groups:\n";
        for (size_t i = 0; i < m.numInstVarGroupEntries(); ++i) {
            const auto& e = m.instVarGroupEntry(i);
            std::snprintf(buf, sizeof buf, "    @%-3zu %s, write %u of %u\n", i,
                          nameAt(m, e.nameConst).c_str(),
                          static_cast<unsigned>(e.position) + 1,
                          static_cast<unsigned>(e.count));
            out += buf;
        }
    }

    if (m.numConsts()) {
        out += "  constants:\n";
        for (size_t i = 0; i < m.numConsts(); ++i) {
            std::snprintf(buf, sizeof buf, "    #%-3zu %-9s ", i, constKindName(m.constKind(i)));
            out += buf;
            out += constText(m, i) + "\n";
        }
    }

    out += "  code:\n";
    for (const Instr& in : decode(m)) {
        const char* name = opName(in.op);
        std::string op = name ? name : "unknown opcode " + std::to_string(static_cast<unsigned>(in.op));
        const size_t next = in.word + in.words;
        std::string operand, note;
        auto withOperand = [&](std::string comment) {
            operand = std::to_string(in.arg);
            note = std::move(comment);
        };
        switch (in.op) {
            case Op::PUSH_CONST:
                withOperand(in.arg < m.numConsts() ? constText(m, in.arg)
                                                   : "<constant out of range>");
                break;
            case Op::PUSH_LOCAL:
            case Op::STORE_LOCAL:
            case Op::RESET_LOCAL:
            case Op::PUSH_SHARED_LOCAL:
            case Op::STORE_SHARED_LOCAL:
                withOperand(slotText(m, in.arg));
                break;
            case Op::SEND_UNARY:
            case Op::SEND_BINARY:
            case Op::BIN_INT_ADD: case Op::BIN_INT_SUB:
            case Op::BIN_INT_LE:  case Op::BIN_INT_LT:
            case Op::BIN_INT_GE:  case Op::BIN_INT_GT:
            case Op::BIN_INT_EQ:
            case Op::BIN_INT_MUL: case Op::BIN_INT_MOD: case Op::BIN_INT_QUO:
            case Op::BIN_INT_AND: case Op::BIN_INT_OR:
            case Op::ASSERT_LOOP_BOOL:
                withOperand("#" + nameAt(m, in.arg));
                break;
            case Op::SEND_KEYWORD:
            case Op::SEND_SUPER: {
                const std::string sel = nameAt(m, in.arg);
                const unsigned int n = BytecodeModule::sendArgCount(in.op, sel);
                withOperand("#" + sel + ", " + std::to_string(n) + (n == 1 ? " arg" : " args"));
                break;
            }
            case Op::SEND_CALL:
                withOperand("call " + nameAt(m, in.arg));
                break;
            case Op::PUSH_GLOBAL:      case Op::STORE_GLOBAL:
            case Op::PUSH_CAPTURED:    case Op::STORE_CAPTURED:
            case Op::DEFINE_CAPTURED:
            case Op::PUSH_INSTVAR:     case Op::STORE_INSTVAR:
            case Op::PUSH_OWN_INSTVAR: case Op::STORE_CLASSVAR:
            case Op::PUSH_LATE_VAR:    case Op::STORE_LATE_VAR:
            case Op::STORE_CONST_INSTVAR: case Op::STORE_ONCE_INSTVAR:
            case Op::PUSH_CONST_INSTVAR:
                withOperand(nameAt(m, in.arg));
                break;
            case Op::JUMP:
            case Op::JUMP_IF_TRUE:
            case Op::JUMP_IF_FALSE:
            case Op::JUMP_IF_NOT_BOOL:
            case Op::JUMP_IF_NIL:
            case Op::JUMP_IF_NOT_NIL:
                withOperand("-> " + std::to_string(next + in.arg));
                break;
            case Op::JUMP_BACK:
                withOperand(in.arg <= next ? "-> " + std::to_string(next - in.arg)
                                           : std::string("<before the start>"));
                break;
            case Op::PUSH_BLOCK:
            case Op::PUSH_DEOPT_BLOCK:
                if (in.arg < m.numBlocks()) {
                    const std::string& dn = m.block(in.arg).debugName();
                    withOperand(path + "." + std::to_string(in.arg)
                                + (dn.empty() ? std::string() : " (" + dn + ")"));
                } else {
                    withOperand("<block out of range>");
                }
                break;
            case Op::MAKE_ARRAY:
            case Op::MAKE_LITERAL_ARRAY:
            case Op::MAKE_VALUE_SEQUENCE:
                withOperand(std::to_string(in.arg) + (in.arg == 1 ? " element" : " elements"));
                break;
            case Op::RETURN_FIELDS:
                withOperand(std::to_string(in.arg) + (in.arg == 1 ? " field" : " fields"));
                break;
            case Op::MAKE_CAPTURED:
                withOperand(in.arg == 1 ? "child of the inherited dict" : "method root dict");
                break;
            case Op::SEAL_CAPTURED:
                // The names sealed, in the operand column: "k (names: s, x)".
                if (in.arg < m.numSealEntries()) {
                    std::string names;
                    for (const auto& [sym, slot] : m.sealEntry(in.arg).names)
                        names += (names.empty() ? "" : ", ") + nameAt(m, sym);
                    operand = std::to_string(in.arg) + " (names: " + names + ")";
                } else {
                    withOperand("<seal entry out of range>");
                }
                break;
            case Op::IVAR_GROUP:
            case Op::IVAR_GROUP_END:
                if (in.arg < m.numInstVarGroupEntries()) {
                    const auto& e = m.instVarGroupEntry(in.arg);
                    withOperand(nameAt(m, e.nameConst) + ", write "
                                + std::to_string(e.position + 1) + " of "
                                + std::to_string(e.count));
                } else {
                    withOperand("<group entry out of range>");
                }
                break;
            case Op::DEOPT_ENTER:
            case Op::DEOPT_EXIT:
                if (in.arg < m.numDeoptEntries()) {
                    const auto& e = m.deoptEntry(in.arg);
                    std::string names;
                    for (const auto& l : e.locals)
                        names += (names.empty() ? "" : " ") + nameAt(m, l.nameConst)
                               + (l.scope == BytecodeModule::DeoptLocal::kReadOnly
                                      ? std::string("(copy)") : std::string());
                    withOperand("box " + slotText(m, e.boxSlot) + ": "
                                + (names.empty() ? std::string("no locals") : names));
                } else {
                    withOperand("<deopt entry out of range>");
                }
                break;
            default:
                // No operand (the compiler emits 0); show one only if set.
                if (in.arg != 0 || !name) operand = std::to_string(in.arg);
                break;
        }
        if (in.words > 1) note += note.empty() ? "(wide)" : " (wide)";
        std::snprintf(buf, sizeof buf, "    %3zu  %-18s %-6s", in.word, op.c_str(), operand.c_str());
        std::string line = buf;
        if (!note.empty()) line += "; " + note;
        while (!line.empty() && line.back() == ' ') line.pop_back();
        out += line + "\n";
    }

    for (size_t i = 0; i < m.numBlocks(); ++i) {
        out += "\n";
        listModule(m.block(i), path + "." + std::to_string(i), out);
    }
}

} // namespace

std::string disassemble(const BytecodeModule& m, const std::string& path) {
    std::string out;
    listModule(m, path, out);
    return out;
}

} // namespace protoST
