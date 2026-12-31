#include <catch2/catch_all.hpp>
#include "frontend/Lexer.h"

using protoST::Lexer;
using protoST::TokenKind;

TEST_CASE("lexer skips whitespace and lexes identifiers", "[lexer]") {
    Lexer L("  counter  value42");
    auto t1 = L.next();
    REQUIRE(t1.kind == TokenKind::Identifier);
    REQUIRE(t1.text == "counter");
    REQUIRE(t1.line == 1);
    REQUIRE(t1.column == 3);

    auto t2 = L.next();
    REQUIRE(t2.kind == TokenKind::Identifier);
    REQUIRE(t2.text == "value42");

    REQUIRE(L.next().kind == TokenKind::EndOfFile);
}

TEST_CASE("lexer lexes positive integers", "[lexer]") {
    Lexer L("42 0 1000");
    auto t = L.next();
    REQUIRE(t.kind == TokenKind::Integer);
    REQUIRE(t.intValue == 42);
    REQUIRE(L.next().intValue == 0);
    REQUIRE(L.next().intValue == 1000);
}

TEST_CASE("lexer tracks line numbers across newlines", "[lexer]") {
    Lexer L("a\n b\n  c");
    REQUIRE(L.next().line == 1);
    auto t2 = L.next(); REQUIRE(t2.line == 2); REQUIRE(t2.column == 2);
    auto t3 = L.next(); REQUIRE(t3.line == 3); REQUIRE(t3.column == 3);
}

TEST_CASE("lexer recognizes single-char punctuation", "[lexer]") {
    Lexer L("( ) [ ] { } . ; ^ |");
    REQUIRE(L.next().kind == TokenKind::LParen);
    REQUIRE(L.next().kind == TokenKind::RParen);
    REQUIRE(L.next().kind == TokenKind::LBracket);
    REQUIRE(L.next().kind == TokenKind::RBracket);
    REQUIRE(L.next().kind == TokenKind::LBrace);
    REQUIRE(L.next().kind == TokenKind::RBrace);
    REQUIRE(L.next().kind == TokenKind::Period);
    REQUIRE(L.next().kind == TokenKind::Semicolon);
    REQUIRE(L.next().kind == TokenKind::Caret);
    REQUIRE(L.next().kind == TokenKind::Pipe);
}

TEST_CASE("lexer recognizes binary operators and := and >>", "[lexer]") {
    Lexer L("+ - * / = == ~= <= >= < > & , -> := >>");
    auto checkBin = [&](const char* expected) {
        auto t = L.next();
        REQUIRE(t.kind == TokenKind::BinaryOp);
        REQUIRE(t.text == expected);
    };
    checkBin("+"); checkBin("-"); checkBin("*"); checkBin("/");
    checkBin("="); checkBin("=="); checkBin("~="); checkBin("<=");
    checkBin(">="); checkBin("<"); checkBin(">"); checkBin("&");
    checkBin(","); checkBin("->");
    REQUIRE(L.next().kind == TokenKind::Assign);
    REQUIRE(L.next().kind == TokenKind::GtGt);
}

TEST_CASE("lexer recognizes keyword selectors", "[lexer]") {
    Lexer L("at: put: foo bar:baz");
    auto t1 = L.next();
    REQUIRE(t1.kind == TokenKind::Keyword);
    REQUIRE(t1.text == "at:");

    auto t2 = L.next();
    REQUIRE(t2.kind == TokenKind::Keyword);
    REQUIRE(t2.text == "put:");

    auto t3 = L.next();
    REQUIRE(t3.kind == TokenKind::Identifier);
    REQUIRE(t3.text == "foo");

    auto t4 = L.next();
    REQUIRE(t4.kind == TokenKind::Keyword);
    REQUIRE(t4.text == "bar:");

    auto t5 = L.next();
    REQUIRE(t5.kind == TokenKind::Identifier);
    REQUIRE(t5.text == "baz");
}

TEST_CASE("lexer reads single-quoted strings with '' escapes", "[lexer]") {
    Lexer L("'hola' 'it''s ok' ''");
    auto t1 = L.next();
    REQUIRE(t1.kind == TokenKind::String);
    REQUIRE(t1.text == "hola");
    auto t2 = L.next();
    REQUIRE(t2.kind == TokenKind::String);
    REQUIRE(t2.text == "it's ok");
    auto t3 = L.next();
    REQUIRE(t3.kind == TokenKind::String);
    REQUIRE(t3.text == "");
}

TEST_CASE("lexer reads char literals $x", "[lexer]") {
    Lexer L("$a $$ $ ");
    auto t1 = L.next();
    REQUIRE(t1.kind == TokenKind::Char);
    REQUIRE(t1.text == "a");
    auto t2 = L.next();
    REQUIRE(t2.kind == TokenKind::Char);
    REQUIRE(t2.text == "$");
    auto t3 = L.next();
    REQUIRE(t3.kind == TokenKind::Char);
    REQUIRE(t3.text == " ");
}

