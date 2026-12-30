#include "runtime/ValueClass.h"

#include "primitives/StringSupport.h"
#include "protoST/STRuntime.h"
#include "protoST/primitives.h"
#include "runtime/BlockCode.h"
#include "runtime/Bootstrap.h"
#include "runtime/BytecodeModule.h"
#include "runtime/ClassedErrorSignal.h"
#include "runtime/InstanceTemplate.h"
#include "runtime/IvarModifiers.h"
#include "runtime/ListIndex.h"
#include "runtime/NativeError.h"
#include "runtime/TransientPin.h"
#include "protoCore.h"

#include <algorithm>
#include <cctype>
#include <memory>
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
// The class's hidden protocol parent (plan decision D-c).
const proto::ProtoString* valueProtocolKey(proto::ProtoContext* ctx) {
    return proto::ProtoString::createSymbol(ctx, "__value_protocol__");
}
// Owned by a hidden protocol parent only: the class it serves.
const proto::ProtoString* valueProtocolOwnerKey(proto::ProtoContext* ctx) {
    return proto::ProtoString::createSymbol(ctx, "__value_protocol_of__");
}
// Owned by a hidden protocol parent: a String of the fields it holds readers
// for.
const proto::ProtoString* valueReadersKey(proto::ProtoContext* ctx) {
    return proto::ProtoString::createSymbol(ctx, "__value_readers__");
}
// The per-class construction cache (constructValue).
const proto::ProtoString* valueCacheKey(proto::ProtoContext* ctx) {
    return proto::ProtoString::createSymbol(ctx, "__value_cache__");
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

// The String or Symbol `o` owns under `key`, or "".
std::string ownText(proto::ProtoContext* ctx, const proto::ProtoObject* o, const proto::ProtoString* key) {
    const proto::ProtoObject* v = o->getOwnAttributeDirect(ctx, key);
    const proto::ProtoString* str = v && v != PROTO_NONE ? v->asString(ctx) : nullptr;
    return str ? str->toStdString(ctx) : std::string();
}

const proto::ProtoObject* asObj(const proto::ProtoList* l) {
    return reinterpret_cast<const proto::ProtoObject*>(l);
}

// Whether `v` is the native method cell of the primitive `method`: a method
// the value protocol generated, as opposed to a user's.
bool isGenerated(proto::ProtoContext* ctx, const proto::ProtoObject* v, proto::ProtoMethod method) {
    return v && v != PROTO_NONE && v->isMethod(ctx) && v->asMethod(ctx) == method;
}

// ---------------------------------------------------------------------------
// The generated class side (addendum A4, A8): one shared primitive for every
// constructor, one for every V5 refusal.
// ---------------------------------------------------------------------------

const proto::ProtoObject* prim_Value_construct(STRuntime& rt, proto::ProtoContext* ctx,
                                               const proto::ProtoObject* r,
                                               const proto::ProtoObject* const* a, int argc) {
    return constructValue(rt, ctx, r, a, argc);
}

const proto::ProtoObject* prim_Value_refuseInstantiation(STRuntime& rt, proto::ProtoContext* ctx,
                                                         const proto::ProtoObject* r,
                                                         const proto::ProtoObject* const*, int) {
    if (!isValueClass(rt, ctx, r)) throw NativeError("a value-class refusal was sent to a non-value class");
    refuse(valueInstantiationRefusalText(rt, ctx, r));
}

constexpr proto::ProtoMethod kConstructMethod = &primitiveMethod<prim_Value_construct>;
constexpr proto::ProtoMethod kRefuseMethod = &primitiveMethod<prim_Value_refuseInstantiation>;

// The class-side selectors that make an instance without the constructor
// (spec §5.2, addendum A8).
constexpr const char* kInstantiationSelectors[] = {"new", "new:", "basicNew", "basicNew:", "newChild"};

// Binds the generated class side of `cls` on its metaclass for the
// constructor `ctor`: a constructor generated under another selector is
// removed, each refusal is bound where no user method is, and the
// constructor is bound under `ctor`.
void installClassSide(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                      const std::string& ctor) {
    const proto::ProtoObject* meta = ensureMetaclass(rt.bootstrap(), ctx, cls);
    // The selectors are collected first: the callback must not allocate.
    struct Sink { proto::ProtoContext* ctx; std::vector<const proto::ProtoString*> keys; };
    Sink sink{ctx, {}};
    meta->processOwnAttributes(ctx, &sink,
        [](proto::ProtoContext* c, void* self, const proto::ProtoString* key,
           const proto::ProtoObject* v) {
            if (key && isGenerated(c, v, kConstructMethod)) static_cast<Sink*>(self)->keys.push_back(key);
        });
    for (const proto::ProtoString* key : sink.keys)
        if (key->toStdString(ctx) != ctor) meta->removeAttribute(ctx, key);

    const proto::ProtoObject* refuseCell = nullptr;
    TransientPin pinRefuse(ctx, nullptr);
    for (const char* sel : kInstantiationSelectors) {
        if (ctor == sel) continue;
        const proto::ProtoString* key = proto::ProtoString::createSymbol(ctx, sel);
        const proto::ProtoObject* own = meta->getOwnAttributeDirect(ctx, key);
        if (own && own != PROTO_NONE) continue;   // a user's class-side method, or already bound
        if (!refuseCell) {
            refuseCell = ctx->fromMethod(nullptr, kRefuseMethod);
            pinRefuse.reset(refuseCell);
        }
        meta->setAttribute(ctx, key, refuseCell);
    }
    const proto::ProtoString* ctorKey = proto::ProtoString::createSymbol(ctx, ctor.c_str());
    const proto::ProtoObject* own = meta->getOwnAttributeDirect(ctx, ctorKey);
    if (isGenerated(ctx, own, kConstructMethod)) return;
    // checkValueConstructorFree kept every user method off the selector; a
    // refusal bound there by an earlier declaration is replaced.
    const proto::ProtoObject* constructCell = ctx->fromMethod(nullptr, kConstructMethod);
    TransientPin pinConstruct(ctx, constructCell);
    meta->setAttribute(ctx, ctorKey, constructCell);
}

// ---------------------------------------------------------------------------
// The hidden protocol parent (plan decision D-c) and its readers.
// ---------------------------------------------------------------------------

// The reader of `field`: `PUSH_OWN_INSTVAR field; RETURN_TOP` (addendum A5),
// a method object as ConstantConstructor.cpp builds one.
const proto::ProtoObject* buildReader(STRuntime& rt, proto::ProtoContext* ctx,
                                      const std::string& className, const std::string& field) {
    const Bootstrap& b = rt.bootstrap();
    auto module = std::make_unique<BytecodeModule>();
    module->setArgCount(1);                                  // local 0 is self
    module->emitWide(Op::PUSH_OWN_INSTVAR, static_cast<unsigned int>(module->internSymbol(field)));
    module->emit(Op::RETURN_TOP, 0);
    module->setLocalNames({"self"});
    module->setDefiningClass(className);
    module->setDebugName(className + ">>" + field);
    module->setSourceName("<generated reader>");
    const BytecodeModule& code = rt.adoptModule(std::move(module));
    const proto::ProtoObject* codeRef = blockCodeRefFor(rt, ctx, code);
    TransientPin pinCode(ctx, codeRef);
    const proto::ProtoString* names[4] = {b.sym.bcPtr, b.sym.captured, b.sym.homeFrame, b.sym.blockSelf};
    const proto::ProtoObject* values[4] = {codeRef, PROTO_NONE, ctx->fromLong(0), PROTO_NONE};
    return b.closureTemplate->setAttributes(ctx, 4, names, values);
}

// The hidden protocol parent of `cls`, made and placed first in its parents
// when it has none in its chain. A class rebuilt by addBehavior: copies the
// record of its predecessor and keeps its hidden parent in its chain: it
// adopts it.
const proto::ProtoObject* ensureValueProtocol(proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                                              const proto::ProtoObject* objectProto) {
    auto* mcls = const_cast<proto::ProtoObject*>(cls);
    const proto::ProtoObject* h = cls->getOwnAttributeDirect(ctx, valueProtocolKey(ctx));
    if (h && h != PROTO_NONE && cls->hasParent(ctx, h) != 0) {
        if (h->getOwnAttributeDirect(ctx, valueProtocolOwnerKey(ctx)) != cls)
            h->setAttribute(ctx, valueProtocolOwnerKey(ctx), cls);   // mutable: in place
        return h;
    }
    // A child of the superclass the class was declared on, so `superclass`,
    // which walks first parents to the first named class, still answers it.
    const proto::ProtoObject* sup = cls->getFirstParent(ctx);
    if (!sup || sup == PROTO_NONE) sup = objectProto;
    h = sup->newChild(ctx, /*isMutable=*/true);
    TransientPin pinH(ctx, h);
    h->setAttribute(ctx, valueProtocolOwnerKey(ctx), cls);
    // The class's chain is a full linearization: with the hidden parent in
    // front (its own ancestors are all on it), setParents installs it as given.
    const proto::ProtoList* cur = cls->getParents(ctx);
    TransientPin pinCur(ctx, asObj(cur));
    const proto::ProtoList* all = ctx->newList();
    TransientPin pinAll(ctx, asObj(all));
    all = all->appendLast(ctx, h);
    pinAll.reset(asObj(all));
    const proto::proto_ulong n = cur ? cur->getSize(ctx) : 0;
    for (proto::proto_ulong i = 0; i < n; ++i) {
        all = all->appendLast(ctx, cur->getAt(ctx, listIndex(i)));
        pinAll.reset(asObj(all));
    }
    mcls->setParents(ctx, all);   // mutable: in place
    mcls->setAttribute(ctx, valueProtocolKey(ctx), h);
    return h;
}

// Installs on the hidden parent `h` one reader per own field of `cls`, and
// removes those of fields an earlier declaration had.
void installReaders(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                    const proto::ProtoObject* h) {
    std::vector<std::string> fields = ownWords(ctx, cls, valueFieldsKey(ctx));
    for (std::string& d : ownWords(ctx, cls, valueDerivedKey(ctx))) fields.push_back(std::move(d));
    const std::string record = joinNames(fields);
    const std::string previous = ownText(ctx, h, valueReadersKey(ctx));
    if (previous == record && h->hasOwnAttribute(ctx, valueReadersKey(ctx)) == PROTO_TRUE) return;
    for (const std::string& f : splitNames(previous))
        if (std::find(fields.begin(), fields.end(), f) == fields.end())
            h->removeAttribute(ctx, proto::ProtoString::createSymbol(ctx, f.c_str()));
    const std::string className = classNameOf(rt.bootstrap(), ctx, cls);
    for (const std::string& f : fields) {
        const proto::ProtoObject* reader = buildReader(rt, ctx, className, f);
        TransientPin pinReader(ctx, reader);
        stampDefiningClass(rt, ctx, h, reader);
        h->setAttribute(ctx, proto::ProtoString::createSymbol(ctx, f.c_str()), reader);
    }
    h->setAttribute(ctx, valueReadersKey(ctx), ctx->fromUTF8String(record.c_str()));
}

// ---------------------------------------------------------------------------
// The construction cache (plan decision D-d): one ProtoList under
// `__value_cache__`,
//   [epoch, nonDerivedCount, stale, layoutKeys, sources]
// where layoutKeys are the `_iv_` keys of every field in layout order (A2:
// per class, root first, its non-derived fields then its derived ones),
// sources gives, for each of them, the index of the constructor argument it
// receives, or -1 for a derived field, and `stale` is 1 when the class's
// recorded constructor no longer matches its fields (a value superclass was
// redeclared in place, addendum A11). Built once per class and
// instance-layout epoch, as ConstantConstructor.cpp builds its cache.
// ---------------------------------------------------------------------------

const proto::ProtoList* buildValueCache(STRuntime& rt, proto::ProtoContext* ctx,
                                        const proto::ProtoObject* cls, long long epoch) {
    const std::vector<std::string> fields = valueFieldsOf(rt, ctx, cls);
    const bool stale = ownValueConstructorOf(rt, ctx, cls) != valueConstructorSelector(fields);
    TransientPin pinKeys(ctx, nullptr), pinSources(ctx, nullptr), pinCache(ctx, nullptr);
    const proto::ProtoList* keys = ctx->newList();
    pinKeys.reset(asObj(keys));
    const proto::ProtoList* sources = ctx->newList();
    pinSources.reset(asObj(sources));
    // Class by class, root first: its own non-derived fields take the next
    // arguments, its derived fields none (-1).
    long long arg = 0;
    auto add = [&](const std::string& f, long long source) {
        keys = keys->appendLast(ctx, proto::ProtoString::createSymbol(ctx, ("_iv_" + f).c_str())->asObject(ctx));
        pinKeys.reset(asObj(keys));
        sources = sources->appendLast(ctx, ctx->fromLong(source));
        pinSources.reset(asObj(sources));
    };
    for (const proto::ProtoObject* k : valueChainOf(rt.bootstrap(), ctx, cls)) {
        for (const std::string& f : ownWords(ctx, k, valueFieldsKey(ctx))) add(f, arg++);
        for (const std::string& f : ownWords(ctx, k, valueDerivedKey(ctx))) add(f, -1);
    }
    const proto::ProtoList* cache = ctx->newList();
    pinCache.reset(asObj(cache));
    for (const proto::ProtoObject* e : {ctx->fromLong(epoch), ctx->fromLong(static_cast<long long>(fields.size())),
                                        ctx->fromLong(stale ? 1 : 0), asObj(keys), asObj(sources)}) {
        cache = cache->appendLast(ctx, e);
        pinCache.reset(asObj(cache));
    }
    return cache;
}

const proto::ProtoList* valueCache(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    // Read the epoch before the cache, as instanceTemplate does: a
    // declaration landing after this load leaves a cache marked older.
    const long long epoch = instanceLayoutEpoch();
    const proto::ProtoObject* v = cls->getOwnAttributeDirect(ctx, valueCacheKey(ctx));
    if (const proto::ProtoList* l = v && v != PROTO_NONE ? v->asList(ctx) : nullptr) {
        const proto::ProtoObject* e = l->getSize(ctx) == 5 ? l->getAt(ctx, listIndex(0)) : nullptr;
        if (e && proto::isSmallInt(e) && proto::asSmallInt(e) == epoch) return l;
    }
    const proto::ProtoList* l = buildValueCache(rt, ctx, cls, epoch);
    TransientPin pin(ctx, asObj(l));
    // Two threads racing here each publish a valid cache; the later stays.
    cls->setAttribute(ctx, valueCacheKey(ctx), asObj(l));
    return l;
}

// V6: the constructor of the value ancestor of `cls` (or `cls`) that takes
// `argc` arguments, the one a send reached `cls` through.
std::string constructorTaking(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                              int argc) {
    long long count = 0;
    if (argc == 0) return "new";
    for (const proto::ProtoObject* k : valueChainOf(rt.bootstrap(), ctx, cls)) {
        count += static_cast<long long>(ownWords(ctx, k, valueFieldsKey(ctx)).size());
        if (count == argc) return ownText(ctx, k, valueConstructorKey(ctx));
    }
    return "a constructor of " + std::to_string(argc) + " arguments";
}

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
    // V8: the constructor this declaration gives the class does not take the
    // selector of a user's class-side method.
    std::vector<std::string> fields = inherited;
    fields.insert(fields.end(), ownFields.begin(), ownFields.end());
    checkValueConstructorFree(rt, ctx, cls, fields);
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
    installValueProtocol(rt, ctx, cls);
}

