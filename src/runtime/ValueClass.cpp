#include "runtime/ValueClass.h"

#include "primitives/StringSupport.h"
#include "protoST/STRuntime.h"
#include "runtime/BlockCode.h"
#include "runtime/Bootstrap.h"
#include "runtime/ClassedErrorSignal.h"
#include "runtime/InstanceTemplate.h"
#include "runtime/IvarModifiers.h"
#include "protoCore.h"

#include <algorithm>
#include <cctype>
#include <unordered_map>
#include <unordered_set>

namespace protoST {

namespace {

const proto::ProtoString* valueClassKey(proto::ProtoContext* ctx) {
    return proto::ProtoString::createSymbol(ctx, "__value_class__");
}
const proto::ProtoString* valueFieldsKey(proto::ProtoContext* ctx) {
    return proto::ProtoString::createSymbol(ctx, "__value_fields__");
}
const proto::ProtoString* valueDerivedKey(proto::ProtoContext* ctx) {
    return proto::ProtoString::createSymbol(ctx, "__value_derived__");
}
const proto::ProtoString* valueConstructorKey(proto::ProtoContext* ctx) {
    return proto::ProtoString::createSymbol(ctx, "__value_constructor__");
}

// An object that can hold attributes and has a chain: not nil, not a number,
// not a String or a Symbol, and a cell.
bool isChained(proto::ProtoContext* ctx, const proto::ProtoObject* o) {
    return o && o != PROTO_NONE && !o->isInteger(ctx) && !o->isFloat(ctx) && !o->asString(ctx)
           && proto::ProtoObject::isCellPointer(o);
}

// The name a class object carries (`__class_name__`), or "" for none.
std::string classNameOf(const Bootstrap& b, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    const proto::ProtoObject* n = cls->getOwnAttributeDirect(ctx, b.sym.className);
    const proto::ProtoString* str = n && n != PROTO_NONE ? n->asString(ctx) : nullptr;
    return str ? str->toStdString(ctx) : std::string();
}

// The words of the String `cls` owns under `key`.
std::vector<std::string> ownWords(proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                                  const proto::ProtoString* key) {
    const proto::ProtoObject* v = cls->getOwnAttributeDirect(ctx, key);
    const proto::ProtoString* str = v && v != PROTO_NONE ? v->asString(ctx) : nullptr;
    return str ? splitNames(str->toStdString(ctx)) : std::vector<std::string>{};
}

bool ownsValueMark(proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    return cls->getOwnAttributeDirect(ctx, valueClassKey(ctx)) == PROTO_TRUE;
}

// The value superclass of the value class `cls`, or nullptr: its first
// direct parent that is a value class. A value class's mixins declare no
// instance variables (V2) and a mutable class never inherits from a value
// class (V3), so the only parent of `cls` that holds fields is its superclass,
// and the superclass is added last, at the head of the chain.
const proto::ProtoObject* valueSuperclass(const Bootstrap& b, proto::ProtoContext* ctx,
                                          const proto::ProtoObject* cls) {
    for (const proto::ProtoObject* p : directParentClasses(b, ctx, cls))
        if (ownsValueMark(ctx, p)) return p;
    return nullptr;
}

// `cls` and its value superclasses, root first: the classes whose records
// make its layout (a value class's superclass is a value class or holds no
// field, V1).
std::vector<const proto::ProtoObject*> valueChainOf(const Bootstrap& b, proto::ProtoContext* ctx,
                                                    const proto::ProtoObject* cls) {
    std::vector<const proto::ProtoObject*> chain;
    std::unordered_set<const proto::ProtoObject*> seen;
    for (const proto::ProtoObject* k = cls; isChained(ctx, k) && ownsValueMark(ctx, k)
                                            && seen.insert(k).second;
         k = valueSuperclass(b, ctx, k))
        chain.push_back(k);
    std::reverse(chain.begin(), chain.end());
    return chain;
}

std::string joinNames(const std::vector<std::string>& names) {
    std::string out;
    for (const std::string& n : names) {
        if (!out.empty()) out += ' ';
        out += n;
    }
    return out;
}

// Addendum A9: the kernel classes whose instances have a native
// representation. They declare no instance variables, yet `basicNew` cannot
// make one of their instances, so none of them (nor a subclass of one) is the
// superclass of a value class (V18). The value collections of Part B are not
// here: VC2 refuses them (addendum §4.9).
std::vector<const proto::ProtoObject*> nativeRepresentationClasses(const Bootstrap& b) {
    return {b.arrayProto,     b.orderedCollectionProto, b.setProto,        b.dictionaryProto,
            b.bagProto,       b.intervalProto,          b.stringProto,     b.symbolProto,
            b.byteArrayProto, b.numberProto,            b.characterProto,  b.booleanProto,
            b.nilProto,       b.blockProto,             b.futureProto,     b.atomProto,
            b.scopedValueProto, b.exceptionProto,       b.actorProto};
}

// Whether Object understands the unary selector `name`: a method is bound
// under it on Object.
bool objectUnderstands(const Bootstrap& b, proto::ProtoContext* ctx, const std::string& name) {
    const proto::ProtoObject* v =
        b.objectProto->getAttribute(ctx, proto::ProtoString::createSymbol(ctx, name.c_str()));
    if (!v || v == PROTO_NONE) return false;
    if (v->isMethod(ctx)) return true;
    if (!isChained(ctx, v)) return false;
    return blockCodeOf(ctx, v->getOwnAttributeDirect(ctx, b.sym.bcPtr)) != nullptr;
}

[[noreturn]] void refuse(const std::string& text) { throw ClassedErrorSignal("Error", text); }

} // namespace

bool isValueClass(STRuntime&, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    return isChained(ctx, cls) && cls->getAttribute(ctx, valueClassKey(ctx)) == PROTO_TRUE;
}

std::vector<std::string> valueFieldsOf(STRuntime& rt, proto::ProtoContext* ctx,
                                       const proto::ProtoObject* cls) {
    std::vector<std::string> out;
    for (const proto::ProtoObject* k : valueChainOf(rt.bootstrap(), ctx, cls))
        for (std::string& f : ownWords(ctx, k, valueFieldsKey(ctx))) out.push_back(std::move(f));
    return out;
}

std::vector<std::string> valueLayoutOf(STRuntime& rt, proto::ProtoContext* ctx,
                                       const proto::ProtoObject* cls) {
    std::vector<std::string> out;
    for (const proto::ProtoObject* k : valueChainOf(rt.bootstrap(), ctx, cls)) {
        for (std::string& f : ownWords(ctx, k, valueFieldsKey(ctx))) out.push_back(std::move(f));
        for (std::string& f : ownWords(ctx, k, valueDerivedKey(ctx))) out.push_back(std::move(f));
    }
    return out;
}

std::string valueConstructorSelector(const std::vector<std::string>& fields) {
    if (fields.empty()) return "new";
    std::string out;
    for (const std::string& f : fields) out += f + ":";
    return out;
}

std::string withSelectorFor(const std::string& field) {
    std::string tail = field;
    if (!tail.empty() && std::islower(static_cast<unsigned char>(tail[0])))
        tail[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(tail[0])));
    return "with" + tail + ":";
}

