#pragma once

#include <vector>

namespace proto {
class ProtoContext;
class ProtoObject;
class ProtoString;
}

namespace protoST {

class STRuntime;

// A Fraction born immutable (0.20.2): an instance of `cls`, the kernel's
// Fraction or a program's subclass of it, holding `numerator` and
// `denominator` under `_iv_numerator` and `_iv_denominator`, made in one
// setAttributes on the class's immutable template. Nothing is reduced: the
// kernel's double dispatch needs the unreduced n/1. Both parts must be
// Integers and the denominator not zero, else an Error is signalled; with
// both parts PROTO_NONE the answer is the immutable empty form (what the
// kernel Fraction's basicNew answers). Backs the private class-side
// primitive __immutableNumerator:denominator: (fraction_prims.cpp).
const proto::ProtoObject* makeImmutableFraction(STRuntime& rt, proto::ProtoContext* ctx,
                                                const proto::ProtoObject* cls,
                                                const proto::ProtoObject* numerator,
                                                const proto::ProtoObject* denominator);

// `r __copyWithInstVarValues: anArray` (deepCopy) on an immutable Fraction
// `r`: another one made by makeImmutableFraction from r's parts, each
// replaced by the value given under its `_iv_` key in `keys` (interned
// symbols, parallel to `values`, which the caller holds).
const proto::ProtoObject* copyFractionWithFields(STRuntime& rt, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* r,
                                                 const std::vector<const proto::ProtoString*>& keys,
                                                 const std::vector<const proto::ProtoObject*>& values);

// Whether `cls` is the kernel's Fraction or a program's subclass of it.
bool isFractionClass(STRuntime& rt, proto::ProtoContext* ctx, const proto::ProtoObject* cls);

} // namespace protoST
