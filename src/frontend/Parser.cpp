#include "Parser.h"

#include <algorithm>
#include <cctype>

namespace protoST {

static bool isSendKind(ast::NodeKind k) {
    return k == ast::NodeKind::UnarySend
        || k == ast::NodeKind::BinarySend
        || k == ast::NodeKind::KeywordSend
        || k == ast::NodeKind::CallSend;
}

Parser::Parser(std::string source) : lexer_(std::move(source)) {
    advance();
}

void Parser::advance() {
    prev_ = current_;
    current_ = lexer_.next();
    while (current_.kind == TokenKind::Error) {
        error(current_, current_.text);
        current_ = lexer_.next();
    }
}

bool Parser::match(TokenKind k) {
    if (current_.kind != k) return false;
    advance();
    return true;
}

Token Parser::consume(TokenKind k, const std::string& msg) {
    if (current_.kind == k) { Token t = current_; advance(); return t; }
    error(current_, msg);
    return current_;
}

void Parser::error(const Token& at, const std::string& msg) {
    errors_.push_back(ParseError{msg, at.line, at.column});
}

void Parser::synchronize() {
    while (current_.kind != TokenKind::EndOfFile &&
           current_.kind != TokenKind::Period) {
        advance();
    }
    if (current_.kind == TokenKind::Period) advance();
}

ast::NodePtr Parser::parseModule() {
    auto mod = ast::makeNode(ast::NodeKind::Module, 1, 1);
    while (current_.kind != TokenKind::EndOfFile) {
        if (current_.kind == TokenKind::Pipe) {
            parseTopTemporaries(*mod);
            continue;
        }
        auto top = parseTopForm();
        if (top) mod->children.push_back(std::move(top));
        else     synchronize();
    }
    return mod;
}

// Workspace-style temporaries at top level: `| a b |`. Each name is bound to
// nil, exactly as a declared temporary starts out in Smalltalk; the binding
// itself follows the usual top-level rule (module local, or global in the
// REPL).
void Parser::parseTopTemporaries(ast::Node& mod) {
    advance(); // opening '|'
    while (current_.kind == TokenKind::Identifier) {
        auto a = ast::makeNode(ast::NodeKind::Assignment, current_.line, current_.column);
        a->text = current_.text;
        a->children.push_back(ast::makeNode(ast::NodeKind::NilLit, current_.line, current_.column));
        mod.children.push_back(std::move(a));
        advance();
    }
    consume(TokenKind::Pipe, "expected '|' to close temporaries");
}

// `Name >>` and `Name class >>` can only begin a method declaration (`>>` is
// not a binary selector), so an expression never continues into one: a
// method whose last statement has no period ends there even without a
// blank line.
bool Parser::atDeclarationStart() {
    if (current_.kind != TokenKind::Identifier) return false;
    Token p = lexer_.peek();
    if (p.kind == TokenKind::GtGt) return true;
    return p.kind == TokenKind::Identifier && p.text == "class"
        && lexer_.peekSecond().kind == TokenKind::GtGt;
}

ast::NodePtr Parser::parseTopForm() {
    // class/method declarations begin with `Identifier`. Distinguish:
    //   Identifier 'subclass:' #Identifier ... .                 -> ClassDecl
    //   Identifier ['class'] '>>' <selector-pattern> body        -> MethodDecl
    //   else                                                     -> expression statement '.'
    if (current_.kind == TokenKind::Identifier) {
        Token classId = current_;
        Token after = lexer_.peek();
        if (after.kind == TokenKind::GtGt) {
            advance(); // consume class id
            advance(); // consume >>
            return parseMethodDecl(classId, /*classSide=*/false);
        }
        if (after.kind == TokenKind::Identifier && after.text == "class"
            && lexer_.peekSecond().kind == TokenKind::GtGt) {
            advance(); // class id
            advance(); // 'class'
            if (current_.kind == TokenKind::GtGt) {
                advance(); // >>
                return parseMethodDecl(classId, /*classSide=*/true);
            }
            // not a method decl; bail to expression - rewind impossible, so report error
            error(current_, "expected '>>' after 'class'");
            synchronize();
            return nullptr;
        }
        if (after.kind == TokenKind::Keyword
            && (after.text == "subclass:" || after.text == "valueSubclass:")) {
            const bool isValue = after.text == "valueSubclass:";
            advance(); // consume class id
            advance(); // consume 'subclass:' / 'valueSubclass:'
            return parseClassDecl(classId, isValue);
        }
    }
    auto stmt = parseStatement();
    if (!match(TokenKind::Period) && current_.kind != TokenKind::EndOfFile) {
        error(current_, "expected '.' after top-level expression");
    }
    return stmt;
}

ast::NodePtr Parser::parseStatement() {
    if (match(TokenKind::Caret)) {
        auto n = ast::makeNode(ast::NodeKind::Return, prev_.line, prev_.column);
        auto inner = parseExpression();
        if (inner) n->children.push_back(std::move(inner));
        return n;
    }
    return parseExpression();
}

ast::NodePtr Parser::parseExpression() {
    // An assignment is itself an expression yielding the assigned value, so it
    // may appear as the right-hand side of another assignment (§3.6: chained
    // assignment `a := b := 0`). Detect `identifier :=` here, before falling
    // through to message-send parsing, and recurse for the RHS.
    if (current_.kind == TokenKind::Identifier && lexer_.peek().kind == TokenKind::Assign) {
        Token id = current_; advance();   // identifier
        advance();                         // ':='
        if (id.text == "self" || id.text == "super" || id.text == "thisContext"
            || id.text == "true" || id.text == "false" || id.text == "nil")
            error(id, "cannot assign to the pseudo-variable '" + id.text + "'");
        auto rhs = parseExpression();
        auto n = ast::makeNode(ast::NodeKind::Assignment, id.line, id.column);
        n->text = id.text;
        if (rhs) n->children.push_back(std::move(rhs));
        return n;
    }
    auto first = parseKeywordSend();
    if (!first || current_.kind != TokenKind::Semicolon || atBlankLineBoundary()
        || !isSendKind(first->kind)) {
        return first;
    }
    // Promote receiver: cascade.children[0] = first.children[0]; rest are headless sends
    auto cascade = ast::makeNode(ast::NodeKind::Cascade, first->line, first->column);
    cascade->children.push_back(std::move(first->children[0]));
    first->children.erase(first->children.begin());
    cascade->children.push_back(std::move(first));
    while (!atBlankLineBoundary() && match(TokenKind::Semicolon)) {
        // parse a single message with receiver=nullptr (we manufacture)
        Token t = current_;
        if (current_.kind == TokenKind::Identifier) {
            // unary selector
            advance();
            auto n = ast::makeNode(ast::NodeKind::UnarySend, t.line, t.column);
            n->text = t.text;
            // chain unary
            while (current_.kind == TokenKind::Identifier && !atBlankLineBoundary()) {
                Token chained = current_; advance();
                auto outer = ast::makeNode(ast::NodeKind::UnarySend, chained.line, chained.column);
                outer->text = chained.text;
                outer->children.push_back(std::move(n));
                n = std::move(outer);
            }
            cascade->children.push_back(std::move(n));
        } else if (current_.kind == TokenKind::BinaryOp ||
                   current_.kind == TokenKind::Pipe) {
            Token op = current_; advance();
            auto right = parseUnarySend();
            auto n = ast::makeNode(ast::NodeKind::BinarySend, op.line, op.column);
            n->text = (op.kind == TokenKind::Pipe) ? "|" : op.text;
            // partial: no receiver (placeholder will be filled at codegen time)
            if (right) n->children.push_back(std::move(right));
            cascade->children.push_back(std::move(n));
        } else if (current_.kind == TokenKind::Keyword) {
            auto n = ast::makeNode(ast::NodeKind::KeywordSend, current_.line, current_.column);
            std::string selector;
            while (current_.kind == TokenKind::Keyword) {
                selector += current_.text; advance();
                auto arg = parseBinarySend();
                if (arg) n->children.push_back(std::move(arg));
            }
            n->text = std::move(selector);
            cascade->children.push_back(std::move(n));
        } else {
            error(current_, "expected message after ';' in cascade");
            break;
        }
    }
    return cascade;
}

ast::NodePtr Parser::parseUnarySend() {
    auto recv = parsePrimary();
    while (recv && current_.kind == TokenKind::Identifier && !atBlankLineBoundary()
           && !atDeclarationStart()) {
        // distinguish: only an identifier that is NOT followed by ':' is a unary selector;
        // keyword selectors come tokenised as TokenKind::Keyword.
        Token sel = current_;
        // Call-form send: `recv name(args)`. Detected by peeking past the
        // identifier for an immediate LParen. Binds at unary precedence
        // (tighter than binary / keyword).
        if (callParenFollows(sel)) {
            advance(); // consume identifier
            advance(); // consume '('
            recv = parseCallSend(sel, std::move(recv), /*implicitReceiver=*/false);
            continue;
        }
        advance();
        auto n = ast::makeNode(ast::NodeKind::UnarySend, sel.line, sel.column);
        n->text = sel.text;
        n->children.push_back(std::move(recv));
        recv = std::move(n);
    }
    return recv;
}

// D9: a `|` token following an operand is the eager boolean-or binary
// operator. `|` is overloaded: it also delimits the `| locals |` declaration,
// but those declarations are consumed up front (before any statement) by
// parseBlock / parseMethodDecl, so a `|` reaching a binary-send position is
// unambiguously the operator. `parseBinaryOpToken` normalises a `Pipe` token
// to its operator spelling.
static bool isBinaryOpToken(TokenKind k) {
    return k == TokenKind::BinaryOp || k == TokenKind::Pipe;
}

ast::NodePtr Parser::parseBinarySend() {
    auto left = parseUnarySend();
    while (left && isBinaryOpToken(current_.kind) && !atBlankLineBoundary()) {
        Token op = current_; advance();
        std::string opText = (op.kind == TokenKind::Pipe) ? "|" : op.text;
        auto right = parseUnarySend();
        auto n = ast::makeNode(ast::NodeKind::BinarySend, op.line, op.column);
        n->text = opText;
        n->children.push_back(std::move(left));
        if (right) n->children.push_back(std::move(right));
        left = std::move(n);
    }
    return left;
}

ast::NodePtr Parser::parseKeywordSend() {
    auto recv = parseBinarySend();
    if (recv && current_.kind == TokenKind::Keyword && !atBlankLineBoundary()) {
        auto n = ast::makeNode(ast::NodeKind::KeywordSend, current_.line, current_.column);
        n->children.push_back(std::move(recv));
        std::string selector;
        while (current_.kind == TokenKind::Keyword && !atBlankLineBoundary()) {
            selector += current_.text;            // includes trailing ':'
            advance();
            auto arg = parseBinarySend();
            if (arg) n->children.push_back(std::move(arg));
        }
        n->text = std::move(selector);
        return n;
    }
    return recv;
}

ast::NodePtr Parser::parsePrimary() {
    Token t = current_;
    switch (current_.kind) {
        case TokenKind::Integer: {
            advance();
            auto n = ast::makeNode(ast::NodeKind::IntegerLit, t.line, t.column);
            n->intValue = t.intValue; n->text = t.text;
            if (t.large) { n->boolFlag = true; n->intValue = t.radix; }
            return n;
        }
        case TokenKind::Float: {
            advance();
            auto n = ast::makeNode(ast::NodeKind::FloatLit, t.line, t.column);
            n->floatValue = t.floatValue; n->text = t.text;
            return n;
        }
        case TokenKind::String: {
            advance();
            auto n = ast::makeNode(ast::NodeKind::StringLit, t.line, t.column);
            n->text = t.text; return n;
        }
        case TokenKind::Char: {
            advance();
            auto n = ast::makeNode(ast::NodeKind::CharLit, t.line, t.column);
            n->text = t.text; return n;
        }
        case TokenKind::Symbol: {
            advance();
            auto n = ast::makeNode(ast::NodeKind::SymbolLit, t.line, t.column);
            n->text = t.text; return n;
        }
        case TokenKind::True:   advance(); return ast::makeNode(ast::NodeKind::TrueLit,  t.line, t.column);
        case TokenKind::False:  advance(); return ast::makeNode(ast::NodeKind::FalseLit, t.line, t.column);
        case TokenKind::Nil:    advance(); return ast::makeNode(ast::NodeKind::NilLit,   t.line, t.column);
        case TokenKind::Identifier: {
            // Bare call-form at primary position: `name(args)` desugars to
            // `self name(args)`. Reserved identifiers (self / super /
            // thisContext) are NOT subject to this rewrite — `self(...)`
            // would never make sense as a self-send-on-self.
            if (t.text != "self" && t.text != "super" && t.text != "thisContext"
                && callParenFollows(t)) {
                advance();              // consume identifier
                advance();              // consume '('
                auto selfRecv = ast::makeNode(ast::NodeKind::Self, t.line, t.column);
                selfRecv->text = "self";
                return parseCallSend(t, std::move(selfRecv),
                                     /*implicitReceiver=*/true);
            }
            advance();
            ast::NodeKind k = ast::NodeKind::Identifier;
            if (t.text == "self")        k = ast::NodeKind::Self;
            else if (t.text == "super")  k = ast::NodeKind::Super;
            else if (t.text == "thisContext") k = ast::NodeKind::ThisContext;
            auto n = ast::makeNode(k, t.line, t.column);
            n->text = t.text;
            return n;
        }
        case TokenKind::LParen: {
            advance();
            NestedExpressionScope nested(*this);
            auto inner = parseExpression();
            consume(TokenKind::RParen, "expected ')'");
            return inner;
        }
        case TokenKind::LBracket:
            return parseBlock();
        // A brace `{ e1. e2 }`, or (explicit state II, addendum §5.6, D78)
        // the value literal `#{ e1. e2 }`, parsed the same way: each element
        // is an expression evaluated at run time.
        case TokenKind::LBrace:
        case TokenKind::HashLBrace: {
            Token open = current_; advance();
            const bool value = open.kind == TokenKind::HashLBrace;
            NestedExpressionScope nested(*this);
            auto arr = ast::makeNode(value ? ast::NodeKind::ValueSeqLit : ast::NodeKind::DynArrayLit,
                                     open.line, open.column);
            while (current_.kind != TokenKind::RBrace && current_.kind != TokenKind::EndOfFile) {
                auto e = parseExpression();
                if (e) arr->children.push_back(std::move(e));
                if (!match(TokenKind::Period)) break;
            }
            consume(TokenKind::RBrace, value ? "expected '}' to close value-sequence literal"
                                             : "expected '}' to close dynamic array");
            return arr;
        }
        case TokenKind::HashLParen: {
            Token open = current_; advance();
            return parseLiteralArray(open.line, open.column);
        }
        case TokenKind::HashLBracket: {
            Token open = current_; advance();
            return parseByteArrayLiteral(open.line, open.column);
        }
        default:
            error(current_, std::string("expected primary expression, got ") + tokenKindName(current_.kind));
            advance();
            return nullptr;
    }
}

// D16: parse a `#( … )` literal array. The opening `#(` (or, when nested, a
// `(` standing in for `#(`) has already been consumed; the elements run up to
// the matching `)`. Each element is a compile-time literal — a number, char,
// string, symbol, the booleans / nil, a bare identifier (taken as a symbol),
// or a nested literal array introduced by `#(` or by a plain `(`.
ast::NodePtr Parser::parseLiteralArray(int openLine, int openCol) {
    auto arr = ast::makeNode(ast::NodeKind::ArrayLit, openLine, openCol);
    while (current_.kind != TokenKind::RParen &&
           current_.kind != TokenKind::EndOfFile) {
        auto elem = parseLiteralArrayElement();
        if (elem) arr->children.push_back(std::move(elem));
        else      break;  // parseLiteralArrayElement already reported the error
    }
    consume(TokenKind::RParen, "expected ')' to close literal array");
    return arr;
}

ast::NodePtr Parser::parseLiteralArrayElement() {
    Token t = current_;
    switch (t.kind) {
        case TokenKind::Integer:
            advance();
            { auto n = ast::makeNode(ast::NodeKind::IntegerLit, t.line, t.column);
              n->intValue = t.intValue; n->text = t.text;
            if (t.large) { n->boolFlag = true; n->intValue = t.radix; } return n; }
        case TokenKind::Float:
            advance();
            { auto n = ast::makeNode(ast::NodeKind::FloatLit, t.line, t.column);
              n->floatValue = t.floatValue; n->text = t.text; return n; }
        case TokenKind::String:
            advance();
            { auto n = ast::makeNode(ast::NodeKind::StringLit, t.line, t.column);
              n->text = t.text; return n; }
        case TokenKind::Char:
            advance();
            { auto n = ast::makeNode(ast::NodeKind::CharLit, t.line, t.column);
              n->text = t.text; return n; }
        case TokenKind::Symbol:
            advance();
            { auto n = ast::makeNode(ast::NodeKind::SymbolLit, t.line, t.column);
              n->text = t.text; return n; }
        case TokenKind::True:  advance(); return ast::makeNode(ast::NodeKind::TrueLit,  t.line, t.column);
        case TokenKind::False: advance(); return ast::makeNode(ast::NodeKind::FalseLit, t.line, t.column);
        case TokenKind::Nil:   advance(); return ast::makeNode(ast::NodeKind::NilLit,   t.line, t.column);
        // A bare identifier inside `#( … )` is a symbol (`#(foo bar)` is two
        // symbols). Keyword tokens (`at:`) likewise form a symbol element.
        case TokenKind::Identifier:
            advance();
            { auto n = ast::makeNode(ast::NodeKind::SymbolLit, t.line, t.column);
              n->text = t.text; return n; }
        // Keyword parts written without spaces form one symbol, as in
        // Smalltalk: `#(at:put:)` holds #at:put:, `#(at: put:)` two symbols.
        case TokenKind::Keyword: {
            std::string text = t.text;
            int endColumn = t.column + static_cast<int>(t.text.size());
            advance();
            while (current_.kind == TokenKind::Keyword && current_.line == t.line
                   && current_.column == endColumn) {
                text += current_.text;
                endColumn += static_cast<int>(current_.text.size());
                advance();
            }
            auto n = ast::makeNode(ast::NodeKind::SymbolLit, t.line, t.column);
            n->text = text;
            return n;
        }
        // A nested `#( … )` element, or — standard Smalltalk — a bare `( … )`
        // group, which inside a literal array is itself a nested literal array.
        case TokenKind::HashLParen:
        case TokenKind::LParen:
            advance();
            return parseLiteralArray(t.line, t.column);
        // A byte array inside a literal array, as in Pharo: `#(#[1 2] 3)`.
        case TokenKind::HashLBracket:
            advance();
            return parseByteArrayLiteral(t.line, t.column);
        default:
            error(current_, "unexpected token in literal array literal");
            advance();
            return nullptr;
    }
}

// A `#[ … ]` byte array literal (Pharo syntax). The opening `#[` has already
// been consumed. Each element is an integer literal from 0 to 255; anything
// else is a compile error, so the bytes are known and checked here and the
// node carries them in `text`.
ast::NodePtr Parser::parseByteArrayLiteral(int openLine, int openCol) {
    auto bytes = ast::makeNode(ast::NodeKind::ByteArrayLit, openLine, openCol);
    while (current_.kind != TokenKind::RBracket &&
           current_.kind != TokenKind::EndOfFile) {
        const Token t = current_;
        if (t.kind != TokenKind::Integer || t.large || t.intValue < 0 || t.intValue > 255) {
            error(t, "a byte array literal holds integers from 0 to 255, got '" + t.text + "'");
            // Skip to the closing bracket so one bad element is one error.
            while (current_.kind != TokenKind::RBracket &&
                   current_.kind != TokenKind::EndOfFile) advance();
            break;
        }
        bytes->text.push_back(static_cast<char>(t.intValue));
        advance();
    }
    consume(TokenKind::RBracket, "expected ']' to close byte array literal");
    return bytes;
}

ast::NodePtr Parser::parseBlock() {
    Token open = current_; advance(); // consume '['
    NestedExpressionScope nested(*this);
    auto blk = ast::makeNode(ast::NodeKind::Block, open.line, open.column);

    // arguments: : name : name ... (then a '|' if any arg present)
    int nArgs = 0;
    while (current_.kind == TokenKind::Colon) {
        advance();
        if (current_.kind != TokenKind::Identifier) {
            error(current_, "expected block argument name after ':'");
            break;
        }
        blk->stringList.push_back(current_.text);
        ++nArgs;
        advance();
    }
    if (nArgs > 0) consume(TokenKind::Pipe, "expected '|' after block arguments");

    // locals between '|...|' (if first token is Pipe)
    if (current_.kind == TokenKind::Pipe) {
        advance();
        while (current_.kind == TokenKind::Identifier) {
            blk->stringList.push_back(current_.text);
            advance();
        }
        consume(TokenKind::Pipe, "expected '|' to close block locals");
    }

    blk->intValue = nArgs;

    // statements
    while (current_.kind != TokenKind::RBracket &&
           current_.kind != TokenKind::EndOfFile) {
        auto stmt = parseStatement();
        if (stmt) blk->children.push_back(std::move(stmt));
        if (!match(TokenKind::Period)) break;
    }
    consume(TokenKind::RBracket, "expected ']' to close block");
    return blk;
}

// A blank line ends a method body. Method bodies are indented and top-level
// code starts in column 1, so an indented statement right after the blank
// line is almost certainly meant to continue the method: report the rule
// instead of silently running that statement at top level.
void Parser::checkBlankLineContinuation(const ast::Node* method) {
    if (current_.kind == TokenKind::EndOfFile || current_.column <= 1) return;
    std::string where = method ? method->text : std::string();
    if (method && !method->stringList.empty()) where += ">>" + method->stringList.front();
    error(current_, "a blank line ends a method body; this indented statement "
                    "would run at top level, outside " + where
                    + " (remove the blank line or unindent the statement)");
}

ast::NodePtr Parser::parseMethodDecl(Token classIdent, bool classSide) {
    // Call-form decl: `Class >> name(pos, named=default)`. Detect by peeking
    // for `Identifier LParen` and route to the dedicated helper. The bare
    // identifier (no parens) keeps falling through to the unary path below.
    if (current_.kind == TokenKind::Identifier && callParenFollows(current_)) {
        Token nameTok = current_;
        advance(); // consume method name
        advance(); // consume '('
        return parseCallMethodDecl(classIdent, classSide, nameTok);
    }

    auto md = ast::makeNode(ast::NodeKind::MethodDecl, classIdent.line, classIdent.column);
    md->text = classIdent.text;
    md->boolFlag = classSide;

    std::string selector;
    int nArgs = 0;

    if (current_.kind == TokenKind::Identifier) {
        // unary
        selector = current_.text;
        advance();
    } else if (current_.kind == TokenKind::BinaryOp || current_.kind == TokenKind::Pipe) {
        // `|` lexes as Pipe (temporaries) but is also a binary selector.
        selector = current_.kind == TokenKind::Pipe ? std::string("|") : current_.text;
        advance();
        if (current_.kind != TokenKind::Identifier) {
            error(current_, "expected argument name after binary selector");
        } else {
            md->stringList.push_back(current_.text);
            advance();
            ++nArgs;
        }
    } else if (current_.kind == TokenKind::Keyword) {
        while (current_.kind == TokenKind::Keyword) {
            selector += current_.text;
            advance();
            if (current_.kind != TokenKind::Identifier) {
                error(current_, "expected argument name after keyword");
                break;
            }
            md->stringList.push_back(current_.text);
            advance();
            ++nArgs;
        }
    } else {
        error(current_, "expected method selector");
    }

    // selector occupies index 0; shift arguments to start at index 1
    md->stringList.insert(md->stringList.begin(), selector);
    md->intValue = nArgs;

    // optional locals
    if (current_.kind == TokenKind::Pipe) {
        advance();
        while (current_.kind == TokenKind::Identifier) {
            md->stringList.push_back(current_.text);
            advance();
        }
        consume(TokenKind::Pipe, "expected '|' to close method locals");
    }

    // body: statements until we see a token that can only start a top-level form
    // (another Identifier followed by '>>' / 'class' / 'subclass:', or EOF).
    // A '^' return statement also terminates the body (anything following is a
    // new top-level form), and so does a blank line (0.4.0): without it, a
    // method with no top-level '^' swallowed every statement that followed.
    while (current_.kind != TokenKind::EndOfFile) {
        if (current_.blankLineBefore) { checkBlankLineContinuation(md.get()); break; }
        // A statement that starts at column 1 on a later line, after the
        // body's first statement, begins a new top-level form: method bodies
        // are indented, so an unindented line is the program continuing.
        if (current_.column == 1 && current_.line > classIdent.line && !md->children.empty()) {
            // A return at column 1 can only belong to the method above:
            // report it rather than run it as a top-level statement.
            if (current_.kind == TokenKind::Caret)
                error(current_, "unindented ^ after the method " + classIdent.text
                      + ": indent method bodies (an unindented line starts a new top-level statement)");
            break;
        }
        methodHeaderLine_ = classIdent.line;
        // stop at the start of another method/class decl
        if (current_.kind == TokenKind::Identifier) {
            Token p = lexer_.peek();
            if (p.kind == TokenKind::GtGt) break;
            if (p.kind == TokenKind::Identifier && p.text == "class"
                && lexer_.peekSecond().kind == TokenKind::GtGt) break;
            if (p.kind == TokenKind::Keyword
                && (p.text == "subclass:" || p.text == "valueSubclass:")) break;
        }
        auto stmt = parseStatement();
        const bool isReturn = stmt && stmt->kind == ast::NodeKind::Return;
        if (stmt) md->children.push_back(std::move(stmt));
        if (!match(TokenKind::Period)) break;
        // After a ^, what follows on the same line is the next top-level form
        // (one-line style: `C >> m ^ 1. C new m.`); indented lines below stay
        // in the method as unreachable code, as in Pharo.
        if (isReturn && current_.line == prev_.line) break;
    }
    methodHeaderLine_ = 0;
    return md;
}

// Stubs that subsequent tasks fill in
ast::NodePtr Parser::parseAssignmentRHS(ast::NodePtr) { return nullptr; }

ast::NodePtr Parser::parseClassDecl(Token classIdent, bool isValue) {
    auto cd = ast::makeNode(ast::NodeKind::ClassDecl, classIdent.line, classIdent.column);
    cd->stringList.push_back(classIdent.text);   // superclass name at [0]
    cd->isValueDecl = isValue;

    // expect a Symbol literal #Name
    if (current_.kind != TokenKind::Symbol) {
        error(current_, std::string("expected #ClassName after ")
                        + (isValue ? "valueSubclass:" : "subclass:"));
        synchronize();
        return cd;
    }
    cd->text = current_.text;
    advance();

    auto parseStringList = [&](std::vector<std::string>& out) {
        // parses a single 'a b c' string literal as space-separated identifiers
        if (current_.kind == TokenKind::String) {
            std::string s = current_.text;
            advance();
            std::string cur;
            for (char ch : s) {
                if (std::isspace(static_cast<unsigned char>(ch))) {
                    if (!cur.empty()) { out.push_back(std::move(cur)); cur.clear(); }
                } else cur += ch;
            }
            if (!cur.empty()) out.push_back(std::move(cur));
        } else {
            error(current_, "expected string literal");
        }
    };

    // Track inst-var and class-var name lists separately so the user may write
    // the clauses in any order. The two lists are then packed into stringList
    // with intValue = ivCount as the boundary (see ClassDecl shape in AST.h).
    std::vector<std::string> ivs;
    std::vector<IvarModifier> ivMods;   // aligned with ivs
    std::vector<std::string> cvs;

    // Explicit-state spec §6.1: instanceVariableNames: declares plain
    // instance variables, constantNames:, writeOnceNames: and atomicNames:
    // declare them with a modifier. Every clause appends to `ivs`, so the
    // names keep source order: clause by clause as written, and in order
    // within each clause.
    auto ivarClause = [&](IvarModifier mod) {
        if (mod != IvarModifier::Plain) cd->modifierClauses.push_back(mod);
        advance();
        parseStringList(ivs);
        ivMods.resize(ivs.size(), mod);
    };

    while (current_.kind == TokenKind::Keyword) {
        if (current_.text == "instanceVariableNames:") {
            ivarClause(IvarModifier::Plain);
        } else if (current_.text == "constantNames:") {
            ivarClause(IvarModifier::Constant);
        } else if (current_.text == "writeOnceNames:") {
            ivarClause(IvarModifier::WriteOnce);
        } else if (current_.text == "atomicNames:") {
            ivarClause(IvarModifier::Atomic);
        } else if (current_.text == "derivedNames:") {
            // Explicit-state spec §5.1: the fields of a value class that its
            // initialize computes. Accepted on either form so that the
            // compiler can name the misplaced clause on subclass: (V19).
            cd->hasDerivedClause = true;
            advance();
            parseStringList(cd->derivedNames);
        } else if (current_.text == "uses:") {
            // T3-b: multiple inheritance / mixins. `uses:` takes an expression
            // — typically a `{ MixinA. MixinB }` dynamic-array literal — whose
            // elements are class objects to add as additional parents,
            // alongside the primary superclass. The argument expression is
            // stored as the single child of the ClassDecl node; the compiler
            // emits it and routes the result through `__addMixins:`.
            advance();
            auto mixins = parseBinarySend();
            if (mixins) cd->children.push_back(std::move(mixins));
            else error(current_, "expected an expression after uses:");
        } else if (current_.text == "classVariableNames:") {
            advance();
            // D19 (2026-06-13): class-variable names are honoured by the
            // compiler. They become attributes on the class object (mangled
            // as `_iv_<name>`, the same key shape inst vars use), reachable
            // from any instance via the prototype-chain attribute walk —
            // see docs/STATUS.md D19 and docs/LANGUAGE.md §3.2 for the
            // semantics.
            parseStringList(cvs);
        } else if (current_.text == "package:" || current_.text == "category:"
                   || current_.text == "poolDictionaries:" || current_.text == "tag:") {
            // Pharo's class-definition keywords with no meaning in a file
            // (packages, categories, pools): accepted and ignored, so class
            // definitions copied from Pharo compile. The argument is a string.
            advance();
            if (current_.kind == TokenKind::String || current_.kind == TokenKind::Symbol) advance();
            else error(current_, "expected a string after " + prev_.text);
        } else {
            error(current_, "unknown keyword in class declaration: " + current_.text);
            break;
        }
    }

    // Pack: stringList = [super, ...ivs, ...cvs], intValue = ivs.size().
    for (auto& s : ivs) cd->stringList.push_back(std::move(s));
    for (auto& s : cvs) cd->stringList.push_back(std::move(s));
    cd->intValue = static_cast<long long>(ivs.size());
    cd->ivarModifiers = std::move(ivMods);

    // consume optional terminating '.'
    match(TokenKind::Period);
    return cd;
}

// Binary-precedence expression parser that treats top-level `,` and `=` as
// terminators rather than binary operators. Required inside call-form arg
// lists because the lexer tokenises `,` as a BinaryOp with text "," and `=`
// as a BinaryOp with text "=" — left in their normal roles, parseBinarySend
// would happily chain `f(1, factor = 7)` into a single (((1 , factor) = 7))
// expression, which is exactly what we want to AVOID.
//
// Parenthesised sub-expressions still parse `,` and `=` as binary operators:
// parsePrimary recurses through parseExpression, which uses the regular
// parseBinarySend. So `f((a = b))` passes the comparison `a = b` as a
// positional value, and `f((a, b))` passes the comma-binary result.
ast::NodePtr Parser::parseCallArgExpr() {
    auto left = parseUnarySend();
    while (left && isBinaryOpToken(current_.kind) && !atBlankLineBoundary()) {
        if (current_.kind == TokenKind::BinaryOp
            && (current_.text == "," || current_.text == "=")) {
            break;
        }
        Token op = current_; advance();
        std::string opText = (op.kind == TokenKind::Pipe) ? "|" : op.text;
        auto right = parseUnarySend();
        auto n = ast::makeNode(ast::NodeKind::BinarySend,
                               op.line, op.column);
        n->text = opText;
        n->children.push_back(std::move(left));
        if (right) n->children.push_back(std::move(right));
        left = std::move(n);
    }
    return left;
}

// Parse a call-form argument list. The opening `(` has already been
// consumed; `current_` is at the first argument (or `)` for an empty
// list). Returns a CallSend AST node whose layout is the one documented
// in AST.h (positional values precede named values, named values appear
// in alphabetical key order, named keys live in stringList).
ast::NodePtr Parser::parseCallSend(Token selectorTok, ast::NodePtr receiver,
                                   bool implicitReceiver) {
    NestedExpressionScope nested(*this);
    auto n = ast::makeNode(ast::NodeKind::CallSend,
                           selectorTok.line, selectorTok.column);
    n->text = selectorTok.text;
    n->boolFlag = implicitReceiver;

    std::vector<ast::NodePtr> posArgs;
    std::vector<std::pair<std::string, ast::NodePtr>> namedArgs;

    if (current_.kind != TokenKind::RParen) {
        bool seenNamed = false;
        while (true) {
            // Detect named arg: `Identifier '='` (the lexer tokenises `=` as
            // a BinaryOp). Peek without consuming so a positional expression
            // starting with an identifier still parses correctly.
            bool isNamed = false;
            if (current_.kind == TokenKind::Identifier) {
                const Token& p = lexer_.peek();
                if (p.kind == TokenKind::BinaryOp && p.text == "=") {
                    isNamed = true;
                }
            }

            if (isNamed) {
                Token keyTok = current_;
                advance(); // consume key Identifier
                advance(); // consume '=' BinaryOp
                auto val = parseCallArgExpr();
                // Disallow duplicate names — a parse-time error so the user
                // sees the problem at the call site.
                for (auto& existing : namedArgs) {
                    if (existing.first == keyTok.text) {
                        error(keyTok,
                              "duplicate named argument '" + keyTok.text +
                              "' in call");
                        break;
                    }
                }
                namedArgs.emplace_back(keyTok.text,
                                       val ? std::move(val) : nullptr);
                seenNamed = true;
            } else {
                if (seenNamed) {
                    error(current_,
                          "positional argument after named argument in call");
                }
                auto val = parseCallArgExpr();
                if (val) posArgs.push_back(std::move(val));
            }

            // Comma is lexed as a BinaryOp ","; consume it explicitly.
            if (current_.kind == TokenKind::BinaryOp && current_.text == ",") {
                advance();
                continue;
            }
            break;
        }
    }
    consume(TokenKind::RParen, "expected ')' to close call-form arguments");

    // Cascades over a call-form send are reserved for a future iteration;
    // emit an explicit error if the user wrote one in v1.
    if (current_.kind == TokenKind::Semicolon) {
        error(current_,
              "';' cascades after a call-form send are not supported in v1");
    }

    // Sort named args alphabetically by key. We swap to a stable sort to
    // keep the (already-rejected) duplicate case deterministic in tests.
    std::stable_sort(namedArgs.begin(), namedArgs.end(),
                     [](const auto& a, const auto& b) {
                         return a.first < b.first;
                     });

    const int nPos   = static_cast<int>(posArgs.size());
    const int nNamed = static_cast<int>(namedArgs.size());

    n->children.push_back(std::move(receiver));
    for (auto& a : posArgs) {
        n->children.push_back(std::move(a));
    }
    for (auto& kv : namedArgs) {
        n->stringList.push_back(kv.first);
        n->children.push_back(std::move(kv.second));
    }
    n->intValue  = nPos;
    n->intValue2 = nNamed;
    return n;
}

// Parse a call-form method declaration: `Class >> name(pos, named = default)`
// optionally followed by `| locals |` and the body. The `name` identifier
// and the opening `(` have already been consumed by parseMethodDecl.
ast::NodePtr Parser::parseCallMethodDecl(Token classIdent, bool classSide,
                                         Token methodNameTok) {
    auto md = ast::makeNode(ast::NodeKind::CallMethodDecl,
                            classIdent.line, classIdent.column);
    md->text     = classIdent.text;
    md->boolFlag = classSide;

    // Collect parameters: positional first, then named with `= default`.
    std::vector<std::string> posParams;
    std::vector<std::pair<std::string, ast::NodePtr>> namedParams;

    if (current_.kind != TokenKind::RParen) {
        bool seenNamed = false;
        while (true) {
            if (current_.kind != TokenKind::Identifier) {
                error(current_,
                      "expected parameter name in call-form method declaration");
                break;
            }
            Token pname = current_;
            advance(); // consume name

            // Optional default: `=` followed by an expression makes this a
            // named parameter. Otherwise it stays positional.
            bool hasDefault = (current_.kind == TokenKind::BinaryOp
                               && current_.text == "=");
            if (hasDefault) {
                advance(); // consume '='
                auto defExpr = parseCallArgExpr();
                // Reject duplicates.
                for (auto& existing : namedParams) {
                    if (existing.first == pname.text) {
                        error(pname,
                              "duplicate named parameter '" + pname.text + "'");
                        break;
                    }
                }
                namedParams.emplace_back(pname.text,
                                         defExpr ? std::move(defExpr)
                                                 : nullptr);
                seenNamed = true;
            } else {
                if (seenNamed) {
                    error(pname,
                          "positional parameter after named parameter in "
                          "call-form method declaration");
                }
                // Reject duplicate positional names.
                for (auto& existing : posParams) {
                    if (existing == pname.text) {
                        error(pname,
                              "duplicate parameter name '" + pname.text + "'");
                        break;
                    }
                }
                posParams.push_back(pname.text);
            }

            if (current_.kind == TokenKind::BinaryOp && current_.text == ",") {
                advance();
                continue;
            }
            break;
        }
    }
    consume(TokenKind::RParen,
            "expected ')' to close call-form parameter list");

    // Sort named parameters alphabetically — both the names and their
    // defaults must end up in matching sorted order so the layout invariant
    // of CallMethodDecl holds.
    std::stable_sort(namedParams.begin(), namedParams.end(),
                     [](const auto& a, const auto& b) {
                         return a.first < b.first;
                     });

    const int nPos   = static_cast<int>(posParams.size());
    const int nNamed = static_cast<int>(namedParams.size());

    // stringList: [name, ...posParams, ...sortedNamedParams, ...userLocals]
    md->stringList.push_back(methodNameTok.text);
    for (auto& p : posParams)     md->stringList.push_back(p);
    for (auto& kv : namedParams)  md->stringList.push_back(kv.first);

    md->intValue  = nPos;
    md->intValue2 = nNamed;

    // children: [...sortedDefaultExprs, ...bodyStatements]
    for (auto& kv : namedParams) {
        md->children.push_back(std::move(kv.second));
    }

    // Optional `| locals |`.
    if (current_.kind == TokenKind::Pipe) {
        advance();
        while (current_.kind == TokenKind::Identifier) {
            md->stringList.push_back(current_.text);
            advance();
        }
        consume(TokenKind::Pipe, "expected '|' to close method locals");
    }

    // Body: same termination rule as parseMethodDecl — stop at the next
    // top-level form (`Identifier '>>'`, `'class'`, `'subclass:'`) or EOF.
    while (current_.kind != TokenKind::EndOfFile) {
        if (current_.blankLineBefore) { checkBlankLineContinuation(md.get()); break; }
        // A statement that starts at column 1 on a later line, after the
        // body's first statement, begins a new top-level form: method bodies
        // are indented, so an unindented line is the program continuing.
        if (current_.column == 1 && current_.line > classIdent.line && !md->children.empty()) {
            // A return at column 1 can only belong to the method above:
            // report it rather than run it as a top-level statement.
            if (current_.kind == TokenKind::Caret)
                error(current_, "unindented ^ after the method " + classIdent.text
                      + ": indent method bodies (an unindented line starts a new top-level statement)");
            break;
        }
        methodHeaderLine_ = classIdent.line;
        if (current_.kind == TokenKind::Identifier) {
            Token p = lexer_.peek();
            if (p.kind == TokenKind::GtGt) break;
            if (p.kind == TokenKind::Identifier && p.text == "class"
                && lexer_.peekSecond().kind == TokenKind::GtGt) break;
            if (p.kind == TokenKind::Keyword
                && (p.text == "subclass:" || p.text == "valueSubclass:")) break;
        }
        auto stmt = parseStatement();
        const bool isReturn = stmt && stmt->kind == ast::NodeKind::Return;
        if (stmt) md->children.push_back(std::move(stmt));
        if (!match(TokenKind::Period)) break;
        // After a ^, what follows on the same line is the next top-level form
        // (one-line style: `C >> m ^ 1. C new m.`); indented lines below stay
        // in the method as unreachable code, as in Pharo.
        if (isReturn && current_.line == prev_.line) break;
    }
    methodHeaderLine_ = 0;
    return md;
}

} // namespace protoST
