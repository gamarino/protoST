#pragma once
// Value classes (explicit-state spec §5; addendum §3, A1, A2, A9-A11): the
// records a value-class declaration leaves on the class object, the field
// layout read from them, the names of the generated selectors, and the
// declaration-time checks.
//
// The records (addendum A1, plan decision D-a), own attributes of the class:
//   __value_class__        true
//   __value_fields__       a String of the class's OWN non-derived fields, in
//                          instanceVariableNames: order
//   __value_derived__      a String of its own derived fields (derivedNames:)
//   __value_constructor__  the Symbol of its generated constructor
//   __prebirth_initializer__  its pre-birth `initialize` (a method object
//                          compiled in pre-birth mode), when it defines one
//                          (addendum A6; installPrebirthInitializer)
// `__instvar_names__` holds every own field, non-derived then derived, as for
// any class, so instVarNames, allInstVarNames and the instance template work
// unchanged. A value class's superclass is a value class or a class without
// instance variables, and its mixins have none (V1, V2), so its fields are
// those of its chain of value superclasses, root first (A2).
//
// One runtime path writes the records: declareValueClass, called by the
// compiler-emitted `__declareValueClass:fields:derived:` (the textual form)
// and by the valueSubclass: message forms (object_prims.cpp).

#include <string>
#include <vector>

namespace proto {
class ProtoContext;
class ProtoObject;
class ProtoString;
} // namespace proto

