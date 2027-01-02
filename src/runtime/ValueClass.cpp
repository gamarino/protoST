#include "runtime/ValueClass.h"

#include "primitives/CollectionSupport.h"
#include "primitives/StringSupport.h"
#include "protoST/STRuntime.h"
#include "protoST/primitives.h"
#include "runtime/BlockCode.h"
#include "runtime/Bootstrap.h"
#include "runtime/BytecodeModule.h"
#include "runtime/ClassRecords.h"
#include "runtime/ClassedErrorSignal.h"
#include "runtime/ExecutionEngine.h"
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

// Defined in object_prims.cpp: run a method by name, as a send does.
const proto::ProtoObject* sendDynamic(STRuntime& rt, proto::ProtoContext* ctx,
                                      const proto::ProtoObject* recv,
                                      const proto::ProtoString* selector,
                                      const proto::ProtoObject* const* args, int argc,
                                      bool* understood);

namespace {

// The value-class mark comes from the Bootstrap symbol cache: it is read by
// every V5 refusal check (newChild, the cold path of the instance template)
// and every value birth, where interning the name each time cost about 480
// cycles per call (Task 18).
const proto::ProtoString* valueClassKey(const Bootstrap& b) {
    return b.sym.valueClass;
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
// The class's own pre-birth initialize (addendum A6), a method object.
const proto::ProtoString* prebirthInitializerKey(proto::ProtoContext* ctx) {
    return proto::ProtoString::createSymbol(ctx, "__prebirth_initializer__");
}
// Owned by a value class: a String of the own fields it holds a generated
// withX: for.
const proto::ProtoString* valueUpdatersKey(proto::ProtoContext* ctx) {
    return proto::ProtoString::createSymbol(ctx, "__value_updaters__");
}

// The source name of a generated withX: method, which tells it apart from a
// user's method under the same selector.
constexpr const char* kUpdaterSource = "<generated update>";

// An object that can hold attributes and has a chain: not nil, not a number,
// not a String or a Symbol, and a cell.
using classrecords::classNameOf;
using classrecords::ownWords;
// A value with a parent chain (ClassRecords.h).
inline bool isChained(proto::ProtoContext* ctx, const proto::ProtoObject* o) {
    return classrecords::isChainedObject(ctx, o);
}

bool ownsValueMark(const Bootstrap& b, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    return cls->getOwnAttributeDirect(ctx, valueClassKey(b)) == PROTO_TRUE;
}

// The value superclass of the value class `cls`, or nullptr: its first
// direct parent that is a value class. A value class's mixins declare no
// instance variables (V2) and a mutable class never inherits from a value
// class (V3), so the only parent of `cls` that holds fields is its superclass,
// and the superclass is added last, at the head of the chain.
const proto::ProtoObject* valueSuperclass(const Bootstrap& b, proto::ProtoContext* ctx,
                                          const proto::ProtoObject* cls) {
    for (const proto::ProtoObject* p : directParentClasses(b, ctx, cls))
        if (ownsValueMark(b, ctx, p)) return p;
    return nullptr;
}

// `cls` and its value superclasses, root first: the classes whose records
// make its layout (a value class's superclass is a value class or holds no
// field, V1).
std::vector<const proto::ProtoObject*> valueChainOf(const Bootstrap& b, proto::ProtoContext* ctx,
                                                    const proto::ProtoObject* cls) {
    std::vector<const proto::ProtoObject*> chain;
    std::unordered_set<const proto::ProtoObject*> seen;
    for (const proto::ProtoObject* k = cls; isChained(ctx, k) && ownsValueMark(b, ctx, k)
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

// V11 (spec §5.3): `initialize` sent to a born value. Bound under
// `initialize` on a value class that defines a pre-birth initialize; the
// text names the receiver's class and its constructor.
const proto::ProtoObject* prim_Value_refuseInitialize(STRuntime& rt, proto::ProtoContext* ctx,
                                                      const proto::ProtoObject* r,
                                                      const proto::ProtoObject* const*, int) {
    const proto::ProtoObject* cls = isChained(ctx, r) ? r->getFirstParent(ctx) : nullptr;
    while (cls && cls != PROTO_NONE && !ownsValueMark(rt.bootstrap(), ctx, cls)) cls = cls->getFirstParent(ctx);
    if (!cls || cls == PROTO_NONE) throw NativeError("the initialize of a value class was sent to a non-value");
    refuse("initialize of the value class " + classNameOf(rt.bootstrap(), ctx, cls)
           + " runs only before birth, from " + ownValueConstructorOf(rt, ctx, cls));
}

constexpr proto::ProtoMethod kConstructMethod = &primitiveMethod<prim_Value_construct>;
constexpr proto::ProtoMethod kRefuseMethod = &primitiveMethod<prim_Value_refuseInstantiation>;
constexpr proto::ProtoMethod kRefuseInitializeMethod = &primitiveMethod<prim_Value_refuseInitialize>;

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
//   [epoch, nonDerivedCount, stale, layoutKeys, sources, initializers,
//    staleInitializer]
// where layoutKeys are the `_iv_` keys of every field in layout order (A2:
// per class, root first, its non-derived fields then its derived ones),
// sources gives, for each of them, the index of the constructor argument it
// receives, or -1 for a derived field, and `stale` is 1 when the class's
// recorded constructor no longer matches its fields (a value superclass was
// redeclared in place, addendum A11). `initializers` is the chain of step 3,
// root first, flat: for each class of the chain that owns a pre-birth
// initializer, the method object, then the number of fields its class has
// (the prefix of the layout it receives and answers). `staleInitializer` is
// nil, or the name of the first class of the chain whose initializer was
// compiled for other fields than its class has now (a redeclaration with
// other fields after the initialize was installed). Built once per class and
// instance-layout epoch, as ConstantConstructor.cpp builds its cache;
// installing an initializer advances the epoch.
// ---------------------------------------------------------------------------

const proto::ProtoList* buildValueCache(STRuntime& rt, proto::ProtoContext* ctx,
                                        const proto::ProtoObject* cls, long long epoch) {
    const std::vector<std::string> fields = valueFieldsOf(rt, ctx, cls);
    const bool stale = ownValueConstructorOf(rt, ctx, cls) != valueConstructorSelector(fields);
    TransientPin pinKeys(ctx, nullptr), pinSources(ctx, nullptr), pinCache(ctx, nullptr);
    TransientPin pinInits(ctx, nullptr), pinStale(ctx, nullptr);
    const proto::ProtoList* keys = ctx->newList();
    pinKeys.reset(asObj(keys));
    const proto::ProtoList* sources = ctx->newList();
    pinSources.reset(asObj(sources));
    const proto::ProtoList* inits = ctx->newList();
    pinInits.reset(asObj(inits));
    const proto::ProtoObject* staleInit = PROTO_NONE;
    std::vector<std::string> layout;
    // Class by class, root first: its own non-derived fields take the next
    // arguments, its derived fields none (-1).
    long long arg = 0;
    auto add = [&](const std::string& f, long long source) {
        keys = keys->appendLast(ctx, proto::ProtoString::createSymbol(ctx, ("_iv_" + f).c_str())->asObject(ctx));
        pinKeys.reset(asObj(keys));
        sources = sources->appendLast(ctx, ctx->fromLong(source));
        pinSources.reset(asObj(sources));
        layout.push_back(f);
    };
    const Bootstrap& b = rt.bootstrap();
    for (const proto::ProtoObject* k : valueChainOf(b, ctx, cls)) {
        for (const std::string& f : ownWords(ctx, k, valueFieldsKey(ctx))) add(f, arg++);
        for (const std::string& f : ownWords(ctx, k, valueDerivedKey(ctx))) add(f, -1);
        // Step 3's chain: this class's initializer, on the layout so far.
        const proto::ProtoObject* init = k->getOwnAttributeDirect(ctx, prebirthInitializerKey(ctx));
        if (!init || init == PROTO_NONE) continue;
        const BytecodeModule* code = isChained(ctx, init)
            ? blockCodeOf(ctx, init->getOwnAttributeDirect(ctx, b.sym.bcPtr)) : nullptr;
        if (!code || !code->isPrebirth() || code->prebirthFields() != layout) {
            if (staleInit == PROTO_NONE) {
                staleInit = ctx->fromUTF8String(classNameOf(b, ctx, k).c_str());
                pinStale.reset(staleInit);
            }
            continue;
        }
        inits = inits->appendLast(ctx, init);
        pinInits.reset(asObj(inits));
        inits = inits->appendLast(ctx, ctx->fromLong(static_cast<long long>(layout.size())));
        pinInits.reset(asObj(inits));
    }
    const proto::ProtoList* cache = ctx->newList();
    pinCache.reset(asObj(cache));
    for (const proto::ProtoObject* e : {ctx->fromLong(epoch), ctx->fromLong(static_cast<long long>(fields.size())),
                                        ctx->fromLong(stale ? 1 : 0), asObj(keys), asObj(sources),
                                        asObj(inits), staleInit}) {
        cache = cache->appendLast(ctx, e);
        pinCache.reset(asObj(cache));
    }
    return cache;
}

constexpr proto::proto_ulong kValueCacheSize = 7;

const proto::ProtoList* valueCache(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    // Read the epoch before the cache, as instanceTemplate does: a
    // declaration landing after this load leaves a cache marked older.
    const long long epoch = instanceLayoutEpoch();
    const proto::ProtoObject* v = cls->getOwnAttributeDirect(ctx, rt.bootstrap().sym.valueCache);
    if (const proto::ProtoList* l = v && v != PROTO_NONE ? v->asList(ctx) : nullptr) {
        const proto::ProtoObject* e = l->getSize(ctx) == kValueCacheSize ? l->getAt(ctx, listIndex(0)) : nullptr;
        if (e && proto::isSmallInt(e) && proto::asSmallInt(e) == epoch) return l;
    }
    const proto::ProtoList* l = buildValueCache(rt, ctx, cls, epoch);
    TransientPin pin(ctx, asObj(l));
    // Two threads racing here each publish a valid cache; the later stays.
    cls->setAttribute(ctx, rt.bootstrap().sym.valueCache, asObj(l));
    return l;
}

// Runs one pre-birth initializer (addendum A6) on the first `prefix` pending
// fields, in a nested engine, as a method of `cls` without a receiver: its
// frame's self slot holds the class (the compiler refuses self, so nothing
// reads it but a class variable's lookup). Answers the immutable list of the
// `prefix` fields RETURN_FIELDS made; the caller pins it.
const proto::ProtoList* runPrebirthInitializer(STRuntime& rt, proto::ProtoContext* ctx,
                                               const proto::ProtoObject* cls,
                                               const proto::ProtoObject* init,
                                               const std::vector<const proto::ProtoObject*>& pending,
                                               std::size_t prefix) {
    const Bootstrap& b = rt.bootstrap();
    const BytecodeModule* code = blockCodeOf(ctx, init->getOwnAttributeDirect(ctx, b.sym.bcPtr));
    if (!code || !code->isPrebirth() || code->argCount() != static_cast<int>(prefix) + 1)
        throw NativeError("a pre-birth initializer does not match its class's fields");
    // [self, field 0 .. field prefix-1]: rooted by the caller (the received
    // arguments, the pinned list of the previous initializer) until the
    // engine's frame holds them.
    std::vector<const proto::ProtoObject*> args;
    args.reserve(prefix + 1);
    args.push_back(cls);
    for (std::size_t i = 0; i < prefix; ++i) args.push_back(pending[i]);
    const proto::ProtoObject* captured = init->getOwnAttributeDirect(ctx, b.sym.captured);
    if (captured == PROTO_NONE) captured = nullptr;
    ExecutionEngine eng(rt);
    const proto::ProtoObject* r =
        eng.runWithArgs(ctx, *code, cls, args.data(), static_cast<int>(args.size()), captured);
    const proto::ProtoList* list = r && r != PROTO_NONE ? r->asList(ctx) : nullptr;
    if (!list || list->getSize(ctx) != prefix)
        throw NativeError("a pre-birth initializer did not answer its fields");
    return list;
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

// ---------------------------------------------------------------------------
// Updates, equality and copies (spec §5.4, §5.8; addendum A5; plan decision
// D-c). Every primitive below reads the receiver's raw fields (own
// attributes, never the overridable readers) and builds through
// constructValue, so no path creates a mutable object.
// ---------------------------------------------------------------------------

// The value class of the value `r`: its first parent, which owns the value
// mark (a value is born from the class's instance template, whose parent is
// the class). Throws a NativeError for any other receiver.
const proto::ProtoObject* valueClassOfInstance(const Bootstrap& b, proto::ProtoContext* ctx,
                                               const proto::ProtoObject* r,
                                               const char* what) {
    const proto::ProtoObject* cls = isChained(ctx, r) ? r->getFirstParent(ctx) : nullptr;
    if (!cls || cls == PROTO_NONE || !isChained(ctx, cls) || !ownsValueMark(b, ctx, cls))
        throw NativeError(std::string(what) + " of the value protocol was sent to an object that is not a value");
    return cls;
}

// The raw field of `v` under the `_iv_` key `key`: nil when it is unset.
const proto::ProtoObject* rawField(proto::ProtoContext* ctx, const proto::ProtoObject* v,
                                   const proto::ProtoObject* key) {
    const proto::ProtoObject* f = v->getOwnAttributeDirect(ctx, key->asString(ctx));
    return f ? f : PROTO_NONE;
}

// The receiver's non-derived fields in constructor order (the arguments
// constructValue takes), read raw from the layout of `cache`.
std::vector<const proto::ProtoObject*> constructorArguments(proto::ProtoContext* ctx,
                                                            const proto::ProtoList* cache,
                                                            const proto::ProtoObject* r) {
    const long long n = proto::asSmallInt(cache->getAt(ctx, listIndex(1)));
    const proto::ProtoList* keys = cache->getAt(ctx, listIndex(3))->asList(ctx);
    const proto::ProtoList* sources = cache->getAt(ctx, listIndex(4))->asList(ctx);
    std::vector<const proto::ProtoObject*> args(static_cast<std::size_t>(n), PROTO_NONE);
    const proto::proto_ulong layout = keys->getSize(ctx);
    for (proto::proto_ulong i = 0; i < layout; ++i) {
        const long long source = proto::asSmallInt(sources->getAt(ctx, listIndex(i)));
        if (source >= 0 && source < n) args[static_cast<std::size_t>(source)] = rawField(ctx, r, keys->getAt(ctx, listIndex(i)));
    }
    return args;
}

// The layout slot of the field `name` in `cache`, or -1; `source` receives its
// constructor argument index (-1 for a derived field).
long long layoutSlotOf(proto::ProtoContext* ctx, const proto::ProtoList* cache, const std::string& name,
                       long long& source) {
    const proto::ProtoList* keys = cache->getAt(ctx, listIndex(3))->asList(ctx);
    const proto::ProtoList* sources = cache->getAt(ctx, listIndex(4))->asList(ctx);
    // Compared by spelling with the cached keys: interning `_iv_<name>` on
    // every update would cost a symbol-table lookup per call.
    const std::string wanted = "_iv_" + name;
    const proto::proto_ulong layout = keys->getSize(ctx);
    for (proto::proto_ulong i = 0; i < layout; ++i) {
        const proto::ProtoObject* k = keys->getAt(ctx, listIndex(i));
        const proto::ProtoString* ks = k && k != PROTO_NONE ? k->asString(ctx) : nullptr;
        if (!ks || ks->toStdString(ctx) != wanted) continue;
        source = proto::asSmallInt(sources->getAt(ctx, listIndex(i)));
        return static_cast<long long>(i);
    }
    source = -1;
    return -1;
}

[[noreturn]] void refuseArgument(const std::string& text) { throw ClassedErrorSignal("InvalidArgument", text); }

// `o printString`, as the program would print it.
std::string printStringOf(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* o) {
    bool understood = false;
    const proto::ProtoObject* s = sendDynamic(rt, ctx, o, proto::ProtoString::createSymbol(ctx, "printString"),
                                              nullptr, 0, &understood);
    const proto::ProtoString* str = understood && s && s != PROTO_NONE ? s->asString(ctx) : nullptr;
    return str ? str->toStdString(ctx) : std::string("an object");
}

// `r __withField: #x value: v`, the body of every generated withX: (addendum
// A5): the receiver when `v` is identical to the raw field (spec §5.4: the
// receiver already passed initialize with these exact fields), else the
// receiver's class's constructor over its raw non-derived fields with `x`
// replaced, so every pre-birth initializer runs again.
const proto::ProtoObject* prim_Value_withField(STRuntime& rt, proto::ProtoContext* ctx,
                                               const proto::ProtoObject* r,
                                               const proto::ProtoObject* const* a, int argc) {
    if (argc != 2) throw NativeError("__withField:value: expects 2 args");
    const proto::ProtoObject* cls = valueClassOfInstance(rt.bootstrap(), ctx, r, "__withField:value:");
    const proto::ProtoString* name = a[0] && a[0] != PROTO_NONE ? a[0]->asString(ctx) : nullptr;
    if (!name) throw NativeError("__withField:value: expects a field name");
    const proto::ProtoList* cache = valueCache(rt, ctx, cls);
    TransientPin pinCache(ctx, asObj(cache));
    long long source = -1;
    const std::string field = name->toStdString(ctx);
    const long long slot = layoutSlotOf(ctx, cache, field, source);
    if (slot < 0 || source < 0)
        throw NativeError("__withField:value: '" + field + "' is not a non-derived field of "
                          + classNameOf(rt.bootstrap(), ctx, cls));
    std::vector<const proto::ProtoObject*> args = constructorArguments(ctx, cache, r);
    if (args[static_cast<std::size_t>(source)] == a[1]) return r;
    args[static_cast<std::size_t>(source)] = a[1];
    return constructValue(rt, ctx, cls, args.data(), static_cast<int>(args.size()));
}

// `r withAll: pairs` (spec §5.4): several fields replaced in one birth. The
// argument is a Dictionary or a ValueMap (addendum A13), whose entries are
// read from its map (pre-flight ruling C20: never through `associations`,
// which makes one mutable per entry), or a kernel collection of Associations (an Array, an
// OrderedCollection, a Bag, a Set), read from its immutable snapshot. Every
// check is made before
// anything runs: V17 (an element that is not an Association, an argument that
// is not a collection), V14 (a key that names no field), V15 (a derived
// field), V16 (a field named twice). The receiver answers itself when every
// named value is identical to its field, or nothing is named.
const proto::ProtoObject* prim_Value_withAll(STRuntime& rt, proto::ProtoContext* ctx,
                                             const proto::ProtoObject* r,
                                             const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("withAll: expects 1 arg");
    const proto::ProtoObject* cls = valueClassOfInstance(rt.bootstrap(), ctx, r, "withAll:");
    const Bootstrap& b = rt.bootstrap();
    const proto::ProtoObject* arg = a[0];
    auto malformed = [&](const proto::ProtoObject* o) {
        refuseArgument("withAll: expects field -> value Associations, not " + printStringOf(rt, ctx, o));
    };
    // The pairs, in the argument's order. Everything they point into stays
    // pinned (the map snapshot, the element list) or is reachable from the
    // argument, which the caller roots.
    std::vector<std::pair<const proto::ProtoObject*, const proto::ProtoObject*>> pairs;
    TransientPin pinData(ctx, nullptr);
    if (isChained(ctx, arg) && isDictionary(rt, ctx, arg)) {
        pinData.reset(dictionaryEntries(rt, ctx, arg, pairs));
    } else if (isChained(ctx, arg) && isValueMap(rt, ctx, arg)) {
        // A ValueMap gives its entries as a Dictionary does (addendum A13),
        // read from its map through the hashed helper.
        pinData.reset(hashedCollectionEntries(rt, ctx, arg, pairs));
    } else if (isChained(ctx, arg) && inheritsFromProto(ctx, arg, b.collectionProto, b.objectProto)) {
        // Any other kernel collection is read from its immutable snapshot
        // (its list, or its hashed elements), never converted: an update
        // creates no mutable. A collection without a native store could
        // only be walked through its do:, which gathers into a mutable, so
        // it is refused with V17.
        std::vector<const proto::ProtoObject*> elements;
        const proto::ProtoObject* snapshot = nullptr;
        if (!collectionElementsWithoutMutable(rt, ctx, arg, elements, snapshot)) malformed(arg);
        pinData.reset(snapshot);
        for (const proto::ProtoObject* e : elements) {
            if (!e || !isChained(ctx, e) || !isAssociation(rt, ctx, e)) malformed(e ? e : PROTO_NONE);
            pairs.emplace_back(associationKey(rt, ctx, e), associationValue(rt, ctx, e));
        }
        // An element may be a mutable Association (a user subclass, D77),
        // and the pre-birth initializers run user code that may empty it;
        // a field past an initializer's prefix is then held only by `args`.
        // The pairs are gathered into one pinned immutable list before any
        // user code runs, which keeps every value they name alive until
        // birth.
        if (!pairs.empty()) pinData.reset(asObj(pinnedPairList(ctx, pairs)));
    } else {
        malformed(arg);
    }
    auto className = [&] { return classNameOf(b, ctx, cls); };
    const proto::ProtoList* cache = valueCache(rt, ctx, cls);
    TransientPin pinCache(ctx, asObj(cache));
    std::vector<const proto::ProtoObject*> args = constructorArguments(ctx, cache, r);
    std::vector<bool> named(args.size(), false);
    bool changed = false;
    for (const auto& [key, value] : pairs) {
        const proto::ProtoString* keyStr = key && key != PROTO_NONE ? key->asString(ctx) : nullptr;
        if (!keyStr) refuseArgument("withAll: " + className() + " has no field " + printStringOf(rt, ctx, key));
        const std::string field = keyStr->toStdString(ctx);
        long long source = -1;
        if (layoutSlotOf(ctx, cache, field, source) < 0)
            refuseArgument("withAll: " + className() + " has no field '" + field + "'");
        if (source < 0)
            refuseArgument("withAll: '" + field + "' is a derived field of " + className()
                           + "; initialize computes it");
        const auto s = static_cast<std::size_t>(source);
        if (named[s]) refuseArgument("withAll: names the field '" + field + "' of " + className() + " twice");
        named[s] = true;
        if (args[s] != value) changed = true;
        args[s] = value;
    }
    if (!changed) return r;
    return constructValue(rt, ctx, cls, args.data(), static_cast<int>(args.size()));
}

// `r = o` (addendum A5): `o` is a value of the same class (`==`) and every
// non-derived field is `=`; derived fields are functions of the others.
const proto::ProtoObject* prim_Value_equal(STRuntime& rt, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* r,
                                           const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("= expects 1 arg");
    const proto::ProtoObject* cls = valueClassOfInstance(rt.bootstrap(), ctx, r, "=");
    const proto::ProtoObject* o = a[0];
    if (!isChained(ctx, o) || o->getFirstParent(ctx) != cls) return PROTO_FALSE;
    const proto::ProtoList* cache = valueCache(rt, ctx, cls);
    TransientPin pinCache(ctx, asObj(cache));
    const std::vector<const proto::ProtoObject*> mine = constructorArguments(ctx, cache, r);
    const std::vector<const proto::ProtoObject*> theirs = constructorArguments(ctx, cache, o);
    const proto::ProtoString* eq = proto::ProtoString::createSymbol(ctx, "=");
    for (std::size_t i = 0; i < mine.size(); ++i) {
        bool understood = false;
        const proto::ProtoObject* same = sendDynamic(rt, ctx, mine[i], eq, &theirs[i], 1, &understood);
        if (!understood || same != PROTO_TRUE) return PROTO_FALSE;
    }
    return PROTO_TRUE;
}

// `r hash` (addendum A5): the class's identity hash folded with each
// non-derived field's hash through `__hashMix:`; deterministic within a run
// and equal for `=` values.
const proto::ProtoObject* prim_Value_hash(STRuntime& rt, proto::ProtoContext* ctx,
                                          const proto::ProtoObject* r,
                                          const proto::ProtoObject* const*, int) {
    const proto::ProtoObject* cls = valueClassOfInstance(rt.bootstrap(), ctx, r, "hash");
    const proto::ProtoList* cache = valueCache(rt, ctx, cls);
    TransientPin pinCache(ctx, asObj(cache));
    const std::vector<const proto::ProtoObject*> fields = constructorArguments(ctx, cache, r);
    bool understood = false;
    const proto::ProtoObject* h =
        sendDynamic(rt, ctx, cls, proto::ProtoString::createSymbol(ctx, "identityHash"), nullptr, 0, &understood);
    const proto::ProtoString* mix = proto::ProtoString::createSymbol(ctx, "__hashMix:");
    for (const proto::ProtoObject* f : fields) {
        if (!understood || !h || !h->isInteger(ctx)) throw NativeError("the hash of a value is not an Integer");
        h = sendDynamic(rt, ctx, h, mix, &f, 1, &understood);
    }
    if (!understood || !h || !h->isInteger(ctx)) throw NativeError("the hash of a value is not an Integer");
    return h;
}

// `r copy`, `r shallowCopy` (spec §5.8): a value never changes, so a copy is
// indistinguishable from it; the receiver answers itself.
const proto::ProtoObject* prim_Value_copy(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                          const proto::ProtoObject* const*, int) {
    valueClassOfInstance(rt.bootstrap(), ctx, r, "copy");
    return r;
}

// `r deepCopy` (spec §5.8): a value of the receiver's class built through the
// constructor from the deepCopy of each non-derived field; its initializers
// run.
const proto::ProtoObject* prim_Value_deepCopy(STRuntime& rt, proto::ProtoContext* ctx,
                                              const proto::ProtoObject* r,
                                              const proto::ProtoObject* const*, int) {
    const proto::ProtoObject* cls = valueClassOfInstance(rt.bootstrap(), ctx, r, "deepCopy");
    const proto::ProtoList* cache = valueCache(rt, ctx, cls);
    TransientPin pinCache(ctx, asObj(cache));
    std::vector<const proto::ProtoObject*> args = constructorArguments(ctx, cache, r);
    // Each copy is kept in an immutable list until birth.
    TransientPin pinCopies(ctx, nullptr);
    const proto::ProtoList* copies = ctx->newList();
    pinCopies.reset(asObj(copies));
    const proto::ProtoString* deep = proto::ProtoString::createSymbol(ctx, "deepCopy");
    for (const proto::ProtoObject*& f : args) {
        bool understood = false;
        const proto::ProtoObject* c = sendDynamic(rt, ctx, f, deep, nullptr, 0, &understood);
        if (!understood) throw NativeError("deepCopy: a field does not understand deepCopy");
        f = c ? c : PROTO_NONE;
        copies = copies->appendLast(ctx, f);
        pinCopies.reset(asObj(copies));
    }
    return constructValue(rt, ctx, cls, args.data(), static_cast<int>(args.size()));
}

constexpr proto::ProtoMethod kWithFieldMethod = &primitiveMethod<prim_Value_withField>;
constexpr proto::ProtoMethod kWithAllMethod = &primitiveMethod<prim_Value_withAll>;
constexpr proto::ProtoMethod kEqualMethod = &primitiveMethod<prim_Value_equal>;
constexpr proto::ProtoMethod kHashMethod = &primitiveMethod<prim_Value_hash>;
constexpr proto::ProtoMethod kCopyMethod = &primitiveMethod<prim_Value_copy>;
constexpr proto::ProtoMethod kDeepCopyMethod = &primitiveMethod<prim_Value_deepCopy>;

// Binds the primitive `method` under `selector` on `holder` unless it is
// already bound there.
void bindGenerated(proto::ProtoContext* ctx, const proto::ProtoObject* holder, const char* selector,
                   proto::ProtoMethod method) {
    const proto::ProtoString* key = proto::ProtoString::createSymbol(ctx, selector);
    if (isGenerated(ctx, holder->getOwnAttributeDirect(ctx, key), method)) return;
    const proto::ProtoObject* cell = ctx->fromMethod(nullptr, method);
    TransientPin pin(ctx, cell);
    holder->setAttribute(ctx, key, cell);
}

// Removes the primitive `method` bound under `selector` on `holder`, if any.
void unbindGenerated(proto::ProtoContext* ctx, const proto::ProtoObject* holder, const char* selector,
                     proto::ProtoMethod method) {
    const proto::ProtoString* key = proto::ProtoString::createSymbol(ctx, selector);
    if (isGenerated(ctx, holder->getOwnAttributeDirect(ctx, key), method))
        holder->removeAttribute(ctx, key);
}

// Whether `v` is a generated withX: method.
bool isGeneratedUpdater(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* v) {
    if (!v || v == PROTO_NONE || !isChained(ctx, v)) return false;
    const BytecodeModule* code = blockCodeOf(ctx, v->getOwnAttributeDirect(ctx, rt.bootstrap().sym.bcPtr));
    return code && code->sourceName() == kUpdaterSource;
}

// The withX: of `field` (addendum A5): `PUSH_SELF; PUSH_CONST #field;
// PUSH_LOCAL 1; SEND_KEYWORD #__withField:value:; RETURN_TOP`, a method
// object as buildReader makes one.
const proto::ProtoObject* buildUpdater(STRuntime& rt, proto::ProtoContext* ctx,
                                       const std::string& className, const std::string& field) {
    const Bootstrap& b = rt.bootstrap();
    auto module = std::make_unique<BytecodeModule>();
    module->setArgCount(2);                                  // local 0 is self, local 1 the value
    module->emit(Op::PUSH_SELF, 0);
    module->emitWide(Op::PUSH_CONST, static_cast<unsigned int>(module->internSymbol(field)));
    module->emitWide(Op::PUSH_LOCAL, 1);
    module->emitWide(Op::SEND_KEYWORD, static_cast<unsigned int>(module->internSymbol("__withField:value:")));
    module->emit(Op::RETURN_TOP, 0);
    module->setLocalNames({"self", "value"});
    module->setDefiningClass(className);
    module->setDebugName(className + ">>" + withSelectorFor(field));
    module->setSourceName(kUpdaterSource);
    const BytecodeModule& code = rt.adoptModule(std::move(module));
    const proto::ProtoObject* codeRef = blockCodeRefFor(rt, ctx, code);
    TransientPin pinCode(ctx, codeRef);
    const proto::ProtoString* names[4] = {b.sym.bcPtr, b.sym.captured, b.sym.homeFrame, b.sym.blockSelf};
    const proto::ProtoObject* values[4] = {codeRef, PROTO_NONE, ctx->fromLong(0), PROTO_NONE};
    return b.closureTemplate->setAttributes(ctx, 4, names, values);
}

// The generated updates of `cls` (spec §5.2, addendum A5), on the class
// itself, where V8 keeps every user method off their selectors: one withX:
// per own non-derived field (a subclass inherits its superclass's), and, on a
// root value class, the shared withAll: and __withField:value:. A
// redeclaration removes the withX: of a field it no longer has.
void installUpdaters(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    const std::vector<std::string> fields = ownWords(ctx, cls, valueFieldsKey(ctx));
    const std::string record = joinNames(fields);
    const std::string previous = ownText(ctx, cls, valueUpdatersKey(ctx));
    auto* mcls = const_cast<proto::ProtoObject*>(cls);
    for (const std::string& f : splitNames(previous)) {
        if (std::find(fields.begin(), fields.end(), f) != fields.end()) continue;
        const proto::ProtoString* key = proto::ProtoString::createSymbol(ctx, withSelectorFor(f).c_str());
        if (isGeneratedUpdater(rt, ctx, cls->getOwnAttributeDirect(ctx, key))) mcls->removeAttribute(ctx, key);
    }
    const std::string className = classNameOf(rt.bootstrap(), ctx, cls);
    for (const std::string& f : fields) {
        const proto::ProtoString* key = proto::ProtoString::createSymbol(ctx, withSelectorFor(f).c_str());
        if (isGeneratedUpdater(rt, ctx, cls->getOwnAttributeDirect(ctx, key))) continue;
        const proto::ProtoObject* updater = buildUpdater(rt, ctx, className, f);
        TransientPin pinUpdater(ctx, updater);
        stampDefiningClass(rt, ctx, cls, updater);
        mcls->setAttribute(ctx, key, updater);
    }
    if (previous != record || cls->hasOwnAttribute(ctx, valueUpdatersKey(ctx)) != PROTO_TRUE)
        mcls->setAttribute(ctx, valueUpdatersKey(ctx), ctx->fromUTF8String(record.c_str()));
    if (valueSuperclass(rt.bootstrap(), ctx, cls)) return;   // inherited from the root
    bindGenerated(ctx, cls, "withAll:", kWithAllMethod);
    bindGenerated(ctx, cls, "__withField:value:", kWithFieldMethod);
}

// The overridable shared protocol (addendum A5, plan decision D-c): `=`,
// `hash`, `copy`, `shallowCopy` and `deepCopy` on the hidden parent of a root
// value class only. A value subclass reaches them through its superclass, so
// a user's override on the superclass applies to the subclass too.
void installSharedProtocol(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                           const proto::ProtoObject* h) {
    struct Entry { const char* selector; proto::ProtoMethod method; };
    static constexpr Entry kShared[] = {{"=", kEqualMethod},         {"hash", kHashMethod},
                                        {"copy", kCopyMethod},       {"shallowCopy", kCopyMethod},
                                        {"deepCopy", kDeepCopyMethod}};
    const bool root = valueSuperclass(rt.bootstrap(), ctx, cls) == nullptr;
    for (const Entry& e : kShared) {
        if (root) bindGenerated(ctx, h, e.selector, e.method);
        else unbindGenerated(ctx, h, e.selector, e.method);
    }
}

} // namespace

bool isValueClass(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    return isChained(ctx, cls) && cls->getAttribute(ctx, valueClassKey(rt.bootstrap())) == PROTO_TRUE;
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
    return valueWithSelectorFor(field);   // shared with the compiler (IvarModifierKinds.h)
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
    checkValueUpdatesFree(rt, ctx, cls, fields);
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
    mcls->setAttribute(ctx, valueClassKey(rt.bootstrap()), PROTO_TRUE);
    mcls->setAttribute(ctx, valueFieldsKey(ctx), ctx->fromUTF8String(joinNames(ownFields).c_str()));
    mcls->setAttribute(ctx, valueDerivedKey(ctx), ctx->fromUTF8String(joinNames(ownDerived).c_str()));
    const std::string selector = valueConstructorSelector(valueFieldsOf(rt, ctx, cls));
    mcls->setAttribute(ctx, valueConstructorKey(ctx), internName(ctx, selector)->asObject(ctx));
    installValueProtocol(rt, ctx, cls);
}

void installValueProtocol(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    if (!isChained(ctx, cls) || !ownsValueMark(rt.bootstrap(), ctx, cls)) return;
    installClassSide(rt, ctx, cls, ownValueConstructorOf(rt, ctx, cls));
    installUpdaters(rt, ctx, cls);
    const proto::ProtoObject* h = ensureValueProtocol(ctx, cls, rt.bootstrap().objectProto);
    installReaders(rt, ctx, cls, h);
    installSharedProtocol(rt, ctx, cls, h);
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

bool isValueUpdateSelector(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                           const std::string& selector) {
    if (selector.size() < 5 || selector.compare(0, 4, "with") != 0 || !isValueClass(rt, ctx, cls)) return false;
    if (selector == "withAll:") return true;
    for (const std::string& f : valueFieldsOf(rt, ctx, cls))
        if (withSelectorFor(f) == selector) return true;
    return false;
}

void checkValueUpdatesFree(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                           const std::vector<std::string>& fields) {
    for (const std::string& f : fields) {
        const std::string selector = withSelectorFor(f);
        const proto::ProtoObject* own =
            cls->getOwnAttributeDirect(ctx, proto::ProtoString::createSymbol(ctx, selector.c_str()));
        if (!own || own == PROTO_NONE || isGeneratedUpdater(rt, ctx, own)) continue;
        refuse(valueUpdateRedefinitionText(selector, classNameOf(rt.bootstrap(), ctx, cls)));
    }
}

std::string ownValueConstructorOf(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    if (!isChained(ctx, cls) || !ownsValueMark(rt.bootstrap(), ctx, cls)) return {};
    return ownText(ctx, cls, valueConstructorKey(ctx));
}

namespace {

// refuseValueInstantiation's refusals for the mark `mark` that `cls` owns.
void refuseValueOrPendingMark(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                              const proto::ProtoObject* mark) {
    if (mark == PROTO_TRUE) refuse(valueInstantiationRefusalText(rt, ctx, cls));
    if (mark == PROTO_FALSE)
        refuse(classNameOf(rt.bootstrap(), ctx, cls)
               + " is being declared as a value class: it makes no instance until its declaration completes");
}

} // namespace

void refuseValueInstantiation(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    if (!isChained(ctx, cls)) return;
    refuseValueOrPendingMark(rt, ctx, cls, cls->getOwnAttributeDirect(ctx, valueClassKey(rt.bootstrap())));
}

bool mayBuildInstanceTemplate(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    if (!isChained(ctx, cls)) return true;
    const Bootstrap& b = rt.bootstrap();
    const proto::ProtoObject* mark = cls->getOwnAttributeDirect(ctx, valueClassKey(b));
    refuseValueOrPendingMark(rt, ctx, cls, mark);
    if (mark == reinterpret_cast<const proto::ProtoObject*>(b.sym.kernelValueClass)) return false;
    // A program's subclass of String or Symbol owns no mark, and its
    // instance is a string cell, whose class is always String: it holds no
    // template either, so a class-side super send to basicNew inherited from
    // String's metaclass answers '' too (S60). The chain read runs on this
    // cold path only, so every allocation of such a subclass takes it.
    // A class that inherits from the kernel's Fraction (a program's
    // subclass, a class given it as a mixin) holds none either: every
    // allocation answers its immutable empty form (D84, the same rule).
    if (b.stringProto && inheritsFromProto(ctx, cls, b.stringProto, b.objectProto)) return false;
    return !(b.fractionClass && inheritsFromProto(ctx, cls, b.fractionClass, b.objectProto));
}

void refusePendingValueParent(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* parent) {
    if (isPendingValueClass(rt, ctx, parent))
        refuse(classNameOf(rt.bootstrap(), ctx, parent)
               + " is being declared as a value class: it is no superclass or mixin until its declaration completes");
}

bool isPendingValueClass(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    return isChained(ctx, cls) && cls->getOwnAttributeDirect(ctx, valueClassKey(rt.bootstrap())) == PROTO_FALSE;
}

void markPendingValueClass(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    cls->setAttribute(ctx, valueClassKey(rt.bootstrap()), PROTO_FALSE);
}

bool ownsValueClassMark(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    return ownsValueMark(rt.bootstrap(), ctx, cls);
}

const proto::ProtoObject* copyValueWithFields(STRuntime& rt, proto::ProtoContext* ctx,
                                              const proto::ProtoObject* r,
                                              const std::vector<const proto::ProtoString*>& keys,
                                              const std::vector<const proto::ProtoObject*>& values) {
    const proto::ProtoObject* cls = valueClassOfInstance(rt.bootstrap(), ctx, r, "__copyWithInstVarValues:");
    const proto::ProtoList* cache = valueCache(rt, ctx, cls);
    TransientPin pinCache(ctx, asObj(cache));
    // The receiver's fields in constructor order, each replaced by the value
    // given under its key; a derived field's value is dropped (initialize
    // computes it again).
    std::vector<const proto::ProtoObject*> args = constructorArguments(ctx, cache, r);
    const proto::ProtoList* layoutKeys = cache->getAt(ctx, listIndex(3))->asList(ctx);
    const proto::ProtoList* sources = cache->getAt(ctx, listIndex(4))->asList(ctx);
    const proto::proto_ulong layout = layoutKeys->getSize(ctx);
    for (std::size_t j = 0; j < keys.size(); ++j)
        for (proto::proto_ulong i = 0; i < layout; ++i) {
            if (layoutKeys->getAt(ctx, listIndex(i))->asString(ctx) != keys[j]) continue;
            const long long source = proto::asSmallInt(sources->getAt(ctx, listIndex(i)));
            if (source >= 0 && static_cast<std::size_t>(source) < args.size())
                args[static_cast<std::size_t>(source)] = values[j];
            break;
        }
    return constructValue(rt, ctx, cls, args.data(), static_cast<int>(args.size()));
}

void refuseKernelValueFill(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    if (!isChained(ctx, cls)) return;
    const Bootstrap& b = rt.bootstrap();
    // A class that inherits from the kernel's Fraction is refused too (D84):
    // its instances are born immutable, and it holds no template, so this
    // chain read runs only on the allocators' cold path.
    if (cls->getOwnAttributeDirect(ctx, valueClassKey(b))
            == reinterpret_cast<const proto::ProtoObject*>(b.sym.kernelValueClass)
        || (b.fractionClass && inheritsFromProto(ctx, cls, b.fractionClass, b.objectProto)))
        refuse(classNameOf(b, ctx, cls)
               + " makes only immutable instances: signal and a constant constructor, which fill a new instance, make none");
}

void markKernelValueClass(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    const Bootstrap& b = rt.bootstrap();
    cls->setAttribute(ctx, valueClassKey(b), reinterpret_cast<const proto::ProtoObject*>(b.sym.kernelValueClass));
    // A marked class never holds a usable instance template (S61): one made
    // before the mark, by an allocation while its kernel file loaded, is
    // made stale here, and the cold path builds no other.
    noteInstanceLayoutChanged();
}

bool ownsValueOrKernelValueMark(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    const Bootstrap& b = rt.bootstrap();
    const proto::ProtoObject* mark = cls->getOwnAttributeDirect(ctx, valueClassKey(b));
    return mark == PROTO_TRUE || mark == reinterpret_cast<const proto::ProtoObject*>(b.sym.kernelValueClass);
}

bool ownsValueOrPendingMark(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls) {
    const proto::ProtoObject* mark = cls->getOwnAttributeDirect(ctx, valueClassKey(rt.bootstrap()));
    return mark == PROTO_TRUE || mark == PROTO_FALSE;
}

std::string valueInstantiationRefusalText(STRuntime& rt, proto::ProtoContext* ctx,
                                          const proto::ProtoObject* cls) {
    return classNameOf(rt.bootstrap(), ctx, cls) + " is a value class: make one with "
           + ownValueConstructorOf(rt, ctx, cls);
}

const proto::ProtoObject* constructValue(STRuntime& rt, proto::ProtoContext* ctx,
                                         const proto::ProtoObject* cls,
                                         const proto::ProtoObject* const* args, int argc) {
    if (!isChained(ctx, cls) || !ownsValueMark(rt.bootstrap(), ctx, cls))
        throw NativeError("a value-class constructor was sent to a non-value class");
    const proto::ProtoList* cache = valueCache(rt, ctx, cls);
    TransientPin pinCache(ctx, asObj(cache));
    // The class name only for a refusal's text: a birth that succeeds
    // builds no string.
    auto name = [&] { return classNameOf(rt.bootstrap(), ctx, cls); };
    // 1. The constructor is the class's own and up to date.
    if (proto::asSmallInt(cache->getAt(ctx, listIndex(2))) != 0)
        refuse("the generated constructor " + ownValueConstructorOf(rt, ctx, cls) + " of " + name()
               + " is out of date: a class it inherits from changed its fields; redeclare " + name());
    const long long n = proto::asSmallInt(cache->getAt(ctx, listIndex(1)));
    if (argc != n)
        refuse(name() + " is made with " + ownValueConstructorOf(rt, ctx, cls) + ", not "
               + constructorTaking(rt, ctx, cls, argc));
    // 2. The pending fields, in layout order: per class, root first, its
    // received values, then nil for each of its derived fields. A nil field
    // is not written (parent §16).
    const proto::ProtoList* keys = cache->getAt(ctx, listIndex(3))->asList(ctx);
    const proto::ProtoList* sources = cache->getAt(ctx, listIndex(4))->asList(ctx);
    const proto::proto_ulong layout = keys->getSize(ctx);
    std::vector<const proto::ProtoObject*> pending(layout, PROTO_NONE);
    for (proto::proto_ulong i = 0; i < layout; ++i) {
        const long long source = proto::asSmallInt(sources->getAt(ctx, listIndex(i)));
        const proto::ProtoObject* v = source >= 0 && source < n ? args[source] : nullptr;
        if (v) pending[i] = v;
    }
    // 3. The pre-birth initializers, root first, each on the prefix of the
    // pending fields its class has. Prefixes only grow along the chain, so
    // the latest answered list holds every field an initializer has set; it
    // stays pinned until birth, and the fields past it are the received
    // arguments, which the caller roots.
    const proto::ProtoObject* staleInit = cache->getAt(ctx, listIndex(6));
    if (staleInit && staleInit != PROTO_NONE && staleInit->asString(ctx)) {
        const std::string owner = staleInit->asString(ctx)->toStdString(ctx);
        refuse("the initialize of the value class " + owner
               + " was compiled for other fields than it has now; define it again");
    }
    const proto::ProtoList* inits = cache->getAt(ctx, listIndex(5))->asList(ctx);
    TransientPin pinFields(ctx, nullptr);
    for (proto::proto_ulong j = 0; inits && j + 1 < inits->getSize(ctx); j += 2) {
        const auto prefix = static_cast<std::size_t>(proto::asSmallInt(inits->getAt(ctx, listIndex(j + 1))));
        const proto::ProtoList* answered =
            runPrebirthInitializer(rt, ctx, cls, inits->getAt(ctx, listIndex(j)), pending, prefix);
        pinFields.reset(asObj(answered));
        for (std::size_t i = 0; i < prefix; ++i) {
            const proto::ProtoObject* v = answered->getAt(ctx, listIndex(i));
            pending[i] = v ? v : PROTO_NONE;
        }
    }
    std::vector<const proto::ProtoString*> names;
    std::vector<const proto::ProtoObject*> values;
    names.reserve(layout);
    values.reserve(layout);
    for (proto::proto_ulong i = 0; i < layout; ++i) {
        if (pending[i] == PROTO_NONE) continue;
        names.push_back(keys->getAt(ctx, listIndex(i))->asString(ctx));
        values.push_back(pending[i]);
    }
    // 4. Birth: one write on the immutable template answers a new immutable
    // object sharing its parent link and shape (addendum A3). With nothing
    // to write, a distinct immutable sibling of the template.
    const proto::ProtoObject* tmpl = valueTemplate(rt, ctx, cls);
    if (!tmpl) throw NativeError("the value class " + name() + " has no instance template");
    TransientPin pinTmpl(ctx, tmpl);
    if (names.empty()) return tmpl->newClone(ctx, /*isMutable=*/false);
    return tmpl->setAttributes(ctx, static_cast<unsigned>(names.size()), names.data(), values.data());
}

bool isPrebirthInitializerInstall(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                                  const std::string& selector, const proto::ProtoObject* methodObj) {
    const Bootstrap& b = rt.bootstrap();
    const BytecodeModule* code = isChained(ctx, methodObj)
        ? blockCodeOf(ctx, methodObj->getOwnAttributeDirect(ctx, b.sym.bcPtr)) : nullptr;
    const bool prebirth = code && code->isPrebirth();
    const bool valueClass = isValueClass(rt, ctx, cls);
    const std::string name = isChained(ctx, cls) ? classNameOf(b, ctx, cls) : std::string();
    // A pre-birth module is compiled for one value class: installed on any
    // other, even one with the same fields, it is refused.
    if (prebirth && (!valueClass || selector != "initialize" || code->definingClass() != name))
        refuse("the pre-birth initialize compiled for " + code->definingClass() + " cannot be installed as "
               + name + ">>" + selector + ": " + name + " is not that value class");
    if (!valueClass || selector != "initialize") return false;
    // V9: the compiler did not know the class as a value class, or saw only
    // part of its chain, so it could not give the initializer the class's
    // fields.
    if (!prebirth || code->prebirthFields() != valueLayoutOf(rt, ctx, cls)) {
        std::string text = "initialize of the value class " + name
                           + " must be compiled with its class declaration in view";
        // Compiled for other fields: the compiler saw only part of the chain,
        // or a later declaration of the class in the same module (ledger 59).
        // Naming both field lists tells the two from a class it never knew.
        if (prebirth)
            text += "; it was compiled for the fields '" + joinNames(code->prebirthFields()) + "', and "
                    + name + " has '" + joinNames(valueLayoutOf(rt, ctx, cls)) + "'";
        if (code) text += " (line " + std::to_string(code->methodLine()) + ")";
        refuse(text);
    }
    return true;
}

void installPrebirthInitializer(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                                const proto::ProtoObject* methodObj) {
    // The construction caches of the class and of its value subclasses hold
    // the old chain; the epoch advances when the record is written (and when
    // a write throws).
    struct AdvanceLayoutEpoch { ~AdvanceLayoutEpoch() { noteInstanceLayoutChanged(); } } advance;
    auto* mcls = const_cast<proto::ProtoObject*>(cls);
    mcls->setAttribute(ctx, prebirthInitializerKey(ctx), methodObj);
    const proto::ProtoString* initKey = proto::ProtoString::createSymbol(ctx, "initialize");
    if (isGenerated(ctx, cls->getOwnAttributeDirect(ctx, initKey), kRefuseInitializeMethod)) return;
    const proto::ProtoObject* stub = ctx->fromMethod(nullptr, kRefuseInitializeMethod);
    TransientPin pinStub(ctx, stub);
    mcls->setAttribute(ctx, initKey, stub);
}

bool isDerivedValueField(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                         const std::string& field) {
    for (const proto::ProtoObject* k : valueChainOf(rt.bootstrap(), ctx, cls))
        for (const std::string& d : ownWords(ctx, k, valueDerivedKey(ctx)))
            if (d == field) return true;
    return false;
}

const proto::ProtoObject* firstParentPastValueProtocol(proto::ProtoContext* ctx,
                                                       const proto::ProtoObject* cls) {
    const proto::ProtoObject* p = cls->getFirstParent(ctx);
    if (p && p != PROTO_NONE && p->getOwnAttributeDirect(ctx, valueProtocolOwnerKey(ctx)) == cls)
        return p->getFirstParent(ctx);
    return p;
}

const proto::ProtoObject* valueProtocolHolder(proto::ProtoContext* ctx, const proto::ProtoObject* holder,
                                              const proto::ProtoObject* from) {
    if (!holder || holder == PROTO_NONE || !proto::ProtoObject::isCellPointer(holder)) return holder;
    const proto::ProtoObject* owner = holder->getOwnAttributeDirect(ctx, valueProtocolOwnerKey(ctx));
    if (!owner || owner == PROTO_NONE) return holder;   // not a hidden protocol parent
    const proto::ProtoString* key = valueProtocolKey(ctx);
    if (isChained(ctx, from)) {
        if (from->getOwnAttributeDirect(ctx, key) == holder) return from;
        if (const proto::ProtoList* chain = from->getParents(ctx)) {
            TransientPin pinChain(ctx, asObj(chain));
            const proto::proto_ulong n = chain->getSize(ctx);
            for (proto::proto_ulong i = 0; i < n; ++i) {
                const proto::ProtoObject* p = chain->getAt(ctx, listIndex(i));
                if (isChained(ctx, p) && p->getOwnAttributeDirect(ctx, key) == holder) return p;
            }
        }
    }
    return owner;
}

std::string valueWriteRefusalText(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                  const std::string& field) {
    if (!isChained(ctx, r)) return {};
    const proto::ProtoObject* cls = r->getFirstParent(ctx);
    if (!isChained(ctx, cls) || !ownsValueMark(rt.bootstrap(), ctx, cls)) return {};
    const std::vector<std::string> layout = valueLayoutOf(rt, ctx, cls);
    if (std::find(layout.begin(), layout.end(), field) == layout.end()) return {};
    return classNameOf(rt.bootstrap(), ctx, cls) + " is a value class: its field '" + field
           + "' is fixed at birth; nothing was written";
}

} // namespace protoST