void checkValueDeclaration(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                           const proto::ProtoObject* superCls,
                           const std::vector<std::string>& ownFields,
                           const std::vector<std::string>& ownDerived) {
    const Bootstrap& b = rt.bootstrap();
    const std::string name = classNameOf(b, ctx, cls);
    std::vector<std::string> inherited;
    if (isChained(ctx, superCls)) {
        // V18 (addendum A9): a superclass that is, or inherits from, a kernel
        // class with a native representation.
        const std::vector<const proto::ProtoObject*> natives = nativeRepresentationClasses(b);
        bool native = false;
        forClassAndAncestors(ctx, superCls, [&](const proto::ProtoObject* k) {
            native = native || std::find(natives.begin(), natives.end(), k) != natives.end();
        });
        if (native)
            refuse("the value class " + name + " cannot inherit from " + classNameOf(b, ctx, superCls)
                   + ": its instances have a native representation; hold one in a field instead");
        // V1: a superclass that is not a value class declares and inherits no
        // instance variables. The text names the first class of its chain
        // that declares some, with what it declares.
        if (isValueClass(rt, ctx, superCls)) {
            inherited = valueFieldsOf(rt, ctx, superCls);
        } else if (!allInstVarNamesOf(rt, ctx, superCls).empty()) {
            const proto::ProtoString* ivKey = proto::ProtoString::createSymbol(ctx, "__instvar_names__");
            std::string declarer, declared;
            forClassAndAncestors(ctx, superCls, [&](const proto::ProtoObject* k) {
                if (!declarer.empty() || !isChained(ctx, k)) return;
                const std::vector<std::string> own = ownWords(ctx, k, ivKey);
                if (own.empty()) return;
                declarer = classNameOf(b, ctx, k);
                declared = joinNames(own);
            });
            refuse("the value class " + name
                   + " needs a value class or a class without instance variables as its superclass; "
                   + declarer + " declares '" + declared + "'");
        }
    }
    // V2: the uses: mixins declare and inherit no instance variables. They
    // are the direct parents other than the superclass and its ancestors.
    for (const proto::ProtoObject* p : directParentClasses(b, ctx, cls)) {
        if (p == superCls || (isChained(ctx, superCls) && superCls->hasParent(ctx, p) != 0)) continue;
        checkValueClassMixin(rt, ctx, cls, p);
    }
    // V7: the generated selectors of the fields. Two non-derived fields may
    // not generate one withX:, a non-derived field named `all` would generate
    // the generated withAll:, and no field may hide an Object selector behind
    // its reader.
    std::unordered_map<std::string, std::string> withOwner;   // withX: -> field
    for (const std::string& f : inherited) withOwner.emplace(withSelectorFor(f), f);
    for (const std::string& f : ownFields) {
        if (f == "all")
            refuse("the value class " + name
                   + " cannot name a field 'all': its withAll: would collide with the generated withAll:");
        const std::string sel = withSelectorFor(f);
        auto [it, fresh] = withOwner.emplace(sel, f);
        if (!fresh && it->second != f)
            refuse("the value class " + name + " cannot name the fields '" + it->second + "' and '" + f
                   + "': both generate " + sel);
    }
    for (const std::vector<std::string>* names : {&ownFields, &ownDerived})
        for (const std::string& f : *names)
            if (objectUnderstands(b, ctx, f))
                refuse("the value class " + name + " cannot name a field '" + f
                       + "': its reader would hide Object>>" + f);
}