namespace protoST {

class STRuntime;

// Whether `cls` is a value class: `__value_class__` is set on it or on its
// chain (a value class's subclasses are value classes).
bool isValueClass(STRuntime&, proto::ProtoContext*, const proto::ProtoObject* cls);

// Non-derived fields of cls and its value ancestors, root first (the
// constructor's keywords).
std::vector<std::string> valueFieldsOf(STRuntime&, proto::ProtoContext*, const proto::ProtoObject* cls);

// All fields (non-derived then derived per class, root first): the layout of
// addendum A2.
std::vector<std::string> valueLayoutOf(STRuntime&, proto::ProtoContext*, const proto::ProtoObject* cls);

// The generated constructor's selector over `fields`: "x:y:", or "new" when
// there are none (spec §5.2).
std::string valueConstructorSelector(const std::vector<std::string>& fields);

// The selector of the one-field update of `field`: "withX:", "withLowBound:",
// "with_oid:" (a leading underscore is kept, spec §5.2).
std::string withSelectorFor(const std::string& field);

// The declaration-time checks of a value class, made before anything is
// recorded: V18 (a superclass with a native representation, addendum A9), V1
// (a superclass with instance variables), V2 (a mixin with instance
// variables) and V7 (a field whose generated selector collides or hides an
// Object selector). `cls` is the class being declared, already built with its
// parents, `superCls` the superclass it was declared with (the receiver of
// valueSubclass:; protoCore's flattened chain does not tell it apart from a
// mixin that inherits from it), and `ownFields` and `ownDerived` are the
// fields this declaration gives it. Throws a ClassedErrorSignal (Error) with
// the pinned text.
void checkValueDeclaration(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                           const proto::ProtoObject* superCls,
                           const std::vector<std::string>& ownFields,
                           const std::vector<std::string>& ownDerived);

// V2 for a mixin `addBehavior:` adds to the value class `cls`.
void checkValueClassMixin(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                          const proto::ProtoObject* mixin);

// Records `cls` as a value class with these own fields (addendum A1),
// installs its generated protocol (installValueProtocol), and advances the
// instance-layout epoch so that templates and caches built from the old
// records are rebuilt. The caller has run checkValueDeclaration and declared
// the instance-variable names (`__instvar_names__`) first, so a refused
// declaration records nothing.
void declareValueClass(STRuntime&, proto::ProtoContext*, const proto::ProtoObject* cls,
                       const std::vector<std::string>& ownFields,
                       const std::vector<std::string>& ownDerived);

// The generated protocol of the value class `cls` (spec §5.2, addendum A4,
// A5, A8; plan decisions D-c, D-d), installed from its records:
//
// - on its metaclass, the generated constructor: the shared primitive
//   prim_Value_construct bound under the constructor selector (`x:y:`, or
//   `new` for a class without non-derived fields);
// - on its metaclass, the V5 refusals: `new` (unless it is the constructor),
//   `new:`, `basicNew`, `basicNew:` and `newChild`, each a shared primitive
//   that signals `Pt is a value class: make one with x:y:`. A user class-side
//   method under one of these selectors is kept: only a generated method is
//   ever replaced or removed;
// - on its hidden protocol parent (D-c), one reader per own field, derived
//   included: hand-built `PUSH_OWN_INSTVAR f; RETURN_TOP`;
// - on the class, one withX: per own non-derived field (hand-built `PUSH_SELF;
//   PUSH_CONST #x; PUSH_LOCAL 1; SEND_KEYWORD #__withField:value:;
//   RETURN_TOP`), and on a root value class the shared primitives `withAll:`
//   and `__withField:value:` (spec §5.4). V8 keeps user methods off them;
// - on the hidden parent of a root value class, the shared primitives `=`,
//   `hash`, `copy`, `shallowCopy` and `deepCopy` (addendum A5, spec §5.8),
//   which a value subclass inherits, so an override on a class applies to its
//   value subclasses too.
//
// The hidden parent is an unnamed mutable child of the class's superclass,
// recorded on the class under `__value_protocol__` and owning
// `__value_protocol_of__` (the class), placed first in the class's parents.
// So a user method on the class overrides a reader whatever the order of
// definition and declaration, a REPL redeclaration never overwrites a user
// method, and `superclass` (which walks first parents to the first named
// class) still answers the declared superclass. Idempotent: a redeclaration
// with the same fields changes nothing; one with other fields replaces the
// generated methods; a class rebuilt by addBehavior: (which copies the
// records and keeps the hidden parent in its chain) adopts it.
// declareValueClass calls it, and so does addBehavior: after a rebuild
// (spec §5.7).
void installValueProtocol(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls);

// V8 before a declaration changes anything: the constructor the value class
// `cls` would answer with `fields` (every non-derived field, root first) must
// not take a selector its metaclass holds for a user method. Throws a
// ClassedErrorSignal (Error) with V8's text when it would.
void checkValueConstructorFree(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                               const std::vector<std::string>& fields);

// V8 for the generated updates (spec §5.2): whether `selector` is `withAll:`
// or the withX: of a non-derived field, own or inherited, of the value class
// `cls`. False for any other class. __installMethod:as: refuses a user
// method under such a selector.
bool isValueUpdateSelector(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                           const std::string& selector);

// V8 before a declaration changes anything: none of the withX: selectors the
// non-derived fields `fields` generate (inherited ones included: a field a
// redeclared superclass added) is held on `cls` by a user's method (a method
// defined before a redeclaration added the field). Throws a
// ClassedErrorSignal (Error) with V8's text when one is.
void checkValueUpdatesFree(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                           const std::vector<std::string>& fields);

// The selector of the generated constructor `cls` records itself (its own
// `__value_constructor__`), or "" when `cls` is not a value class.
std::string ownValueConstructorOf(STRuntime& rt, proto::ProtoContext* ctx,
                                  const proto::ProtoObject* cls);

// The construction path of every value (plan decision D-d), from the
// receiver class's records, cached per class and instance-layout epoch:
//   1. V6: `argc` is the number of non-derived fields of `cls`; otherwise an
//      ancestor's constructor was sent to it, and the Error names both
//      selectors (`Pt3 is made with x:y:z:, not x:y:`). A constructor left
//      stale by the redeclaration of a value superclass signals an Error
//      naming the class to redeclare (addendum A11);
//   2. the pending fields, in layout order (addendum A2): per class, root
//      first, its received values, then nil for each of its derived fields;
//   3. the pre-birth initializers (spec §5.3, addendum A6): for each class of
//      the chain that defines one, root first, its initializer runs in a
//      nested engine on the prefix of the pending fields its class has, and
//      the immutable list it answers (RETURN_FIELDS) replaces that prefix.
//      An exception, or a non-local return to an outer home, propagates and
//      nothing is born;
//   4. birth: one setAttributes on the class's immutable instance template
//      with the non-nil fields (a distinct immutable sibling of the template
//      when there are none, A3);
//   5. the answer.
// No mutable object is created. Throws a ClassedErrorSignal (Error) for V6,
// the stale constructor and an initializer compiled for other fields.
const proto::ProtoObject* constructValue(STRuntime& rt, proto::ProtoContext* ctx,
                                         const proto::ProtoObject* cls,
                                         const proto::ProtoObject* const* args, int argc);

// The first parent of a value class past its own hidden protocol parent: the
// object it was declared on (its superclass at declaration). For any other
// object, its first parent.
const proto::ProtoObject* firstParentPastValueProtocol(proto::ProtoContext* ctx,
                                                       const proto::ProtoObject* cls);

// The behavior lookupSelector:, asked of `from`, answers for a method found on
// `holder` (it never answers a hidden parent). For the hidden protocol parent
// of a value class: the class of `from`'s chain, `from` itself first, that
// records `holder` as its own protocol parent (`__value_protocol__`). So the
// class object asked answers itself, also when it is a class an addBehavior:
// rebuild superseded (its old instances keep it) or a copy of a class, though
// the hidden parent names only the latest class it was installed for; a
// value subclass answers the value superclass that declared the reader. When
// no class of the chain records it, the class the hidden parent names. Any
// other `holder` is answered as it is.
const proto::ProtoObject* valueProtocolHolder(proto::ProtoContext* ctx,
                                              const proto::ProtoObject* holder,
                                              const proto::ProtoObject* from);

// V13 (spec §5.6, §12): the text of a refused run-time write of `field` to the
// value `r` -- `Pt is a value class: its field 'x' is fixed at birth; nothing
// was written` -- when `r` is a value (its class, its first parent, is a value
// class) and `field` is one of its fields, derived included. "" otherwise,
// and the caller keeps its immutable-receiver text. Called only after a write
// was refused (a cold path): no write path pays for it.
std::string valueWriteRefusalText(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                  const std::string& field);

// The value-class mark `__value_class__` a class owns has four states:
// absent (an ordinary class), true (a value class), false (a pending
// class: the class a compiler-emitted __valueSubclassNamed: or
// __valueSubclass:uses: built, which __declareValueClass:fields:derived:
// declares in place; 0.20.1, S58) and the symbol `__kernel_value_class__`
// (a kernel class whose own instances are born immutable: Association,
// Interval, NumericInterval, ValueSequence, ValueMap, ValueSet; 0.20.1, S59;
// and String and Symbol, whose instances are string cells, since S60: the
// generic shallowCopy answers a string cell before it reads the mark).
// Every reader of the first three compares with true or false, so a kernel
// class is no value class: it has no generated protocol, `isValueClass`
// answers false, and its allocators are its own.
//
// V5 below dispatch: throws a ClassedErrorSignal (Error) with the V5 text
// when `cls` is a value class (it owns `__value_class__`), or with the
// pending text when `cls` is pending (an instance made before the
// declaration would survive it as a mutable instance of the value class),
// so a send that
// skips the refusals bound on the metaclass (a class-side super send) makes
// no instance either. One own-attribute read otherwise. Made on the cold
// path of the instance template (InstanceTemplate.h), which a value class
// always takes, through mayBuildInstanceTemplate below, and by the newChild
// primitive once its own mark read
// (ownsValueClassMark) found the mark, since newChild has no cache to hang
// the refusal on; the generic basicNew of an ordinary class never calls it
// (0.20.1, maintainer decision 1b).
void refuseValueInstantiation(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls);

// The cold path of the instance template (InstanceTemplate.h): makes
// refuseValueInstantiation's refusals, from the same one mark read, and
// answers whether an instance template may be built for `cls`. False for a
// kernel class whose own instances are born immutable (the kernel mark,
// S61) and for a program's subclass of String or Symbol (a chain read, S60):
// such a class never holds an instance template, so every generic
// allocation of it (a class-side super send to basicNew included) reaches
// newInstance's no-template path, which answers its immutable empty form
// (kernelImmutableEmptyForm, CollectionSupport.h). True otherwise.
bool mayBuildInstanceTemplate(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls);

// S64: throws a ClassedErrorSignal (Error), `Association makes only
// immutable instances: signal and a constant constructor, which fill a new
// instance, make none`, when `cls` owns the kernel mark. Called by
// newInstanceToFill (InstanceTemplate.h) when the class has no template.
void refuseKernelValueFill(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls);

// Whether the object `cls` owns the value-class mark (`__value_class__`):
// one own-attribute read, no check that `cls` is an object. The caller has
// one in hand (the first parent of an object, say).
bool ownsValueClassMark(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls);

// Marks `cls` as a kernel class whose own instances are born immutable (the
// fourth state above). Called at kernel load only.
void markKernelValueClass(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls);

// Whether the object `cls` owns the value-class mark true or the kernel
// value-class mark: the class of an instance that may be immutable, whose
// copy the generic shallowCopy asks the instance's cell about (S56, S59).
// The same one own-attribute read as ownsValueClassMark.
bool ownsValueOrKernelValueMark(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls);

// `r __copyWithInstVarValues: anArray` on a value `r` (spec §5.8, S56): a new
// value of `r`'s class built through its constructor from `r`'s fields, each
// replaced by the value given under its `_iv_` key in `keys` (interned
// symbols, parallel to `values`); a derived field is recomputed by the
// initializers, which run. This is what Object>>deepCopy answers for a
// value, as the generated deepCopy does. The values are held by the caller.
const proto::ProtoObject* copyValueWithFields(STRuntime& rt, proto::ProtoContext* ctx,
                                              const proto::ProtoObject* r,
                                              const std::vector<const proto::ProtoString*>& keys,
                                              const std::vector<const proto::ProtoObject*>& values);

// Whether the object `cls` is a value class or a pending one: the same one
// own-attribute read, no check that `cls` is an object (newChild's test).
bool ownsValueOrPendingMark(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls);

// Whether `cls` is a pending value class (see above), and the mark that
// makes it one.
bool isPendingValueClass(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls);
void markPendingValueClass(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls);

// V3 and V2 before the declaration (S58): a pending class is no superclass or
// mixin of a class of either kind, which would otherwise be a mutable class
// under a value class once it is declared. Throws a ClassedErrorSignal
// (Error).
void refusePendingValueParent(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* parent);

// Whether installing `methodObj` under `selector` on the class `cls` (its
// instance side) installs a pre-birth initialize (spec §5.3, addendum A6, A7):
// true when `cls` is a value class, `selector` is `initialize` and the method
// was compiled in pre-birth mode for exactly the fields `cls` has. False for
// every other method. Throws a ClassedErrorSignal (Error), before anything is
// installed: V9 for an `initialize` of a value class that was not compiled in
// pre-birth mode (the compiler did not know the class as a value class) or
// was compiled for other fields (it saw only part of the chain), with the
// method's ` (line N)`; and an Error for a pre-birth method installed under
// another selector, on a class that is not a value class, or on a value class
// other than the one it was compiled for.
bool isPrebirthInitializerInstall(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                                  const std::string& selector, const proto::ProtoObject* methodObj);

// Installs the pre-birth initialize `methodObj` of the value class `cls`
// (addendum A6): stored off-selector as `__prebirth_initializer__`, with the
// selector `initialize` bound on the class to a stub that signals V11, so the
// class lists it (`includesSelector: #initialize`) and no send runs the
// pre-birth code on a born value. Advances the instance-layout epoch, so the
// construction caches rebuild their initializer chains.
void installPrebirthInitializer(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                                const proto::ProtoObject* methodObj);

// Whether `field` is a derived field of the value class `cls` or of one of
// its value superclasses.
bool isDerivedValueField(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls,
                         const std::string& field);

// The V5 text for `cls`: `Pt is a value class: make one with x:y:`.
std::string valueInstantiationRefusalText(STRuntime& rt, proto::ProtoContext* ctx,
                                          const proto::ProtoObject* cls);

} // namespace protoST
