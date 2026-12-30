#pragma once
#include "AST.h"
#include "Lexer.h"
#include <string>
#include <vector>

namespace protoST {

struct ParseError {
    std::string message;
    int line = 0;
    int column = 0;
};

class Parser {
public:
    explicit Parser(std::string source);

    ast::NodePtr parseModule();
    const std::vector<ParseError>& errors() const { return errors_; }

private:
    Lexer  lexer_;
    Token  current_;
    Token  prev_;
    std::vector<ParseError> errors_;

    void   advance();
    bool   check(TokenKind k) const { return current_.kind == k; }
    bool   match(TokenKind k);
    Token  consume(TokenKind k, const std::string& msg);
    void   error(const Token& at, const std::string& msg);
    void   synchronize();

    // A blank line ends a statement written directly in a method body or at
    // top level, even without a closing period: the expression parser stops
    // at a token preceded by a blank line. Parentheses, blocks and brace
    // arrays clear the flag, so their contents may span blank lines.
    bool   stopAtBlankLine_ = true;
    // Line of the method declaration whose body is being parsed (0 outside a
    // body): an unindented line after it also ends the body's statements.
    int    methodHeaderLine_ = 0;
    bool   atBlankLineBoundary() const {
        return stopAtBlankLine_ && (current_.blankLineBefore
            || (methodHeaderLine_ > 0 && current_.column == 1 && current_.line > methodHeaderLine_));
    }
    // A call-form `name(` needs its `(` right after the name, as a keyword
    // needs its colon: `name (x)`, or a `(` on a later line (the next
    // statement after a method body ending in `^ name`), is not a call.
    bool   callParenFollows(const Token& name) {
        const Token& next = lexer_.peek();
        return next.kind == TokenKind::LParen && next.line == name.line
            && next.column == name.column + static_cast<int>(name.text.size());
    }
    struct NestedExpressionScope {
        Parser& p; bool saved;
        explicit NestedExpressionScope(Parser& parser) : p(parser), saved(parser.stopAtBlankLine_) { p.stopAtBlankLine_ = false; }
        ~NestedExpressionScope() { p.stopAtBlankLine_ = saved; }
    };

    // grammar entry points (added in later tasks)
    ast::NodePtr parseTopForm();
    bool atDeclarationStart();
    void parseTopTemporaries(ast::Node& mod);
    ast::NodePtr parseStatement();
    ast::NodePtr parseExpression();
    ast::NodePtr parseAssignmentRHS(ast::NodePtr target);
    ast::NodePtr parseKeywordSend();
    ast::NodePtr parseBinarySend();
    ast::NodePtr parseUnarySend();
    ast::NodePtr parsePrimary();
    ast::NodePtr parseBlock();
    // D16: parses one element of a `#( … )` literal array. Elements are
    // compile-time literals; a nested `#( … )` or a bare `( … )` group is
    // itself a nested literal array. `closeKind` is the bracket that closes
    // the current array (always RParen) — passed for recursion clarity.
    ast::NodePtr parseLiteralArray(int openLine, int openCol);
    ast::NodePtr parseLiteralArrayElement();
    ast::NodePtr parseByteArrayLiteral(int openLine, int openCol);
    ast::NodePtr parseClassDecl(Token classIdent, bool isValue);
    void checkBlankLineContinuation(const ast::Node* method);
    ast::NodePtr parseMethodDecl(Token classIdent, bool classSide);
    // Call-form support (protoCore-style positional + named args).
    // `selectorTok` is the Identifier that names the method; the `(` has
    // already been consumed when this helper is called. The receiver node
    // must be non-null. The boolean `implicitReceiver` records whether the
    // receiver was synthesised because the call was bare at primary position.
    ast::NodePtr parseCallSend(Token selectorTok, ast::NodePtr receiver,
                               bool implicitReceiver);
    ast::NodePtr parseCallMethodDecl(Token classIdent, bool classSide,
                                     Token methodNameTok);
    // Parse one expression value inside a call-form argument list — used for
    // positional arg values, named arg values, and default expressions. It
    // behaves like parseBinarySend but stops at top-level `,` and `=` so
    // those tokens keep their call-form roles (separator and named binding
    // respectively). Parenthesised sub-expressions are unaffected because
    // parsePrimary recurses through parseExpression, which sees `,`/`=` as
    // ordinary binary ops again.
    ast::NodePtr parseCallArgExpr();
};

} // namespace protoST
