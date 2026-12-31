#pragma once
// Small readers of the records a class object owns (its name and the
// space-separated word lists of its declaration records), shared by the
// value classes (ValueClass.cpp), the instance-variable modifiers
// (IvarModifiers.cpp) and the generated constant constructors
// (ConstantConstructor.cpp), which each kept a copy until the 0.20.0 final
// review. Attribute reads only: no allocation beyond the answered strings,
// no user code.

#include "runtime/Bootstrap.h"
#include "runtime/IvarModifierKinds.h"
#include "protoCore.h"

#include <string>
#include <vector>

namespace protoST::classrecords {

// A value that may own declaration records: not nil, not a number, not a
// String or a Symbol.
inline bool isAttributeHolder(proto::ProtoContext* ctx, const proto::ProtoObject* o) {
    return o && o != PROTO_NONE && !o->isInteger(ctx) && !o->isFloat(ctx) && !o->asString(ctx);
}

// An object with a parent chain to walk: an attribute holder that is a cell
// (not an immediate value such as a Boolean or a Character).
inline bool isChainedObject(proto::ProtoContext* ctx, const proto::ProtoObject* o) {
    return isAttributeHolder(ctx, o) && proto::ProtoObject::isCellPointer(o);
}

// The name a class object carries (`__class_name__`), or "" for none.
inline std::string classNameOf(const Bootstrap& b, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    const proto::ProtoObject* n = cls->getOwnAttributeDirect(ctx, b.sym.className);
    const proto::ProtoString* str = n && n != PROTO_NONE ? n->asString(ctx) : nullptr;
    return str ? str->toStdString(ctx) : std::string();
}

// The space-separated words of a String `o` owns under `key`, in order.
inline std::vector<std::string> ownWords(proto::ProtoContext* ctx, const proto::ProtoObject* o,
                                         const proto::ProtoString* key) {
    std::vector<std::string> out;
    if (!isAttributeHolder(ctx, o) || o->hasOwnAttribute(ctx, key) != PROTO_TRUE) return out;
    const proto::ProtoObject* v = o->getOwnAttributeDirect(ctx, key);
    const proto::ProtoString* str = v && v != PROTO_NONE ? v->asString(ctx) : nullptr;
    if (!str) return out;
    return splitNames(str->toStdString(ctx));
}

} // namespace protoST::classrecords