void checkValueClassMixin(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                          const proto::ProtoObject* mixin) {
    const std::vector<std::string> names = allInstVarNamesOf(rt, ctx, mixin);
    if (names.empty()) return;
    const Bootstrap& b = rt.bootstrap();
    refuse("the value class " + classNameOf(b, ctx, cls) + " cannot use " + classNameOf(b, ctx, mixin)
           + ": it declares instance variables ('" + joinNames(names) + "')");
}

void declareValueClass(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                       const std::vector<std::string>& ownFields,
                       const std::vector<std::string>& ownDerived) {
    // The epoch advances when the records are written, and also when a write
    // throws, so no template or cache outlives the records it was built from.
    struct AdvanceLayoutEpoch { ~AdvanceLayoutEpoch() { noteInstanceLayoutChanged(); } } advance;
    auto* mcls = const_cast<proto::ProtoObject*>(cls);
    mcls->setAttribute(ctx, valueClassKey(ctx), PROTO_TRUE);
    mcls->setAttribute(ctx, valueFieldsKey(ctx), ctx->fromUTF8String(joinNames(ownFields).c_str()));
    mcls->setAttribute(ctx, valueDerivedKey(ctx), ctx->fromUTF8String(joinNames(ownDerived).c_str()));
    const std::string selector = valueConstructorSelector(valueFieldsOf(rt, ctx, cls));
    mcls->setAttribute(ctx, valueConstructorKey(ctx), internName(ctx, selector)->asObject(ctx));
}

} // namespace protoST