void installValueProtocol(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    if (!isChained(ctx, cls) || !ownsValueMark(ctx, cls)) return;
    installClassSide(rt, ctx, cls, ownValueConstructorOf(rt, ctx, cls));
    installReaders(rt, ctx, cls, ensureValueProtocol(ctx, cls, rt.bootstrap().objectProto));
}

void checkValueConstructorFree(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                               const std::vector<std::string>& fields) {
    const Bootstrap& b = rt.bootstrap();
    const proto::ProtoObject* meta = cls->getOwnAttributeDirect(ctx, b.sym.metaclass);
    if (!meta || meta == PROTO_NONE) return;
    const std::string selector = valueConstructorSelector(fields);
    const proto::ProtoObject* own =
        meta->getOwnAttributeDirect(ctx, proto::ProtoString::createSymbol(ctx, selector.c_str()));
    if (!own || own == PROTO_NONE || isGenerated(ctx, own, kConstructMethod)
        || isGenerated(ctx, own, kRefuseMethod))
        return;
    refuse(valueConstructorRedefinitionText(selector, classNameOf(b, ctx, cls)));
}

std::string ownValueConstructorOf(STRuntime&, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    if (!isChained(ctx, cls) || !ownsValueMark(ctx, cls)) return {};
    return ownText(ctx, cls, valueConstructorKey(ctx));
}

