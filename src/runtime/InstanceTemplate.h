#pragma once

// Class instance templates.
//
// An instance of a protoST class is a mutable protoCore object whose parents
// are the class and the class's ancestors, and whose instance variables are
// own attributes named "_iv_<name>". Until protoST 0.13 `basicNew` made each
// instance with `cls->newChild`: a fresh parent link per instance, and an
// empty attribute shape that every first assignment of a variable extended,
// so no two instances of a class shared a ProtoShape and protoCore's
// per-thread shape cache could not serve one instance's lookups from
// another's.
//
// In protoCore's object-shape model (unreleased, after 3.6.0) an object's
// attributes are a shared ProtoShape (the names) plus value slots, and
// ProtoObject::newClone
// makes a sibling that shares the receiver's parent link and shape. So each
// class now keeps one immutable TEMPLATE: a child of the class whose shape
// names every instance variable the class declares or inherits (its
// `__instvar_names__` and those of every class on its chain), with every slot
// unset. `basicNew` answers `template->newClone(ctx, true)`, a mutable
// instance in one cell (two with its birth snapshot) that shares the
// template's parent link and shape. Assigning a declared variable then
// replaces a slot value; the shape is shared by every instance of the class.
//
// An unset slot is invisible: reads fall through to the parent chain exactly
// as for an absent attribute (nil, or a class variable of the same name), and
// hasOwnAttribute, instVarNamed:, reflection and printing see only the
// variables an instance has assigned, as before.
//
// The template is cached on the class under `__instance_template__`, with the
// layout epoch it was built in under `__instance_template_epoch__`. Any
// declaration of instance variables (declareInstVarNames) advances the epoch,
// so a re-declared class, and every subclass that inherits the change, builds
// a new template at its next basicNew. A template is also rebuilt when its
// parent is not the class it is read from: a class rebuilt by addBehavior:
// copies its predecessor's own attributes, template included. A stale
// template could never answer a wrong value, only cost speed: a variable it
// lacks is added to the instance's shape on first assignment, and a name it
// has in excess stays an invisible unset slot.

namespace proto {
    class ProtoContext;
    class ProtoObject;
}

namespace protoST {

class STRuntime;

// The template `basicNew` clones for instances of `cls`, building and caching
// it when the class has none or a stale one. nullptr when `cls` is not an
// object (then there is nothing to clone), and for the six kernel classes
// whose own instances are born immutable (S61), which never hold one.
//
// A value class (explicit-state spec §5.2, V5) has no such template: building
// one is refused with the V5 text, so none is ever published on a value class
// and every allocation of one takes the cold path, where the refusal is. This
// closes every route to a mutable instance of a value class (a class-side
// super send that skips the refusals on its metaclass, a kernel class-side
// allocator, the frame-free `new`) without a test on the warm path of an
// ordinary class.
const proto::ProtoObject* instanceTemplate(STRuntime& rt, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* cls);

// The template a value class's generated constructor writes its fields on
// (addendum A3): the same layout as instanceTemplate's, cached apart under
// `__value_template__`, so that a value class never holds a template that
// newInstance would clone. It has a second user, which is no value class:
// the kernel's NumericInterval, whose immutable births
// (__immutableIntervalFrom:to:by:, collection_prims.cpp) write start, stop
// and step on it (0.20.1). A refusal or any other value-class-only
// assumption added here would break every non-native range.
const proto::ProtoObject* valueTemplate(STRuntime& rt, proto::ProtoContext* ctx,
                                        const proto::ProtoObject* cls);

// A new mutable instance of `cls`: a clone of its template, or, when it has
// none, a plain mutable child. Refuses a value class (see instanceTemplate).
// For one of the six kernel classes whose own instances are born immutable
// it answers their immutable empty form instead (S61), as their own basicNew
// does; a program's subclass of one gets an ordinary mutable instance. A
// program's subclass of String or Symbol gets '' (S60).
const proto::ProtoObject* newInstance(STRuntime& rt, proto::ProtoContext* ctx,
                                      const proto::ProtoObject* cls);

// newInstance for an allocator that writes its own state on the instance
// before anyone sees it (a generated constant constructor, an Exception
// class's signal and signal:): the same template and the same value-class
// refusal, but no empty form, which could not hold that state. A class
// that owns the kernel mark (the kernel classes whose instances are born
// immutable or are string cells, and a copy of one) is refused (S64): such
// a class composed with Exception (`Association addBehavior: Error`) would
// otherwise get a writable instance. A class that inherits from one, String
// included (a program's subclass, a mixin), owns no mark and gets a plain
// mutable child, as before S60 (STATUS D81).
const proto::ProtoObject* newInstanceToFill(STRuntime& rt, proto::ProtoContext* ctx,
                                            const proto::ProtoObject* cls);

// Invalidates every template: called when any class declares instance
// variables.
void noteInstanceLayoutChanged();

// The current instance-layout epoch: a cache derived from class declarations
// (templates, the constant lists of ConstantConstructor.h) records the epoch it
// was built in and is rebuilt once it differs.
long long instanceLayoutEpoch();

} // namespace protoST