TEST_CASE("lexer reads identifier symbols", "[lexer]") {
    Lexer L("#foo #valueOf");
    auto t1 = L.next();
    REQUIRE(t1.kind == TokenKind::Symbol);
    REQUIRE(t1.text == "foo");
    auto t2 = L.next();
    REQUIRE(t2.kind == TokenKind::Symbol);
    REQUIRE(t2.text == "valueOf");
}

TEST_CASE("lexer reads binary symbols", "[lexer]") {
    Lexer L("#+ #<= #==");
    REQUIRE(L.next().text == "+");
    REQUIRE(L.next().text == "<=");
    REQUIRE(L.next().text == "==");
}

TEST_CASE("lexer reads keyword-selector symbols", "[lexer]") {
    Lexer L("#at:put: #foo:");
    auto t1 = L.next();
    REQUIRE(t1.kind == TokenKind::Symbol);
    REQUIRE(t1.text == "at:put:");
    auto t2 = L.next();
    REQUIRE(t2.kind == TokenKind::Symbol);
    REQUIRE(t2.text == "foo:");
}

TEST_CASE("lexer skips ST-style \"...\" comments", "[lexer]") {
    Lexer L("\"a comment\" 42 \"another\nmultiline\" foo");
    REQUIRE(L.next().intValue == 42);
    auto t = L.next();
    REQUIRE(t.kind == TokenKind::Identifier);
    REQUIRE(t.text == "foo");
}

TEST_CASE("lexer reads floats", "[lexer]") {
    Lexer L("3.14 0.5 42");
    auto t1 = L.next();
    REQUIRE(t1.kind == TokenKind::Float);
    REQUIRE(t1.floatValue == Catch::Approx(3.14));
    auto t2 = L.next();
    REQUIRE(t2.kind == TokenKind::Float);
    REQUIRE(t2.floatValue == Catch::Approx(0.5));
    auto t3 = L.next();
    REQUIRE(t3.kind == TokenKind::Integer);
    REQUIRE(t3.intValue == 42);
}

TEST_CASE("Lexer::tokenize returns full sequence ending in EOF", "[lexer]") {
    auto tokens = Lexer("a := 1.").tokenize();
    REQUIRE(tokens.size() == 5);   // a, :=, 1, ., EOF
    REQUIRE(tokens[0].kind == TokenKind::Identifier);
    REQUIRE(tokens[1].kind == TokenKind::Assign);
    REQUIRE(tokens[2].kind == TokenKind::Integer);
    REQUIRE(tokens[3].kind == TokenKind::Period);
    REQUIRE(tokens[4].kind == TokenKind::EndOfFile);
}

TEST_CASE("lexer skips a leading shebang line and keeps line numbers", "[lexer]") {
    Lexer L("#!/usr/bin/env protost\nfoo #bar");
    auto t1 = L.next();
    REQUIRE(t1.kind == TokenKind::Identifier);
    REQUIRE(t1.text == "foo");
    REQUIRE(t1.line == 2);
    REQUIRE(t1.column == 1);
    auto t2 = L.next();
    REQUIRE(t2.kind == TokenKind::Symbol);
    REQUIRE(t2.text == "bar");
    REQUIRE(L.next().kind == TokenKind::EndOfFile);

    // A script that is only a shebang line is empty.
    REQUIRE(Lexer("#!/usr/bin/env protost").next().kind == TokenKind::EndOfFile);

    // Only the very first two bytes count: `#!` later is not a shebang.
    REQUIRE(Lexer(" #!x").next().kind != TokenKind::EndOfFile);
}

// K16, D51: a float literal is the correctly rounded double, read without the
// C locale (parseDecimalDouble over std::from_chars).
#include "runtime/DecimalDouble.h"
#include <charconv>
#include <clocale>
#include <cstdint>
#include <cstring>
#include <random>

namespace {
std::uint64_t bitsOf(double d) {
    std::uint64_t b = 0;
    std::memcpy(&b, &d, sizeof b);
    return b;
}
double lexFloat(const std::string& text) {
    Lexer L(text);
    auto t = L.next();
    REQUIRE(t.kind == TokenKind::Float);
    return t.floatValue;
}
} // namespace

