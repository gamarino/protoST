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

// Records `cls` as a value class with these own fields (addendum A1), and
// advances the instance-layout epoch so that templates and caches built from
// the old records are rebuilt. The caller has run checkValueDeclaration and
// declared the instance-variable names (`__instvar_names__`) first, so a
// refused declaration records nothing.
void declareValueClass(STRuntime&, proto::ProtoContext*, const proto::ProtoObject* cls,
                       const std::vector<std::string>& ownFields,
                       const std::vector<std::string>& ownDerived);

} // namespace protoST
