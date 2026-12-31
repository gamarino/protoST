#include "protoST/STRuntime.h"
#include "runtime/NativeError.h"
#include "runtime/DecimalDouble.h"
#include "runtime/ListIndex.h"
#include "runtime/ClassedErrorSignal.h"
#include "protoST/primitives.h"
#include "primitives/StringSupport.h"
#include "primitives/IndexArg.h"
#include "runtime/Bootstrap.h"
#include "runtime/TransientPin.h"
#include "runtime/ValueFormat.h"
#include "protoCore.h"

#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <string_view>
#include <cstdlib>
#include <cctype>
#include <algorithm>
#include <vector>

namespace protoST {

const proto::ProtoObject* makeString(proto::ProtoContext* ctx, std::string_view utf8) {
    // fromUTF8Buffer takes an explicit length, so a NUL does not end the text.
    std::uint8_t remainder[4];
    std::uint8_t remainderCount = 0;
    const proto::ProtoString* whole = proto::ProtoString::fromUTF8Buffer(
        ctx, reinterpret_cast<const std::uint8_t*>(utf8.data()), utf8.size(),
        nullptr, 0, remainder, &remainderCount);
    // A sequence cut off at the end is held back as a remainder. A String is
    // not a stream, so nothing will complete it: keep it the way
    // fromUTF8String does, degraded to its lead byte. A remainder holds no NUL
    // (a lead byte is never 0), so the zero-terminated call is exact here.
    if (remainderCount > 0) {
        const std::string tail(reinterpret_cast<const char*>(remainder), remainderCount);
        TransientPin pinWhole(ctx, whole->asObject(ctx));
        whole = whole->appendLast(ctx, ctx->fromUTF8String(tail.c_str())->asString(ctx));
    }
    return whole->asObject(ctx);
}

const proto::ProtoString* internName(proto::ProtoContext* ctx, std::string_view utf8) {
    // The fresh string is held only in a C++ local until intern returns.
    proto::ProtoContext::CriticalSection cs(ctx);
    return makeString(ctx, utf8)->asString(ctx)->intern(ctx);
}

namespace {

// protoCore exposes UTF-8 conversion via ProtoObject::asString(ctx)->toStdString(ctx).
// There is no direct ProtoObject::asUTF8String; the plan text was off, but the
// reachable API is equivalent and idiomatic across protoJS/protoPython.
// An object that is not a string cell (asString answers null) reads as the
// empty string here; that is the receiver-side reading of a contentless
// String child (`String newChild`). An argument is never read through this
// helper unless it was checked first (stringArg, stringContentEquals).
static inline std::string toUtf8(const proto::ProtoObject* o, proto::ProtoContext* ctx) {
    const proto::ProtoString* s = o && o != PROTO_NONE ? o->asString(ctx) : nullptr;
    return s ? s->toStdString(ctx) : std::string();
}

// --- UTF-8 codepoint helpers -------------------------------------------------
//
// protoST character literals are 1-character Strings (the F2 simplification in
// STRuntime::materialize), and the String protocol historically exposed no
// character access at all. The JSON module (T4-d) — and any text-processing
// stdlib module — needs to scan a String character by character. These helpers
// add the minimal, idiomatic Smalltalk String accessors (`at:`, `asArray`,
// `asInteger`) over proper UTF-8 codepoint boundaries.

// Decode the UTF-8 byte string into a vector of codepoints. Malformed bytes are
// passed through as their raw byte value, so the function never throws.
static std::vector<uint32_t> decodeCodepoints(const std::string& s) {
    std::vector<uint32_t> out;
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp;
        int extra;
        if (c < 0x80)        { cp = c;          extra = 0; }
        else if ((c >> 5) == 0x6)  { cp = c & 0x1F;  extra = 1; }
        else if ((c >> 4) == 0xE)  { cp = c & 0x0F;  extra = 2; }
        else if ((c >> 3) == 0x1E) { cp = c & 0x07;  extra = 3; }
        else                 { out.push_back(c); ++i; continue; }
        if (i + extra >= n) { out.push_back(c); ++i; continue; }
        bool ok = true;
        for (int k = 1; k <= extra; ++k) {
            unsigned char cc = static_cast<unsigned char>(s[i + k]);
            if ((cc >> 6) != 0x2) { ok = false; break; }
            cp = (cp << 6) | (cc & 0x3F);
        }
        if (!ok) { out.push_back(c); ++i; continue; }
        out.push_back(cp);
        i += extra + 1;
    }
    return out;
}

// Encode a single codepoint to a UTF-8 byte string.
static std::string encodeCodepoint(uint32_t cp) {
    std::string s;
    if (cp < 0x80) {
        s.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        s.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        s.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        s.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        s.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        s.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        s.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        s.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        s.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        s.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    return s;
}

// String>>at: — the n-th character (1-based) as a 1-character String.
// An out-of-bounds index throws std::runtime_error, translated to a catchable
// protoST Error like the collection `at:` primitives.
const proto::ProtoObject* prim_StrAt(STRuntime&, proto::ProtoContext* ctx,
                                      const proto::ProtoObject* r,
                                      const proto::ProtoObject* const* a, int argc) {
    if (argc != 1) throw NativeError("String>>at: expects 1 arg (index)");
    const proto::ProtoString* str = r->asString(ctx);
    const IndexArg index = indexArg(ctx, a[0], "String>>at:");
    const long long idx = index.value;
    const long long size = str ? static_cast<long long>(str->getSize(ctx)) : 0;
    if (idx < 1 || idx > size)
        throw ClassedErrorSignal("SubscriptOutOfBounds", "String>>at: index " + index.text(ctx)
                                 + " out of bounds (size " + std::to_string(size) + ")");
    // protoCore answers the element as a Character (an embedded unicode char),
    // without decoding the whole string.
    return str->getAt(ctx, listIndex(idx - 1));
}

// String>>asInteger / asNumber — parse the text as a number (Pharo), answering
// nil when it is not one. A long integer becomes a LargeInteger.
const proto::ProtoObject* parseNumber(proto::ProtoContext* ctx, const std::string& raw,
                                      bool integerOnly) {
    size_t b = 0, e = raw.size();
    while (b < e && std::isspace(static_cast<unsigned char>(raw[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(raw[e - 1]))) --e;
    const std::string t = raw.substr(b, e - b);
    if (t.empty()) return PROTO_NONE;
    size_t i = (t[0] == '-' || t[0] == '+') ? 1 : 0;
    size_t digits = 0;
    while (i < t.size() && std::isdigit(static_cast<unsigned char>(t[i]))) { ++i; ++digits; }
    if (digits == 0) return PROTO_NONE;
    if (i == t.size() || integerOnly) {
        const std::string intText = t.substr(0, i);
        try {
            return ctx->fromLong(std::stoll(intText));
        } catch (const std::out_of_range&) {
            return ctx->fromString(intText[0] == '+' ? intText.c_str() + 1 : intText.c_str(), 10);
        }
    }
    // The rest must be a Smalltalk fraction part and/or exponent: `.digits`,
    // `e[-]digits`. strtod alone would also accept hex ('0x10'), 'inf', 'nan'.
    size_t j = i;
    if (j < t.size() && t[j] == '.') {
        size_t fd = 0;
        for (++j; j < t.size() && std::isdigit(static_cast<unsigned char>(t[j])); ++j) ++fd;
        if (fd == 0) {
            // '3.' reads as 3 (the period ends the number, as in source).
            if (j == t.size()) return parseNumber(ctx, t.substr(0, i), true);
            return PROTO_NONE;
        }
    }
    if (j < t.size() && (t[j] == 'e' || t[j] == 'E')) {
        size_t ed = 0;
        ++j;
        if (j < t.size() && (t[j] == '-' || t[j] == '+')) ++j;
        for (; j < t.size() && std::isdigit(static_cast<unsigned char>(t[j])); ++j) ++ed;
        if (ed == 0) return PROTO_NONE;
    }
    if (j != t.size()) return PROTO_NONE;
    // Correctly rounded and locale-independent; 1e400 reads as infinity and
    // 1e-400 as 0.0, as Python's float().
    double d = 0.0;
    if (!parseDecimalDouble(t, d)) return PROTO_NONE;
    return ctx->fromDouble(d);
}

const proto::ProtoObject* prim_StrAsInteger(STRuntime&, proto::ProtoContext* ctx,
                                             const proto::ProtoObject* r,
                                             const proto::ProtoObject* const*, int) {
    return parseNumber(ctx, toUtf8(r, ctx), /*integerOnly=*/true);
}

const proto::ProtoObject* prim_StrAsNumber(STRuntime&, proto::ProtoContext* ctx,
                                            const proto::ProtoObject* r,
                                            const proto::ProtoObject* const*, int) {
    return parseNumber(ctx, toUtf8(r, ctx), /*integerOnly=*/false);
}

// Integer>>asCharacter — the Character with that code point.
const proto::ProtoObject* prim_NumAsCharacter(STRuntime&, proto::ProtoContext* ctx,
                                               const proto::ProtoObject* r,
                                               const proto::ProtoObject* const*, int) {
    if (!r->isInteger(ctx)) throw NativeError("asCharacter expects an Integer");
    long long cp = r->asLong(ctx);
    if (cp < 0 || cp > 0x10FFFF)
        throw NativeError("asCharacter: " + std::to_string(cp) + " is not a Unicode code point");
    return ctx->fromUnicodeChar(static_cast<unsigned int>(cp));
}

const proto::ProtoObject* prim_StrConcat(STRuntime& rt, proto::ProtoContext* ctx,
                                          const proto::ProtoObject* r,
                                          const proto::ProtoObject* const* a, int) {
    // Rope-aware fast path: protoCore strings carry a rope spine, and
    // `ProtoString::appendLast` builds a new internal node in O(log N)
    // rather than materialising both operands to UTF-8 and rebuilding a
    // fresh leaf (the legacy path below makes `s := s , 'x'` over N
    // iterations cost O(N²)).
    //
    // The earlier attempt at this (commit 21149f0) had to revert because
    // protoCore's `StringInternalNode::subtreeHash` is structural: a rope
    // `'memb' , 'ers'` and a leaf `'members'` are byte-equal yet hash
    // differently, which broke `Dictionary>>at:` against rope-built keys.
    // That has now been addressed at the consumer side — see
    // `collection_prims.cpp::dictKeyHash`, which canonicalises String keys
    // through `ProtoString::createSymbol` before hashing. Two strings with
    // identical content (regardless of rope vs leaf shape) collapse to the
    // same canonical symbol pointer and therefore to the same Dictionary
    // slot. This primitive can finally take the cheap path.
    const proto::ProtoString* lhs = r->asString(ctx);
    const proto::ProtoString* rhs = a[0]->asString(ctx);
    if (lhs && rhs) {
        const proto::ProtoString* concatenated = lhs->appendLast(ctx, rhs);
        if (concatenated) return concatenated->asObject(ctx);
    }
    // A Character argument is appended ('x' , Character cr). Any other
    // non-string argument is an error; it used to be dropped silently
    // ('x' , 3 answered 'x').
    if (!rhs && isCharacterValue(ctx, a[0])) {
        const std::string out = toUtf8(r, ctx)
            + encodeCodepoint(static_cast<uint32_t>(a[0]->asLong(ctx)));
        return makeString(ctx, out);
    }
    if (!rhs)
        throw NativeError("Cannot append a non-string to a String "
                                 "(use printString or displayString to convert it)");
    std::string out = toUtf8(r, ctx) + toUtf8(a[0], ctx);
    return makeString(ctx, out);
}

const proto::ProtoObject* prim_StrSize(STRuntime&, proto::ProtoContext* ctx,
                                        const proto::ProtoObject* r,
                                        const proto::ProtoObject* const*, int) {
    // Character count (code points), consistent with `at:` which is code-point
    // indexed. protoCore keeps the count in the rope (ProtoString::getSize),
    // so this does not read the text: a loop that sends size per character
    // (ReadStream>>atEnd, trimLeft) stays linear.
    const proto::ProtoString* str = r->asString(ctx);
    return ctx->fromLong(str ? static_cast<long long>(str->getSize(ctx)) : 0LL);
}

// String content equality. Only a String or a Symbol (both are protoCore
// string cells, which asString answers) can be equal to a String; any other
// argument is unequal and is never converted. Converting it was S55: the
// conversion of a non-string yields the empty string, so '' = 7 answered
// true while 7 = '' answered false.
// A receiver that inherits these primitives without being a string cell
// (`String newChild`) has no content: it is equal to itself only, as
// Object's default `=` is, so `String newChild = ''` agrees with
// `'' = String newChild`.
bool stringContentEquals(proto::ProtoContext* ctx, const proto::ProtoObject* r,
                         const proto::ProtoObject* arg) {
    const proto::ProtoString* lhs = r && r != PROTO_NONE ? r->asString(ctx) : nullptr;
    if (!lhs) return r == arg;
    const proto::ProtoString* rhs = arg && arg != PROTO_NONE ? arg->asString(ctx) : nullptr;
    if (!rhs) return false;
    return lhs->toStdString(ctx) == rhs->toStdString(ctx);
}

const proto::ProtoObject* prim_StrEq(STRuntime&, proto::ProtoContext* ctx,
                                      const proto::ProtoObject* r,
                                      const proto::ProtoObject* const* a, int) {
    return stringContentEquals(ctx, r, a[0]) ? PROTO_TRUE : PROTO_FALSE;
}

// D18: `~=` on String — value-inequality. Object's default `~=` is
// identity-negation, which would wrongly report two distinct equal-valued
// String objects as unequal; String overrides it to compare contents. It is
// the exact negation of `=`, so a non-string argument is always unequal.
const proto::ProtoObject* prim_StrNe(STRuntime&, proto::ProtoContext* ctx,
                                      const proto::ProtoObject* r,
                                      const proto::ProtoObject* const* a, int) {
    return stringContentEquals(ctx, r, a[0]) ? PROTO_FALSE : PROTO_TRUE;
}

const proto::ProtoObject* prim_PrintNl(STRuntime& rt, proto::ProtoContext* ctx,
                                        const proto::ProtoObject* r,
                                        const proto::ProtoObject* const*, int) {
    // `formatValue` renders strings, the whole numeric tower (SmallInteger /
    // LargeInteger / Float) and the default object form. protoCore's
    // `asString` answers nil for a number, so a bare `asString` here would
    // fault on `2 printNl` / `25 factorial printNl`.
    std::string s = formatValue(rt, ctx, r);
    std::fwrite(s.data(), 1, s.size(), stdout);
    std::fputc('\n', stdout);
    return r;
}


// --- Character ------------------------------------------------------------
// A Character is protoCore's embedded unicode-char value; asLong answers its
// code point.
const proto::ProtoObject* prim_CharValue(STRuntime&, proto::ProtoContext* ctx,
                                         const proto::ProtoObject* r,
                                         const proto::ProtoObject* const*, int) {
    return ctx->fromLong(r->asLong(ctx));
}

const proto::ProtoObject* prim_CharAsString(STRuntime&, proto::ProtoContext* ctx,
                                            const proto::ProtoObject* r,
                                            const proto::ProtoObject* const*, int) {
    return makeString(ctx, encodeCodepoint(static_cast<uint32_t>(r->asLong(ctx))));
}

// --- String operations over UTF-8 code points ---------------------------------
std::string encodeAll(const std::vector<uint32_t>& cps, size_t from, size_t to) {
    std::string out;
    for (size_t i = from; i < to && i < cps.size(); ++i) out += encodeCodepoint(cps[i]);
    return out;
}

const proto::ProtoObject* prim_StrCopyFromTo(STRuntime&, proto::ProtoContext* ctx,
                                             const proto::ProtoObject* r,
                                             const proto::ProtoObject* const* a, int argc) {
    if (argc != 2) throw NativeError("copyFrom:to: expects 2 args");
    const proto::ProtoString* str = r->asString(ctx);
    const long long size = str ? static_cast<long long>(str->getSize(ctx)) : 0;
    const IndexArg fromArg = indexArg(ctx, a[0], "String>>copyFrom:to:");
    const IndexArg toArg = indexArg(ctx, a[1], "String>>copyFrom:to:");
    const long long from = fromArg.value, to = toArg.value;
    if (to < from) return ctx->fromUTF8String("");
    if (from < 1 || to > size)
        throw ClassedErrorSignal("SubscriptOutOfBounds", "copyFrom:to: range " + fromArg.text(ctx) + " to "
                                 + toArg.text(ctx) + " out of bounds (size "
                                 + std::to_string(size) + ")");
    // A slice of the rope (ProtoString::getSlice): it shares the receiver's
    // leaves and costs O(log n), where decoding the whole receiver made every
    // copy O(n) and a copy per line, piece or position quadratic. A slice is
    // a rope, which Dictionary keys handle (collection_prims.cpp dictKeyHash
    // hashes a String by its content).
    return str->getSlice(ctx, static_cast<int>(from - 1), static_cast<int>(to))->asObject(ctx);
}

uint32_t caseMap(uint32_t cp, bool upper) {
    if (cp < 0x80) return upper ? static_cast<uint32_t>(std::toupper(static_cast<int>(cp)))
                                : static_cast<uint32_t>(std::tolower(static_cast<int>(cp)));
    // Latin-1 letters (a-grave .. thorn), except the multiplication/division signs.
    if (upper && cp >= 0xE0 && cp <= 0xFE && cp != 0xF7) return cp - 0x20;
    if (!upper && cp >= 0xC0 && cp <= 0xDE && cp != 0xD7) return cp + 0x20;
    return cp;
}

const proto::ProtoObject* mapCase(proto::ProtoContext* ctx, const proto::ProtoObject* r, bool upper) {
    std::vector<uint32_t> cps = decodeCodepoints(toUtf8(r, ctx));
    for (auto& cp : cps) cp = caseMap(cp, upper);
    return makeString(ctx, encodeAll(cps, 0, cps.size()));
}

const proto::ProtoObject* prim_StrAsUppercase(STRuntime&, proto::ProtoContext* ctx,
                                              const proto::ProtoObject* r,
                                              const proto::ProtoObject* const*, int) {
    return mapCase(ctx, r, true);
}

const proto::ProtoObject* prim_StrAsLowercase(STRuntime&, proto::ProtoContext* ctx,
                                              const proto::ProtoObject* r,
                                              const proto::ProtoObject* const*, int) {
    return mapCase(ctx, r, false);
}

const proto::ProtoObject* prim_CharAsUppercase(STRuntime&, proto::ProtoContext* ctx,
                                               const proto::ProtoObject* r,
                                               const proto::ProtoObject* const*, int) {
    return ctx->fromUnicodeChar(caseMap(static_cast<uint32_t>(r->asLong(ctx)), true));
}

const proto::ProtoObject* prim_CharAsLowercase(STRuntime&, proto::ProtoContext* ctx,
                                               const proto::ProtoObject* r,
                                               const proto::ProtoObject* const*, int) {
    return ctx->fromUnicodeChar(caseMap(static_cast<uint32_t>(r->asLong(ctx)), false));
}

const proto::ProtoObject* prim_StrReversed(STRuntime&, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* r,
                                           const proto::ProtoObject* const*, int) {
    std::vector<uint32_t> cps = decodeCodepoints(toUtf8(r, ctx));
    std::reverse(cps.begin(), cps.end());
    return makeString(ctx, encodeAll(cps, 0, cps.size()));
}

std::string stringArg(proto::ProtoContext* ctx, const proto::ProtoObject* o, const char* who) {
    const proto::ProtoString* s = o ? o->asString(ctx) : nullptr;
    if (!s) throw NativeError(std::string(who) + " expects a String argument");
    return s->toStdString(ctx);
}

const proto::ProtoObject* prim_StrIncludesSubstring(STRuntime&, proto::ProtoContext* ctx,
                                                    const proto::ProtoObject* r,
                                                    const proto::ProtoObject* const* a, int) {
    return toUtf8(r, ctx).find(stringArg(ctx, a[0], "includesSubstring:")) != std::string::npos
        ? PROTO_TRUE : PROTO_FALSE;
}

const proto::ProtoObject* prim_StrCopyReplaceAll(STRuntime&, proto::ProtoContext* ctx,
                                                 const proto::ProtoObject* r,
                                                 const proto::ProtoObject* const* a, int argc) {
    if (argc != 2) throw NativeError("copyReplaceAll:with: expects 2 args");
    std::string s = toUtf8(r, ctx);
    const std::string from = stringArg(ctx, a[0], "copyReplaceAll:with:");
    const std::string to = stringArg(ctx, a[1], "copyReplaceAll:with:");
    if (from.empty()) return makeString(ctx, s);
    std::string out;
    size_t pos = 0, hit;
    while ((hit = s.find(from, pos)) != std::string::npos) {
        out.append(s, pos, hit - pos);
        out += to;
        pos = hit + from.size();
    }
    out.append(s, pos, std::string::npos);
    return makeString(ctx, out);
}

const proto::ProtoObject* prim_StrTrimBoth(STRuntime&, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* r,
                                           const proto::ProtoObject* const*, int) {
    const std::string s = toUtf8(r, ctx);
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return makeString(ctx, std::string_view(s).substr(b, e - b));
}

// substrings / substrings: separators — an Array of the pieces between
// separator characters (whitespace by default), empty pieces dropped.
const proto::ProtoObject* splitToArray(STRuntime& rt, proto::ProtoContext* ctx,
                                       const std::string& s, const std::vector<uint32_t>& seps) {
    const std::vector<uint32_t> cps = decodeCodepoints(s);
    auto isSep = [&](uint32_t c) {
        if (seps.empty()) return c < 0x80 && std::isspace(static_cast<int>(c));
        return std::find(seps.begin(), seps.end(), c) != seps.end();
    };
    const proto::ProtoList* parts = ctx->newList();
    TransientPin pinParts(ctx, reinterpret_cast<const proto::ProtoObject*>(parts));
    size_t start = 0;
    for (size_t i = 0; i <= cps.size(); ++i) {
        if (i == cps.size() || isSep(cps[i])) {
            if (i > start) {
                const proto::ProtoObject* piece = makeString(ctx, encodeAll(cps, start, i));
                TransientPin pinPiece(ctx, piece);
                parts = parts->appendLast(ctx, piece);
                pinParts.reset(reinterpret_cast<const proto::ProtoObject*>(parts));
            }
            start = i + 1;
        }
    }
    const proto::ProtoObject* arr = rt.bootstrap().arrayProto->newChild(ctx, /*isMutable=*/true);
    TransientPin pinArr(ctx, arr);
    arr->setAttribute(ctx, rt.bootstrap().sym.data, parts->asObject(ctx));
    return arr;
}

const proto::ProtoObject* prim_StrSubstrings(STRuntime& rt, proto::ProtoContext* ctx,
                                             const proto::ProtoObject* r,
                                             const proto::ProtoObject* const*, int) {
    return splitToArray(rt, ctx, toUtf8(r, ctx), {});
}

const proto::ProtoObject* prim_StrSubstringsSep(STRuntime& rt, proto::ProtoContext* ctx,
                                                const proto::ProtoObject* r,
                                                const proto::ProtoObject* const* a, int) {
    return splitToArray(rt, ctx, toUtf8(r, ctx),
                        decodeCodepoints(stringArg(ctx, a[0], "substrings:")));
}

// String>>findString: aString startingAt: start — the index (1-based, in
// code points) where aString next occurs at or after start, or 0; 0 for an
// empty aString. A start below 1 searches from 1.
//
// The receiver is read in slices (ProtoString::getSlice, O(log n) each) from
// the start on, never as a whole: 64 code points (or twice the pattern's
// length) first, then twice as many each time, each slice overlapping the
// previous one by the pattern's length minus one, so a match across a slice
// boundary is found. The slices read sum to O(distance + pattern length)
// (at most about 4 times that), so for ordinary text the cost is linear
// in the distance from start to the match (or to the end), plus the
// pattern's length, so occurrencesOfString: and splitOn: with a String,
// which call it from where the last match ended, are linear in the receiver.
// UTF-8 is self-synchronizing: a byte match of a well-formed pattern starts
// at a character boundary, and the bytes before it give its code-point
// index (those that are not continuation bytes).
const proto::ProtoObject* prim_StrFindStringStartingAt(STRuntime&, proto::ProtoContext* ctx,
                                                       const proto::ProtoObject* r,
                                                       const proto::ProtoObject* const* a, int argc) {
    if (argc != 2) throw NativeError("findString:startingAt: expects 2 args");
    const std::string pattern = stringArg(ctx, a[0], "findString:startingAt:");
    const IndexArg startArg = indexArg(ctx, a[1], "String>>findString:startingAt:");
    if (pattern.empty()) return ctx->fromLong(0);
    const proto::ProtoString* str = r->asString(ctx);
    if (!str) return ctx->fromLong(0);
    const long long n = static_cast<long long>(str->getSize(ctx));
    const long long m = static_cast<long long>(decodeCodepoints(pattern).size());
    // 0-based code point. indexArg saturates an Integer beyond a long long
    // to LLONG_MAX / LLONG_MIN, so the start is clamped to 0..n before any
    // sum: pos + m or pos + chunk on an unclamped start would overflow.
    long long pos = std::min(std::max(1LL, startArg.value) - 1, n);
    // Small first: the slices read sum to O(distance + pattern length), so a
    // match close by (dense matches, a separator per few characters) costs a
    // short slice, not a long one. Within a slice std::string::find is
    // O(slice x pattern) on adversarial text (a long run of near-matches);
    // on ordinary text it is linear.
    long long chunk = std::max(64LL, 2 * m);
    while (m <= n - pos) {  // 0 <= pos <= n: no overflow
        const long long end = pos + std::min(chunk, n - pos);
        const std::string text = str->getSlice(ctx, static_cast<int>(pos), static_cast<int>(end))
                                     ->toStdString(ctx);
        const size_t off = text.find(pattern);
        if (off != std::string::npos) {
            long long cps = 0;
            for (size_t i = 0; i < off; ++i)
                if ((static_cast<unsigned char>(text[i]) & 0xC0) != 0x80) ++cps;
            return ctx->fromLong(pos + cps + 1);
        }
        if (end == n) break;
        pos = end - (m - 1);
        if (chunk < (1LL << 24)) chunk *= 2;
    }
    return ctx->fromLong(0);
}

// Ordering by code points (Pharo compares case-sensitively too).
int compareStrings(proto::ProtoContext* ctx, const proto::ProtoObject* r,
                   const proto::ProtoObject* o) {
    const int c = toUtf8(r, ctx).compare(stringArg(ctx, o, "String comparison"));
    return (c > 0) - (c < 0);
}
const proto::ProtoObject* prim_StrLt(STRuntime&, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                     const proto::ProtoObject* const* a, int) {
    return compareStrings(ctx, r, a[0]) < 0 ? PROTO_TRUE : PROTO_FALSE;
}
const proto::ProtoObject* prim_StrLe(STRuntime&, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                     const proto::ProtoObject* const* a, int) {
    return compareStrings(ctx, r, a[0]) <= 0 ? PROTO_TRUE : PROTO_FALSE;
}
const proto::ProtoObject* prim_StrGt(STRuntime&, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                     const proto::ProtoObject* const* a, int) {
    return compareStrings(ctx, r, a[0]) > 0 ? PROTO_TRUE : PROTO_FALSE;
}
const proto::ProtoObject* prim_StrGe(STRuntime&, proto::ProtoContext* ctx, const proto::ProtoObject* r,
                                     const proto::ProtoObject* const* a, int) {
    return compareStrings(ctx, r, a[0]) >= 0 ? PROTO_TRUE : PROTO_FALSE;
}

const proto::ProtoObject* prim_StrAsSymbol(STRuntime&, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* r,
                                           const proto::ProtoObject* const*, int) {
    // intern works on the string's content, so a NUL does not end the name
    // (createSymbol would read a C string). A receiver that inherits this
    // primitive without being a string cell (`String newChild`) has no
    // content to intern, so it is refused rather than answered nil.
    const proto::ProtoString* s = r && r != PROTO_NONE ? r->asString(ctx) : nullptr;
    if (!s) throw NativeError("asSymbol expects a String or Symbol receiver");
    return reinterpret_cast<const proto::ProtoObject*>(s->intern(ctx));
}

const proto::ProtoObject* prim_SymAsString(STRuntime&, proto::ProtoContext* ctx,
                                           const proto::ProtoObject* r,
                                           const proto::ProtoObject* const*, int) {
    return makeString(ctx, toUtf8(r, ctx));
}

} // anon

void installStringPrimitives(STRuntime& rt) {
    auto& b   = rt.bootstrap();
    bindPrimitive(rt, b.stringProto, ",",       primitiveMethod<prim_StrConcat>);
    bindPrimitive(rt, b.stringProto, "size",    primitiveMethod<prim_StrSize>);
    bindPrimitive(rt, b.stringProto, "=",       primitiveMethod<prim_StrEq>);
    bindPrimitive(rt, b.stringProto, "~=",      primitiveMethod<prim_StrNe>);
    bindPrimitive(rt, b.stringProto, "printNl", primitiveMethod<prim_PrintNl>);
    // Character access — the n-th character as a 1-char String, and the
    // codepoint of the first character. The String protocol previously had no
    // character access at all; these are the minimal idiomatic accessors a
    // text-processing stdlib module (JSON, T4-d) needs.
    bindPrimitive(rt, b.stringProto, "at:",        primitiveMethod<prim_StrAt>);
    bindPrimitive(rt, b.stringProto, "asInteger",  primitiveMethod<prim_StrAsInteger>);
    // The inverse, bound on the shared number prototype: codepoint -> 1-char
    // String. Lets a module render an escape (`\n`, `\uXXXX`) from a number.
    bindPrimitive(rt, b.numberProto, "asCharacter", primitiveMethod<prim_NumAsCharacter>);
    bindPrimitive(rt, b.stringProto, "asNumber",   primitiveMethod<prim_StrAsNumber>);
    bindPrimitive(rt, b.stringProto, "copyFrom:to:", primitiveMethod<prim_StrCopyFromTo>);
    bindPrimitive(rt, b.stringProto, "findString:startingAt:", primitiveMethod<prim_StrFindStringStartingAt>);
    bindPrimitive(rt, b.stringProto, "asUppercase", primitiveMethod<prim_StrAsUppercase>);
    bindPrimitive(rt, b.stringProto, "asLowercase", primitiveMethod<prim_StrAsLowercase>);
    bindPrimitive(rt, b.stringProto, "reversed",   primitiveMethod<prim_StrReversed>);
    bindPrimitive(rt, b.stringProto, "includesSubstring:", primitiveMethod<prim_StrIncludesSubstring>);
    bindPrimitive(rt, b.stringProto, "copyReplaceAll:with:", primitiveMethod<prim_StrCopyReplaceAll>);
    bindPrimitive(rt, b.stringProto, "trimBoth",   primitiveMethod<prim_StrTrimBoth>);
    bindPrimitive(rt, b.stringProto, "substrings", primitiveMethod<prim_StrSubstrings>);
    bindPrimitive(rt, b.stringProto, "substrings:", primitiveMethod<prim_StrSubstringsSep>);
    bindPrimitive(rt, b.stringProto, "<",          primitiveMethod<prim_StrLt>);
    bindPrimitive(rt, b.stringProto, "<=",         primitiveMethod<prim_StrLe>);
    bindPrimitive(rt, b.stringProto, ">",          primitiveMethod<prim_StrGt>);
    bindPrimitive(rt, b.stringProto, ">=",         primitiveMethod<prim_StrGe>);
    bindPrimitive(rt, b.stringProto, "asSymbol",   primitiveMethod<prim_StrAsSymbol>);
    bindPrimitive(rt, b.symbolProto, "asString",   primitiveMethod<prim_SymAsString>);
    bindPrimitive(rt, b.stringProto, "__symbolAsString", primitiveMethod<prim_SymAsString>);
    bindPrimitive(rt, b.characterProto, "value",    primitiveMethod<prim_CharValue>);
    bindPrimitive(rt, b.characterProto, "asString", primitiveMethod<prim_CharAsString>);
    bindPrimitive(rt, b.characterProto, "asUppercase", primitiveMethod<prim_CharAsUppercase>);
    bindPrimitive(rt, b.characterProto, "asLowercase", primitiveMethod<prim_CharAsLowercase>);
    bindPrimitive(rt, b.objectProto, "printNl", primitiveMethod<prim_PrintNl>); // fallback
}

} // namespace protoST