TEST_CASE("float literals round to nearest, ties to even, at the edges", "[lexer][k16]") {
    // 2^53 + 1 is halfway between 2^53 and 2^53 + 2: ties to the even 2^53.
    REQUIRE(lexFloat("9007199254740993.0") == 9007199254740992.0);
    REQUIRE(lexFloat("9007199254740995.0") == 9007199254740996.0);
    // The smallest subnormal and the halfway point below it.
    REQUIRE(bitsOf(lexFloat("5e-324")) == 1u);
    REQUIRE(bitsOf(lexFloat("2.4703282292062328e-324")) == 1u);
    REQUIRE(bitsOf(lexFloat("2.4703282292062327e-324")) == 0u);
    REQUIRE(bitsOf(lexFloat("1e-400")) == 0u);
    REQUIRE(bitsOf(lexFloat("-1e-400")) == bitsOf(-0.0));
    // The largest normal and the smallest normal double.
    REQUIRE(lexFloat("1.7976931348623157e308") == 1.7976931348623157e308);
    REQUIRE(lexFloat("2.2250738585072014e-308") == 2.2250738585072014e-308);
    // Beyond the largest double: an error, not infinity.
    Lexer L("1.0e309");
    REQUIRE(L.next().kind == TokenKind::Error);
}

TEST_CASE("float literals read back every double's shortest form", "[lexer][k16]") {
    std::mt19937_64 rng(20261111);
    for (int i = 0; i < 4000; ++i) {
        std::uint64_t b = rng() & 0x7fffffffffffffffULL;
        if (i % 4 == 0) b &= 0x000fffffffffffffULL;   // subnormals
        double d = 0.0;
        std::memcpy(&d, &b, sizeof d);
        if (!std::isfinite(d)) continue;
        char buf[64];
        auto res = std::to_chars(buf, buf + sizeof buf, d, std::chars_format::scientific);
        std::string text(buf, res.ptr);
        // A protoST literal writes a positive exponent without '+', and its
        // mantissa always has a fraction part ("1e5" is an Integer).
        if (auto plus = text.find("e+"); plus != std::string::npos) text.erase(plus + 1, 1);
        if (text.find('.') == std::string::npos) text.insert(text.find('e'), ".0");
        INFO(text);
        REQUIRE(bitsOf(lexFloat(text)) == b);
    }
}

TEST_CASE("float literals ignore LC_NUMERIC", "[lexer][k16]") {
    const char* previous = std::setlocale(LC_NUMERIC, nullptr);
    const std::string saved = previous ? previous : "C";
    bool commaLocale = false;
    for (const char* name : {"es_AR.UTF-8", "es_AR.utf8", "de_DE.UTF-8", "de_DE.utf8", "fr_FR.UTF-8"}) {
        if (std::setlocale(LC_NUMERIC, name)) { commaLocale = true; break; }
    }
    double viaLexer = lexFloat("1.5");
    double viaHelper = 0.0;
    const bool ok = protoST::parseDecimalDouble("2.25e-1", viaHelper);
    std::setlocale(LC_NUMERIC, saved.c_str());
    if (!commaLocale) WARN("no comma-decimal locale installed; ran in the C locale");
    REQUIRE(viaLexer == 1.5);
    REQUIRE(ok);
    REQUIRE(viaHelper == 0.225);
}

TEST_CASE("parseDecimalDouble refuses what is not a decimal numeral", "[lexer][k16]") {
    double d = 0.0;
    REQUIRE_FALSE(protoST::parseDecimalDouble("0x10", d));
    REQUIRE_FALSE(protoST::parseDecimalDouble("inf", d));
    REQUIRE_FALSE(protoST::parseDecimalDouble("nan", d));
    REQUIRE_FALSE(protoST::parseDecimalDouble("1.5x", d));
    REQUIRE_FALSE(protoST::parseDecimalDouble("--1", d));
    REQUIRE(protoST::parseDecimalDouble("1e400", d));
    REQUIRE(std::isinf(d));
    REQUIRE(protoST::parseDecimalDouble("-1e400", d));
    REQUIRE((std::isinf(d) && d < 0));
}

// Explicit state II (addendum §5.6, D78): `#{` opens a value-sequence literal.
// `#(`, `#[`, a plain `{` and the characters `#{` inside a string or a comment
// keep their meaning.
TEST_CASE("lexer reads #{ as the start of a value-sequence literal", "[lexer]") {
    Lexer L("#{ 1. 2 } #( { #[ '#{' \"#{\" }");
    auto t = L.next();
    REQUIRE(t.kind == TokenKind::HashLBrace);
    REQUIRE(t.text == "#{");
    REQUIRE(t.column == 1);
    REQUIRE(L.next().kind == TokenKind::Integer);
    REQUIRE(L.next().kind == TokenKind::Period);
    REQUIRE(L.next().kind == TokenKind::Integer);
    REQUIRE(L.next().kind == TokenKind::RBrace);
    REQUIRE(L.next().kind == TokenKind::HashLParen);
    REQUIRE(L.next().kind == TokenKind::LBrace);
    REQUIRE(L.next().kind == TokenKind::HashLBracket);
    auto s = L.next();
    REQUIRE(s.kind == TokenKind::String);
    REQUIRE(s.text == "#{");
    REQUIRE(L.next().kind == TokenKind::RBrace);   // the comment is skipped
    REQUIRE(L.next().kind == TokenKind::EndOfFile);
}