void refuseValueInstantiation(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    if (isChained(ctx, cls) && ownsValueMark(ctx, cls))
        refuse(valueInstantiationRefusalText(rt, ctx, cls));
}

std::string valueInstantiationRefusalText(STRuntime& rt, proto::ProtoContext* ctx,
                                          const proto::ProtoObject* cls) {
    return classNameOf(rt.bootstrap(), ctx, cls) + " is a value class: make one with "
           + ownValueConstructorOf(rt, ctx, cls);
}

const proto::ProtoObject* constructValue(STRuntime& rt, proto::ProtoContext* ctx,
                                         const proto::ProtoObject* cls,
                                         const proto::ProtoObject* const* args, int argc) {
    if (!isChained(ctx, cls) || !ownsValueMark(ctx, cls))
        throw NativeError("a value-class constructor was sent to a non-value class");
    const proto::ProtoList* cache = valueCache(rt, ctx, cls);
    TransientPin pinCache(ctx, asObj(cache));
    const std::string name = classNameOf(rt.bootstrap(), ctx, cls);
    // 1. The constructor is the class's own and up to date.
    if (proto::asSmallInt(cache->getAt(ctx, listIndex(2))) != 0)
        refuse("the generated constructor " + ownValueConstructorOf(rt, ctx, cls) + " of " + name
               + " is out of date: a class it inherits from changed its fields; redeclare " + name);
    const long long n = proto::asSmallInt(cache->getAt(ctx, listIndex(1)));
    if (argc != n)
        refuse(name + " is made with " + ownValueConstructorOf(rt, ctx, cls) + ", not "
               + constructorTaking(rt, ctx, cls, argc));
    // 2. The pending fields, in layout order: per class, root first, its
    // received values, then nil for each of its derived fields. A nil field
    // is not written (parent §16).
    const proto::ProtoList* keys = cache->getAt(ctx, listIndex(3))->asList(ctx);
    const proto::ProtoList* sources = cache->getAt(ctx, listIndex(4))->asList(ctx);
    const proto::proto_ulong layout = keys->getSize(ctx);
    std::vector<const proto::ProtoString*> names;
    std::vector<const proto::ProtoObject*> values;
    names.reserve(layout);
    values.reserve(layout);
    for (proto::proto_ulong i = 0; i < layout; ++i) {
        const long long source = proto::asSmallInt(sources->getAt(ctx, listIndex(i)));
        const proto::ProtoObject* v = source >= 0 && source < n ? args[source] : nullptr;
        if (!v || v == PROTO_NONE) continue;
        names.push_back(keys->getAt(ctx, listIndex(i))->asString(ctx));
        values.push_back(v);
    }
    // 4. Birth: one write on the immutable template answers a new immutable
    // object sharing its parent link and shape (addendum A3). With nothing
    // to write, a distinct immutable sibling of the template.
    const proto::ProtoObject* tmpl = instanceTemplate(rt, ctx, cls);
    if (!tmpl) throw NativeError("the value class " + name + " has no instance template");
    TransientPin pinTmpl(ctx, tmpl);
    if (names.empty()) return tmpl->newClone(ctx, /*isMutable=*/false);
    return tmpl->setAttributes(ctx, static_cast<unsigned>(names.size()), names.data(), values.data());
}

const proto::ProtoObject* firstParentPastValueProtocol(proto::ProtoContext* ctx,
                                                       const proto::ProtoObject* cls) {
    const proto::ProtoObject* p = cls->getFirstParent(ctx);
    if (p && p != PROTO_NONE && p->getOwnAttributeDirect(ctx, valueProtocolOwnerKey(ctx)) == cls)
        return p->getFirstParent(ctx);
    return p;
}

const proto::ProtoObject* valueProtocolHolder(proto::ProtoContext* ctx, const proto::ProtoObject* holder) {
    if (!holder || holder == PROTO_NONE || !proto::ProtoObject::isCellPointer(holder)) return holder;
    const proto::ProtoObject* owner = holder->getOwnAttributeDirect(ctx, valueProtocolOwnerKey(ctx));
    return owner && owner != PROTO_NONE ? owner : holder;
}

} // namespace protoST
