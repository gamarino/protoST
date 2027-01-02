# protoST Language Reference

> **Status.** This is the authoritative reference for the protoST language —
> Track 6, slice 1 of the project roadmap (`docs/ROADMAP.md`). It describes
> the language as it is *intended* to behave. Where the present implementation
> deviates from that intent, [§14 Known deviations](#14-known-deviations)
> summarises the delta and defers to the live tracker `docs/STATUS.md` for the
> current state of each item. The examples in this document are run against
> the current build by `tests/docs/run_doc_snippets.py`.
>
> A second engineer, or a conformance-test author, should be able to read
> *only* this document and know how protoST is supposed to behave, without
> reading the implementation.
>
> Originally written at commit `27cfda2`, when Phases F1–F8 plus Track 1
> (non-local return, exceptions) and Track 2 (collections) were complete, and
> extended as later features landed. For the current test count and the state
> of each item, see `docs/STATUS.md`.

---

## Table of contents

1. [Overview](#1-overview)
2. [Lexical structure](#2-lexical-structure)
3. [Grammar](#3-grammar)
4. [The object model](#4-the-object-model)
5. [Messages and dispatch](#5-messages-and-dispatch)
6. [Blocks and closures](#6-blocks-and-closures)
7. [Non-local return](#7-non-local-return)
8. [Exceptions](#8-exceptions)
9. [Collections](#9-collections)
10. [Actors and futures](#10-actors-and-futures)
11. [Modules](#11-modules)
12. [Built-in classes and selectors](#12-built-in-classes-and-selectors)
13. [The CLI](#13-the-cli)
14. [Known deviations](#14-known-deviations)

---

## 1. Overview

protoST is a **Smalltalk-syntax, actor-native runtime built on protoCore**: a
demonstrator of that kernel and a base for digital twins. It is not a
Smalltalk-80 implementation and not a replacement for an image environment.
It is one of several language runtimes (protoPython, protoJS, protoScala,
protoClojure among them) that share the prototype-based kernel protoCore.

protoST's distinguishing contribution is a **first-class embedded actor
model**: any object can be promoted to an actor with `asActor`, message sends
to an actor are asynchronous and return `Future`s, and a cooperative scheduler
runs many lightweight actors on a worker pool. The intended application domain
is **digital twins** — collections of finite state machines representing
real-world entities, exchanging events.

### 1.1 Design stance

protoST follows Smalltalk-80 syntax and semantics "as closely as reasonable",
but **standard conformance is not the goal**: the goal is a coherent,
well-tested language that shows what protoCore makes possible.
Where a non-standard feature exhibits something the core makes possible,
protoST may add it. Consequently this reference describes protoST on its own
terms, noting where it follows or departs from Smalltalk-80.

Notable deliberate departures from Smalltalk-80:

- **No image / no persistence.** protoST is strictly file-based. There is no
  `ChangeSet`, no `become:`, no world snapshot.
- **A thin metaclass.** Class-side methods, class variables and
  class-instance variables exist, and `3 class class` answers
  `SmallInteger class`. `Behavior`, `Class` and `Metaclass` exist as named
  classes and carry the class protocol (§4.7, D52); there is no
  `ClassDescription`, and no method objects.
- **Prototype-based kernel.** A class is a prototype object; an instance is a
  child of that prototype. Inheritance is prototype-chain delegation.
- **Actors and futures are built in**, not a library.
- protoCore supports multiple parents; protoST exposes this through the
  `uses:` mixin clause (§4.11) — a class may inherit from several superclasses
  / mixins — and through `addBehavior:` (§4.12), which composes a behaviour
  into a class at runtime with no recompilation.

### 1.2 A first example

```smalltalk
"-- a class, an instance method, and a top-level expression --"
Object subclass: #Counter instanceVariableNames: 'value'.

Counter >> initialize
  value := 0.

Counter >> increment
  value := value + 1.

Counter >> value
  ^ value.

c := Counter new.     "new sends initialize, so value starts at 0"
c increment.
c increment.
c value.        "evaluates to 2 — the value of the whole program"
```

When run as a script, the program shows only what it prints (end it with
`c value displayNl.` to see `2`); `protost --print-last` also prints the value
of the **last top-level statement** after the program runs (§13).

---

## 2. Lexical structure

The lexer turns source text into a stream of tokens. Whitespace (spaces, tabs,
newlines) separates tokens and is otherwise insignificant.

### 2.1 Comments

A comment is text enclosed in **double quotes**:

```smalltalk
"this is a comment"
```

A comment may span multiple lines. A literal double-quote character inside a
comment is not supported (there is no escape); the comment ends at the first
closing `"`. Comments may appear anywhere whitespace may appear.

### 2.2 Identifiers

An identifier begins with a letter or `_` and continues with letters, digits,
or `_`:

```
identifier  ::=  (letter | '_') (letter | digit | '_')*
```

Identifiers are case-sensitive. By convention, class and global names are
capitalised; variables are lower-case. Three identifiers are **reserved
pseudo-variables**: `self`, `super`, `thisContext`. Three more are **literal
keywords**: `true`, `false`, `nil`.

### 2.3 Keyword tokens

An identifier **immediately followed by a colon** (no intervening whitespace)
is a *keyword token* — the building block of keyword messages:

```smalltalk
at:        put:        ifTrue:        instanceVariableNames:
```

The `:` is part of the token. `foo:` is a keyword token; `foo :` (with a
space) is the identifier `foo` followed by the colon token used for block
arguments. An identifier followed by `:=` is *not* a keyword token — it is an
identifier followed by the assignment operator.

### 2.4 Integer literals

An integer literal is a run of decimal digits:

```
42      0      1000000      16r1F      2r1010      1e10
```

A radix prefix `base r` gives the digits in another base (`16r1F` is 31,
`2r1010` is 10), and an exponent suffix `e` multiplies by a power of ten
(`1e10` is the integer 10000000000). There are no digit separators
(`1_000` is not a number).

> **Negative numeric literals.** A `-` immediately followed by a digit, in
> operand/primary position (start of stream, or after a binary operator,
> keyword, `(`, `[`, `^`, `:=`, `.`, `;` or `>>`), is the sign of a negative
> numeric literal: `-1` and `-3.14` are literals, and `#(-1 -2 -3)` is a
> three-element array. A `-` that immediately follows an operand (a literal,
> identifier or closing bracket) is still the binary minus operator, so
> `a - 5` and `3 - 5` remain subtraction sends.

An integer literal of any size is accepted. Small integers are represented
inline (tagged); larger values are a heap `LargeInteger` — the boundary is
transparent to the program.

### 2.5 Float literals

A float literal is digits, a `.`, and more digits. **Both sides of the `.` are
mandatory** — `3.14` is a float, but `3.` is the integer `3` followed by a
statement terminator, and `.5` is not a float.

```
3.14      0.0      100.5      1.0e16      2.5e-3
```

An exponent suffix `e` (optionally negative) scales the value by a power of
ten: `2.5e-3` is `0.0025`.

An integer mantissa with a negative exponent is a float literal too:
`25e-1` is `2.5` and `5e-324` a `Float` (with a non-negative exponent it stays
an integer, §2.4).

A float literal denotes the `Float` nearest to the decimal value written (IEEE
754 binary64, round to nearest, ties to even), over the whole range of the
type (STATUS D51):

- **Subnormals are literals.** `5e-324` is the smallest positive `Float`, and
  `2.225073858507201e-308` the largest subnormal.
- **Underflow rounds.** A literal smaller than half of `5e-324` is `0.0`
  (`-0.0` with a minus sign): `1e-400` is `0.0`, as in Pharo and Python.
- **Overflow is an error.** A literal whose nearest `Float` would be infinite
  (`1.0e309`, or `1.7976931348623159e308`) is a compile error, *float literal
  out of range*; `Float infinity` is the way to write that value.

`printString` of any finite `Float` is a float literal that reads back as the
same `Float`, bit for bit (`5e-324 printString` is `'5.0e-324'`).

### 2.6 Character literals

A character literal is `$` followed by exactly one character:

```
$a      $Z      $       $$
```

`$` followed by a space is the space character; `$$` is the dollar character.
A character literal is an instance of `Character` (§12.4).

### 2.7 String literals

A string literal is text enclosed in **single quotes**. A literal single quote
inside the string is written by doubling it:

```smalltalk
'hello'                 "the string: hello"
'it''s here'            "the string: it's here"
''                      "the empty string"
```

Strings may span multiple lines (a newline inside the quotes is part of the
string). There are no backslash escapes. An unterminated string is a lexical
error.

### 2.8 Symbol literals

A symbol literal is `#` followed by either an identifier-like name or an
operator. Symbols are interned (each distinct symbol value is a unique object).
A symbol of 6 bytes or fewer is represented exactly like the equal string,
so `#foo == 'foo'` is true and `#foo printString` is `'foo'`; longer symbols
are distinct objects (D35, see §14).

```smalltalk
#foo            "an identifier symbol"
#at:put:        "a keyword-selector symbol — the chain of name: segments"
#+              "a binary-operator symbol"
#with:with:     "a multi-keyword selector symbol"
```

The keyword form chains: `#` then `name`, then any number of `:name` segments.
A binary-operator symbol takes one or two characters from the operator
alphabet `+ - * / = ~ < > & | @ ,`.

### 2.9 Array-literal syntax

Two bracketed forms produce arrays, and a third produces a value
sequence:

- `#( ... )` — a **literal array**. Its elements are *compile-time literals
  only*: integers (including negative literals), floats, strings, characters,
  and symbols. A **bare identifier inside `#( ... )` is treated as a symbol**
  (e.g. `#(foo bar)` is an array of the symbols `#foo` and `#bar`). A nested
  `#( ... )` — and, per standard Smalltalk, a bare `( ... )` group — inside a
  literal array is itself a nested literal sub-array (`#(1 #(2 3) 4)` has three
  elements; `#(#(1 2) #(3 4))` has two).
- `{ ... }` — a **dynamic array**. Its elements are arbitrary expressions
  separated by `.`; each is evaluated at runtime when the literal is reached.
- `#{ ... }` — a **value literal** (0.20.0, deviation D78). Its elements are
  written and evaluated exactly as a brace's, and it answers a
  `ValueSequence` ([§9.11](#911-value-collections)): one immutable object,
  born without a mutable `Array` first. `#{ }` is the empty sequence. It
  nests (`#{ #{ 1 }. 2 }`) and its elements may be literal arrays, braces or
  any other expression; a brace element is still a mutable `Array`. Inside a
  literal array `#( ... )`, whose elements are compile-time literals, `#{` is
  a compile error. GNU Smalltalk spells binding literals `#{Name}`; protoST
  has no binding literals, and `#{` always opens a value literal.

```smalltalk
#(1 2 3)                 "literal array of three integers"
#($a 'str' #sym foo)     "char, string, symbol, and the symbol #foo"
{ 1 + 1. 2 * 2. x }      "dynamic array — elements computed at runtime"
{ }                      "the empty dynamic array"
#()                      "the empty literal array"
#{ 1 + 1. x }            "a ValueSequence — elements computed at runtime"
```

```smalltalk
#{ 1 + 1. 3 } class                                 "=> ValueSequence"
#{ 1 + 1. 3 } = (ValueSequence with: 2 with: 3)     "=> true"
#{ } isEmpty                                        "=> true"
[#{ 1 } at: 1 put: 2]
  on: ModificationForbidden
  do: [:e | e messageText]                          "=> 'a ValueSequence is a value: at:put: cannot change it; answer a new one with withAt:put:'"
```

The first two forms produce an `Array` (see [§9](#9-collections)), built
afresh on every evaluation. They differ in one way (0.20.0, deviation D76): **a literal
array is read-only**, as in Pharo. `#( ... )` answers an `Array` that refuses
every write: `at:put:`, `sort`, `sort:`, `replaceFrom:to:with:` and
`replaceFrom:to:with:startingAt:` signal `ModificationForbidden`
with the text `a literal Array is read-only: at:put: cannot change it; send
copy for a writable Array` (the selector varies: it names the message
sent), and nothing is written. `sort:` is refused before it compares
anything, so its block never runs. A nested literal is
read-only too. Every read, `class`, `=`, `hash`, printing and iteration are
those of any `Array`, and a literal creates no mutable object. `copy` (and
`collect:`, `select:`, `,`, `asArray`, `sorted`) answers a new, writable
`Array`; a brace `{ ... }` is writable from the start. An index out of range
is checked first: `#(1 2 3) at: 5 put: 9` signals `SubscriptOutOfBounds`, as
on any `Array`, not `ModificationForbidden`; nothing is written either way.

```smalltalk
#(1 2) = {1. 2}                                     "=> true"
#(3 1 2) sorted                                     "=> #(1 2 3)"
(#(1 2 3) copy at: 1 put: 9; yourself)              "=> #(9 2 3)"
[#(1 2 3) at: 1 put: 9]
  on: ModificationForbidden
  do: [:e | e messageText]                          "=> 'a literal Array is read-only: at:put: cannot change it; send copy for a writable Array'"
[#(1 2 3) at: 5 put: 9]
  on: SubscriptOutOfBounds
  do: [:e | e class]                                "=> SubscriptOutOfBounds"
```

### 2.10 Operators and punctuation

| Token | Meaning |
|-------|---------|
| `+ - * / = ~= < > <= >= & \| @ , ->` | binary operator selectors |
| `== ~~` | binary operators (identity / non-identity comparison) |
| `:=` | assignment |
| `^` | method return |
| `;` | cascade separator |
| `.` | statement terminator |
| `( )` | grouping |
| `[ ]` | block delimiters |
| `{ }` | dynamic-array delimiters |
| `#(` | literal-array opener |
| `#[` | byte-array opener |
| `#{` | value-literal opener (a `ValueSequence`, closed by `}`; 0.20.0, D78) |
| `\|` | block/method local-variable separator (also the binary operator) |
| `:` | block-argument prefix |
| `>>` | method-definition marker |

A binary operator is one or two characters drawn from the operator alphabet.
`->` produces an `Association` (see [§9.9](#99-association)). The token `\|`
is disambiguated by the parser: it is the locals separator at the start of a
block/method body and the binary operator elsewhere.

### 2.11 The `>>` method marker

`>>` is a distinct token used only in file-out method definitions:
`ClassName >> selector`. It is not a message selector.

---

## 3. Grammar

This section gives the concrete grammar of a `.st` program. The notation is
EBNF-like; `*` is zero-or-more, `?` is optional, `|` is alternation.

### 3.1 Top-level program

A `.st` file is a sequence of **top-level forms**:

```
program     ::=  topForm*
topForm     ::=  classDecl | methodDecl | statement '.'
```

Three top-level forms are recognised:

1. a **class declaration**,
2. a **method definition**,
3. a **top-level statement** terminated by `.`.

Top-level forms execute in source order when the module is loaded. Class
declarations and method definitions are themselves executed (they create the
class object and install the method); see [§4](#4-the-object-model).

### 3.2 Class declarations

```
classDecl  ::=  Identifier ('subclass:' | 'valueSubclass:') SymbolLit clause* '.'?
clause     ::=  'instanceVariableNames:' StringLit
             |  'classVariableNames:'    StringLit
             |  'uses:'                  Expression
             |  'derivedNames:'          StringLit      "valueSubclass: only"
             |  'constantNames:'         StringLit      "subclass: only"
             |  'writeOnceNames:'        StringLit      "subclass: only"
             |  'atomicNames:'           StringLit      "subclass: only"
             |  'package:' | 'category:' | 'poolDictionaries:' | 'tag:'   "ignored"
```

The leading `Identifier` is the **superclass** name; the symbol after
`subclass:` is the **new class name**. Clauses may come in any order, and
each may be left out. `instanceVariableNames:` takes a string of
space-separated instance-variable names. `constantNames:`, `writeOnceNames:`
and `atomicNames:` (0.17.0) declare instance variables with a modifier
([§4.13](#413-instance-variable-modifiers)). `valueSubclass:` declares a
**value class**, whose instances are fixed at birth, and `derivedNames:`
declares the fields its `initialize` computes
([§4.14](#414-value-classes)); a modifier clause on `valueSubclass:`, or
`derivedNames:` on `subclass:`, is a compile error. Pharo's `package:`,
`category:`, `poolDictionaries:` and `tag:` are accepted and ignored.

```smalltalk
Object subclass: #Point
  instanceVariableNames: 'x y'.

Object subclass: #Counter
  instanceVariableNames: 'value'
  classVariableNames: ''.
```

The trailing `.` is optional. `classVariableNames:` takes a string of
space-separated **class-variable names** — per-class shared storage,
initialised to `nil` at class-decl time and visible from every instance
(including instances of subclasses) via the same prototype-chain attribute
walk that resolves inst vars. The clause is honoured; an empty
`classVariableNames: ''` declares no names. Example:

```smalltalk
Object subclass: #Counter
  instanceVariableNames: 'value'
  classVariableNames: 'tally'.

Counter class >> initTally  tally := 0.
Counter class >> bump       tally := tally + 1.
Counter >> total            ^ tally.
Counter >> bumpFromInstance tally := tally + 1.

Counter initTally.
Counter bump.
Counter new bumpFromInstance.
Counter new total.          "=> 2"
```

A class variable is read and assigned from instance-side and class-side
methods alike, and the store always reaches the one shared slot on the class
that declares it.

**Class-instance variables** — one slot per class, not shared with
subclasses — are declared on the class side and used from class-side
methods:

```smalltalk
Object subclass: #Shape.
Shape class instanceVariableNames: 'count'.
Shape class >> noteOne   count := (count ifNil: [ 0 ]) + 1. ^ count.

Shape subclass: #Circle.
Shape noteOne.
Shape noteOne.        "=> 2"
Circle noteOne.       "=> 1"
```

Class-side methods do not see instance variables.

The optional `uses:` clause declares **multiple inheritance / mixins** — see
§4.11. It takes a collection of class objects (typically a `{ … }` dynamic
array) which become additional parents alongside the primary superclass.

`subclass:` is also an ordinary message understood by every class object, so a
class reached through an *expression* — for instance a class imported from a
module — can be subclassed too: `(lib Counter) subclass: #Fast`. The
`uses:` clause has the same expression-receiver form:
`(lib Counter) subclass: #Fast uses: { LoggingMixin }`.

### 3.3 Method definitions

```
methodDecl ::=  Identifier ('class')? '>>' selectorPattern localVars? statement*
selectorPattern ::=  Identifier                              "unary"
                  |  BinaryOp Identifier                     "binary"
                  |  ( Keyword Identifier )+                 "keyword"
                  |  Identifier '(' paramList ')'            "call-form"
paramList  ::=  (param (',' param)*)?
param      ::=  Identifier                                   "positional"
             |  Identifier '=' callValue                     "named with default"
localVars  ::=  '|' Identifier* '|'
```

A method definition names its class, the optional `class` marker for a
class-side method, the `>>` marker, the **selector pattern** (which fixes the
selector and the argument names), optional local variables, and the body
statements.

```smalltalk
Counter >> increment             "unary selector: increment"
  value := value + 1.

Point >> + aPoint                 "binary selector: +, one argument"
  ^ (x + aPoint x) @ (y + aPoint y).

Dictionary >> at: aKey put: aValue   "keyword selector: at:put:, two args"
  ...

Counter class >> startingAt: n    "class-side method"
  | c |
  c := self new.
  c setValue: n.
  ^ c.

Counter >> incr(by, factor = 1)   "call-form: 1 positional, 1 named-with-default"
  value := value + (by * factor).
  ^ value.
```

A **call-form** method declares positional parameters (no default) and
optional named parameters (each with a default expression). Defaults
evaluate at call time in the method's own scope — they may reference
earlier positional parameters and `self`. Positional parameters must come
first; named parameters are reordered alphabetically by the parser and
the corresponding default expressions stay paired with their key.

A call-form method is registered on the class under the **bare name** as
its attribute key (no colons), matching the protoCore method convention.
This is distinct from a `>> bar:` keyword method of the same root name,
so the two forms coexist freely. A class cannot however host both a
unary `>> bar` and a call `>> bar(...)`: both register under attribute
key `bar` and the second declaration overrides the first.

Outside parentheses, brackets and braces, a method body ends, whether or not
the last statement has a period (D33), at the first of:

- a **blank line**;
- the start of the next method declaration (`Name >> …`, `Name class >> …`);
- an **unindented line** (a token at column 1) after the body's first
  statement — method bodies are indented, top-level statements are not.

These rules apply where a statement is complete. A statement that still
needs its next part (after a binary operator, a keyword, `:=` or `^`)
continues across blank lines and unindented lines: `^ 3 +`, a blank line,
then `4` answers 7. A complete statement is not continued: `^ 3`, a blank
line, then an indented `+ 4`, is a compile error, and so is an indented
statement after a blank line. Inside parentheses, brackets and braces, blank
lines and indentation do not matter. Statements indented under a `^` stay in
the method as unreachable code; an unindented `^` right after a method body
is a compile error. A whole method may be written on one line:
`C >> m ^ 1. C new m.` defines `m` and then runs `C new m`.

So a method is written without blank lines between its statements, and
top-level code after a method starts at column 1. A method with no `^`
returns `self`.

Selectors and attribute names that begin with two underscores (`__isResumable`,
`__class_name__`, `__hashMix:`) are private to the runtime: the kernel and the
primitives use them, and the runtime may read the state behind them without a
send. Defining or overriding a method with such a selector is unsupported, and
its effect is unspecified. Override the public selector instead (for example
`isResumable`, not `__isResumable`; see §8.6).

### 3.4 Statements

```
statement  ::=  '^' expression          "return"
             |  Identifier ':=' expression   "assignment"
             |  expression
```

Statements within a block or method body are separated by `.`. A trailing `.`
after the last statement is optional.

### 3.5 Expressions and message precedence

An expression is a receiver followed by zero or more message sends. There are
three message forms, with **strict precedence** from tightest to loosest:

1. **Unary** — `receiver selector` — a bare identifier selector. Highest
   precedence; chains left-to-right.
2. **Binary** — `receiver op argument` — an operator selector with one
   argument. Lower than unary; chains left-to-right (no operator-specific
   precedence — `2 + 3 * 4` is `(2 + 3) * 4` = 20).
3. **Keyword** — `receiver kw1: arg1 kw2: arg2 ...` — the selector is the
   concatenation of the keyword parts (`kw1:kw2:`). Lowest precedence; a
   keyword message takes the whole expression as far as it can.

```smalltalk
3 factorial + 4 factorial          "= (3 factorial) + (4 factorial)"
2 + 3 * 4                          "= (2 + 3) * 4 = 20"
anArray at: i + 1 put: x size      "= anArray at: (i + 1) put: (x size)"
```

Parentheses `( ... )` override precedence and contain a full expression.

```
expression   ::=  keywordSend cascadeTail?
keywordSend  ::=  binarySend ( Keyword binarySend )*
binarySend   ::=  unarySend ( BinaryOp unarySend )*
unarySend    ::=  primary ( Identifier | callTail )*
callTail     ::=  Identifier '(' callArgs ')'
primary      ::=  literal | Identifier | 'self' | 'super' | 'thisContext'
               |  Identifier '(' callArgs ')'     "bare call-form (implicit self)"
               |  '(' expression ')' | block | arrayLit | dynArrayLit
callArgs     ::=  (callArg (',' callArg)*)?
callArg      ::=  Identifier '=' callValue        "named — name binds value"
               |  callValue                        "positional"
callValue    ::=  unarySend ( BinaryOp unarySend )*   "binary chain, no ',' / '='"
```

#### 3.5.1 Call-form messages — protoCore convention

In addition to the three native Smalltalk forms, protoST accepts a **call-
form** send that mirrors the protoCore method convention (name + positional
vector + named dict). It binds at unary precedence, so it composes cleanly
with binary and keyword sends:

```smalltalk
recv name(p1, p2, k1 = v1, k2 = v2)
```

Inside the parentheses, positional arguments come first, then **named
arguments** of the form `Identifier '=' value`. The argument list is
separated by commas. A bare `name(args)` at primary position desugars to
`self name(args)`. The `(` must follow the name with no space, on the same
line, as a keyword's colon does: `name (x)` is the unary send `name` followed
by a parenthesised expression, and a `(` starting the next statement is never
taken as arguments.

**Selector identity.** A call-form method is a *distinct attribute* from
a keyword method of the same name. A class may host both `>> bar(x)` and
`>> bar: x` and they are independent. The call-form method is stored on
the class under the **bare name** (no colons), matching the protoCore
convention. A single class cannot host both a unary `>> bar` and a call
`>> bar(...)`: both register under attribute key `bar` and the second
declaration overrides the first.

**Argument evaluation order.** Positional arguments evaluate in source
order. **Named arguments evaluate in alphabetical-key order**, not source
order. Side-effect-sensitive code should use explicit temps:

```smalltalk
| t1 t2 |
t1 := expensive1.
t2 := expensive2.
obj op(t1, alpha = t2)        "predictable evaluation order"
```

**Equality versus named binding.** Inside a call-form argument list, an
identifier immediately followed by `=` at the start of an argument is
the named-binding marker. To pass an equality test *as a positional
value*, parenthesise: `f((a = b))`.

```smalltalk
counter incr(2, factor = 3)              "positional + named override"
counter incr(1)                          "named defaults apply"
```

The call form is shaped for methods exported by other protoCore runtimes and
by modules written in C++: a call-form send whose selector names a protoCore
method (`proto::ProtoMethod`) calls it with the receiver as `self`, the
positional arguments and the named ones (`geo circleArea(2)`; see
[`INTEROP.md`](INTEROP.md) §3.5). An error it raises is signalled as described
in §8.7.

### 3.6 Assignment

```smalltalk
name := expression
```

Assignment binds `name` to the value of `expression`. The target may be a
method/block temporary, a method argument, an instance variable of the current
method's class, or (at the top level of a file) an implicit top-level local
([§4.9](#49-globals)); at the REPL prompt it is a global. An assignment is itself an
expression whose value is the assigned value, so `a := b := 0` is legal.

### 3.7 Return

`^ expression` returns `expression` from the **enclosing method** — not merely
from the block it textually appears in. See [§7](#7-non-local-return). At
module top level, `^ expression` returns from the module.

### 3.8 Blocks

```
block      ::=  '[' blockArgs? localVars? statement* ']'
blockArgs  ::=  ( ':' Identifier )+ '|'
```

A block is a literal closure. It may declare arguments (`:name`, terminated
by `|`) and locals (`| name ... |`). The body is statements separated by `.`.
A block's value, when evaluated, is the value of its last statement (or `nil`
if empty).

```smalltalk
[ 42 ]                       "a zero-argument block"
[ :x | x + 1 ]               "one argument"
[ :a :b | a + b ]            "two arguments"
[ :x | | t | t := x * x. t ] "an argument and a local"
[ ]                          "empty block — evaluates to nil"
```

See [§6](#6-blocks-and-closures).

### 3.9 Cascades

A **cascade** sends several messages to the *same receiver*. After the first
message, each `;` introduces another message sent to the same receiver as the
first message:

```smalltalk
coll add: 1; add: 2; add: 3
```

Here `add: 1`, `add: 2`, and `add: 3` are all sent to `coll`. The value of a
cascade is the value of the **last** message in it. The receiver of the
cascade is the receiver of the first message (so `OrderedCollection new add: 1;
add: 2; yourself` cascades onto the new collection).

### 3.10 `thisContext`

`thisContext` is a reserved pseudo-variable that parses to its own node kind.
The reflective context protocol is not part of this slice; treat `thisContext`
as reserved but not yet meaningful.

---

## 4. The object model

### 4.1 Everything is an object

Every value in protoST is an object: integers, floats, characters, strings,
symbols, booleans, `nil`, blocks, collections, exceptions, futures, actors,
classes, and user instances. Every object responds to messages.

### 4.2 Prototypes, classes, and instances

protoST's object model is **prototype-based** (inherited from protoCore). A
class is an ordinary object acting as a Lieberman-style prototype. An instance
is a *child* of its class prototype: it delegates any attribute or method it
does not define itself to the prototype.

The built-in class hierarchy, bootstrapped at runtime start:

```
Object
  Number
    Integer
      SmallInteger
      LargeInteger
    Float
    Fraction
  Character
  Boolean               (the class of true and false)
  String
    Symbol
  BlockClosure          (also reachable as Block)
  UndefinedObject       (the class of nil)
  Actor
  Future
  Atom
  ScopedValue           (a binding for the extent of a block, §8.8)
  Exception             (see §8.1 for its subclasses)
  Collection
    SequenceableCollection
      Array
      OrderedCollection
        SortedCollection
      Interval
    HashedCollection
      Set
      Bag
      Dictionary
  Association
  Point, ReadStream, WriteStream, Message, Date, Time, Duration, Random
  Behavior              (the class protocol, §4.7)
    Class               (the root of the classes' metaclass chain)
    Metaclass           (the class of every metaclass)
```

There are no `True`, `False` or `Magnitude` classes: `true class` and
`false class` answer `Boolean`, and `Character` and `Number` descend directly
from `Object`.

User classes are children of `Object` (or of any other class) created with
`subclass:`.

### 4.3 Defining a class

```smalltalk
Object subclass: #Account
  instanceVariableNames: 'balance owner'.
```

This creates a new class object `Account`, a child of `Object`, and binds it
as a **global** under the name `Account`. Its instances carry two instance
variables, `balance` and `owner`. Executing the declaration is what creates
the class — class declarations are runtime forms.

### 4.4 Creating instances

A new instance is created by sending `new` to the class:

```smalltalk
a := Account new.
```

`new` returns a fresh, mutable child of the class prototype, with its
instance variables at `nil`, and sends it `initialize` before answering it,
as in Pharo: `Behavior>>new` is `self basicNew initialize`. `basicNew`
allocates without sending `initialize`. A class that defines no `initialize`
inherits an empty one. Built-in collection classes send `initialize` to
instances of user subclasses too (`OrderedCollection subclass: #Stack`, then
`Stack new` is a `Stack`).

`basicNew` makes the instance as a copy of the class's *instance template*,
an object kept on the class whose attribute shape already names every
instance variable the class declares or inherits, all unset; every instance
of a class therefore shares one parent link and one protoCore `ProtoShape`,
and assigning a declared variable replaces a value instead of growing the
object. The template is rebuilt when any class declares instance variables.
None of this is visible to a program: an unset variable reads as `nil`, and
reflection sees only the variables an instance has assigned.

`newChild` is the underlying prototype operation: it answers a fresh child of
the receiver and, like `basicNew`, does not send `initialize`. All three are
class-side messages (defined on `Behavior`, §4.7): an instance does not
understand them, so `Account new new` is a `MessageNotUnderstood`.

A value class (§4.14) is the exception: its values are made only by its
generated constructor (`Point x: 1 y: 2`). `new` (unless it is the
constructor, for a value class without non-derived fields), `new:`,
`basicNew`, `basicNew:` and `newChild` signal an `Error`, `Point is a value
class: make one with x:y:` (§4.14.2).

### 4.5 Instance variables

Instance variables are named in the class declaration. Within an instance-side
method, an instance-variable name used as an expression reads that variable;
used as an assignment target it writes it. Instance variables are private to
the instance and not directly visible from outside (access them through
accessor methods).

```smalltalk
Account >> balance
  ^ balance.

Account >> deposit: amount
  balance := balance + amount.
```

An instance variable that has never been assigned reads as `nil`.

The compiler resolves instance-variable names. In a method of a class whose
superclass it cannot see — a subclass of an imported class, a class built by
the `subclass:` message — they are resolved when the method is installed
instead ([§4.10](#410-extensible-classes-from-modules)).

**Runs of assignments are published together.** Each assignment to an
instance variable publishes a new version of the object (protoCore keeps
objects as immutable snapshots; a mutable object is a reference to its
current one). When a method assigns several instance variables in a row and
the values after the first can neither run code nor read a variable the run
has already assigned, the run is published as **one** version:

```smalltalk
Particle >> setX: ax y: ay
  x := ax. y := ay.          "one new version of self, not two"

Particle >> moveBy: d
  x := x + d. y := y + d.    "one version, while + stays on SmallIntegers"
```

The first value of a run may be any expression (it is computed before the run
starts); the later ones may be literals, `self`, temporaries, arguments,
captured variables, instance and class variables the run has not assigned yet,
and `+ - < <= > >= =` on such values. A message send, a global (which can be
undefined), a block, a nested assignment, or a read of a variable the run
already assigned ends the run, and up to 16 assignments form one run. The
program's meaning does not change: within the method the variables have the
same values at the same points, and a `+` that leaves the SmallInteger range
or meets another kind of number first publishes the assignments made so far,
so the method it sends sees them. What changes is what *another thread* can
observe: it sees all of a run or none of it, never some of its assignments
(10.6). Which assignments of a run survive if the thread is terminated in the
middle of it is indeterminate. Under the debugger (`protost -d`, the DAP
server) every assignment is published on its own, so stepping shows each one.
`PROTOST_IVAR_GROUPS=off` in the environment turns runs off. A method whose
instance variables are found when it is installed, not when it is compiled
(§4.10), publishes each assignment on its own (STATUS D57).

A run groups plain instance variables only. A store to a constant or a
write-once variable, and a read of a constant, end the run before it
([§4.13.6](#4136-runs-of-assignments)).

**Locals stay as they are.** Instance variables can be declared constant,
write-once or atomic ([§4.13](#413-instance-variable-modifiers)); method and
block temporaries and arguments cannot. A temporary stays an automatic,
rebindable variable, and an argument stays unassignable (`cannot assign to
the argument 'x'`). The reasons:

- A temporary belongs to one activation. No other thread can see it, so
  making it constant would buy no safety, only a second way to write the same
  code.
- The only way a temporary is shared is a block that captures it
  ([§6.3](#63-closures-variable-capture)). When such a block crosses threads
  (an actor message argument, a `thenDo:` callback, a block run by another
  actor), the captured variable is shared storage. A write to it replaces the
  whole reference: it is never torn, but it is ordered with nothing. Capture
  values, not variables, across threads, and hand results back through a
  `Future`.
- Modifiers are about *object* state, which outlives activations and is
  shared. That is where explicit state pays.

### 4.6 `self` and `super`

`self` is the receiver of the currently executing method. A self-send
(`self foo`) dispatches normally, starting the method lookup at the receiver's
prototype.

`super` is also the receiver, but a `super`-send starts method lookup at the
**superclass of the method's defining class** — not at the receiver's
prototype. This lets an override reuse the inherited behaviour:

```smalltalk
Object subclass: #Animal.
Animal >> describe ^ 'an animal'.

Animal subclass: #Dog.
Dog >> describe ^ (super describe) , ' that barks'.

d := Dog new.
d describe.        "evaluates to 'an animal that barks'"
```

`super` is only meaningful inside a method body. The defining class is
resolved by **object identity**, not by re-resolving its name through the
global namespace: a `super`-send walks the receiver's actual prototype chain
to find the class object that owns the running method, then continues at that
class's superclass. The class is recognised by its `__class_id__`, a
process-unique integer stamped on it and on the method's bytecode when the
method is installed, so two classes with the same name on one chain (an
imported class subclassed under its own name) stay distinct. This makes `super` correct even when the defining class is
not a top-level global — notably a class defined inside an imported module
(see [§4.10]).

When the defining class has **several parents** (a class assembled with
`uses:` mixins — see §4.11), `super` searches them in the documented
resolution order: the primary superclass subtree first, then each mixin
subtree in listed order. It binds to the first match. With a single parent
this is identical to the single-inheritance behaviour above.

### 4.7 Class-side methods

A method defined with the `class` marker — `ClassName class >> selector` — is
a **class-side method**, intended to be reachable from the class object itself
(e.g. for custom constructors) but not from its instances.

```smalltalk
Counter class >> startingAt: n
  | c |
  c := self new.
  c setValue: n.
  ^ c.
```

Class-side and instance-side protocols are disjoint, in both directions, as
in Pharo (STATUS D52). Every class has a **metaclass**, `ClassName class`, an
object of its own that holds the class-side methods. A message sent to a class
is looked up on the metaclass chain only:

```
Foo class -> Super class -> ... -> Object class -> Class -> Behavior -> Object
```

and a message sent to an instance on the class chain only (`Foo -> Super ->
... -> Object`). So an instance sending a class-side selector, and a class
sending one of its instances' selectors (`Foo greet`, `Array at: 1`,
`#(1 2) new: 3`), both get a `MessageNotUnderstood`. One selector may name a
method on each side (`Foo >> name` and `Foo class >> name` are two methods),
and redefining one side leaves the other alone. Class-side methods are
inherited along the metaclass chain; `super` in a class-side method starts at
the superclass's metaclass.

The class protocol every class answers (`new`, `basicNew`, `newChild`,
`subclass:...`, `name`, `superclass`, `selectors`, `canUnderstand:`,
`instVarNames`, `inheritsFrom:`, `includesSelector:`, ...) is defined on
`Behavior`; `Class` (the metaclass chain's root for classes) and `Metaclass`
(the class of every metaclass) descend from it. `canUnderstand:` describes the
receiver's instances: `Array canUnderstand: #at:put:` is true,
`Array class canUnderstand: #at:put:` false. `respondsTo:` describes the
receiver itself. Reflection follows Pharo: `Foo class class == Metaclass`,
`Foo class superclass == Super class`, `Object class superclass == Class`,
`Class superclass == Behavior`, `Foo class printString` is `'Foo class'`.

The metaclass protocol: `Foo class isMeta` is true (`Foo isMeta` false),
`Foo class soleInstance` and `Foo class instanceClass` answer `Foo`, and
`Foo lookupSelector: #sel` answers the class or metaclass on `Foo`'s chain
that holds the method for `sel`, or `nil` (Pharo answers the CompiledMethod;
protoST has no method objects, STATUS D52). A metaclass has one instance, its
class: `Metaclass new` and `Foo class new` signal an `Error`; classes and
their metaclasses are made by `subclass:`. `Behavior new` and `Class new`
signal an `Error` too: Pharo's `Class new` makes an anonymous class, and
protoST has none (a class is known by its name). `Foo copy` is a class with a
metaclass of its own (a copy of `Foo class`), so a class-side method added
to the copy does not reach `Foo`.

Class-side methods do not see instance variables. They read and assign class
variables and class-instance variables (§3.2).

### 4.8 `printString`

Every object responds to `printString`, which returns a human-readable
`String`. As in Pharo, `printString` is built on `printOn: aStream`, and the
default `Object>>printOn:` writes:

- for a class object, the bare class name (`Counter`);
- for an instance, `a ClassName`, or `an ClassName` when the class name
  starts with a vowel (`a Counter`, `an Account`).

Built-in values print as Smalltalk literals: the `printString` of the string
`abc` is the five characters `'abc'`, quotes included; `#(1 $a 'b')` prints as
`#(1 $a 'b')`, `3 / 4` as `(3/4)`, and other collections with their elements
(`an OrderedCollection(1 2)`).

A class customises its printed form by overriding `printOn:` (preferred) or
`printString`; either one is used by `printNl`, `displayNl`, collection
printing and the CLI. `printNl` writes `printString` followed by a newline and
answers the receiver. `displayString` / `displayNl` are the same except that
a String or Symbol is shown without quotes.

### 4.9 Globals

The global namespace holds every class name, every name bound with
`Smalltalk at:put:`, and, in the REPL, every name assigned at the prompt
([§13.1](#131-the-repl)). A free identifier in an expression that
is not a local, argument, or instance variable resolves as a global. A failed
global lookup is a runtime error (`undefined global: X`).

An assignment at the top level of a script file or a module does not create a
global. It creates an implicit top-level local, which the rest of that file's
top level and the blocks written there see. Methods, other modules and
`Smalltalk at:` do not see it. When the name is already a global, the local
shadows it for the rest of the file's top level, and the global keeps its
value.

### 4.10 Extensible classes from modules

`subclass:` is not only the textual class-declaration form ([§3.2]) — it is
also a **runtime message** understood by every class object. This lets a
program import a class from a module, subclass it locally, override its
methods, and call `super` in an override to reuse the module's original
implementation:

```smalltalk
json := Import from: 'json'.

"Subclass an imported class. The receiver is an expression (the module
 attribute `json JSON`), so the message form of `subclass:` applies."
json JSON subclass: #TaggedJSON instanceVariableNames: ''.

"Override a class-side method; `super` reaches the imported JSON's."
TaggedJSON class >> stringify: anObject
  ^ 'json:' , (super stringify: anObject).

TaggedJSON stringify: #(1 2).          "=> 'json:[1,2]'"
(TaggedJSON parse: '[1, 2]') size.     "=> 2 — parse: is inherited unchanged"
```

`examples/modules/02_subclass_imported.st` does the same with instance-side
methods: it subclasses the `Rectangle` of `examples/modules/_geometry.st` and
calls `super area`. A module name is resolved against the current directory
(then `$STPATH`, the active venv and `lib/`), not against the directory of the
importing file, so run that example from `examples/modules/`.

How it works:

- **`subclass:` / `subclass:instanceVariableNames:`** sent to any class object
  return a fresh prototype child of that class, stamped with the new class
  name and bound as a global under that name (so a following
  `NewClass >> selector` method definition resolves it). The new class's
  parent is the receiver — *the actual class object*, even when it lives in
  another module — so method lookup, instance-variable access, and `super`
  all traverse the real prototype chain by identity.
- **Overriding** is ordinary: a `NewClass >> selector` method shadows the
  inherited one for instances of `NewClass`.
- **`super`** in an override resolves the defining class by walking the
  receiver's prototype chain (see [§4.6]); the next class searched is that
  class's superclass — the imported module class — so the module's
  implementation runs. This holds across any depth of chain (a subclass of a
  subclass of a module class) and regardless of module boundaries.
- Instances of the subclass are instances of the subclass (their
  `printString` reports the subclass name) and still inherit every other
  method of the imported class.

> The textual form `Identifier subclass: #Name …` ([§3.2]) is unchanged; it is
> simply the special case where the superclass is named by a bare identifier.
> When the superclass is reached through an expression — a module attribute, a
> block result, an array element — the message form above applies.

**Inherited variables of a class the compiler cannot see.** A script is
compiled whole before its first statement runs, so when a method is compiled
the modules the script imports have not been loaded: the compiler does not
know the imported classes, nor a class built by the `subclass:` message.
Instance and class variables are names the compiler resolves (§4.5), so a
method of such a class resolves them when it is **installed** instead — when
its definition runs, in source order, after the `Import from:` and the class
declaration before it:

```smalltalk
m := Import from: '_lib'.              "declares Base, instanceVariableNames: 'secret'"
Base subclass: #Kid instanceVariableNames: 'own'.

Kid >> peek
  ^ secret + own.                      "secret: Base's instance variable"

Base >> doubled                        "an extension of the imported class"
  ^ secret * 2.
```

This applies to a method whose class's chain — its superclasses and its
`uses:` mixins — reaches a class the compiler has not seen: a subclass of an
imported class, a class built by the message form (`(m Base) subclass: #Kid
instanceVariableNames: 'own'`), a class whose `uses:` clause is not a literal
list of class names, and a method added to an imported class. In its methods
a name that is not an argument, a temporary or a variable the compiler knows
is looked up, when the method is installed, among the instance variables (for
a class-side method, the class-instance variables) and then the class
variables that the class and its ancestors declare, whatever its spelling
(`secret`, `_x`, `Y`), and the method reads and writes it as if the compiler
had known it, with one difference: a run of assignments to such variables is
not published as one version (§4.5; STATUS D57). A read of a name the class
does not declare that does not start with a lowercase letter is a global, as
in any method. Any other name the class does not declare signals `Error`
(`undeclared variable 'zork' in Kid (line 9)`) and the method is not
installed; so does an argument or temporary that
reuses the name of an inherited instance variable. These are the compiler's
own errors, reported at a different time: when the definition runs rather
than before the script starts, so the statements before it have run. A method
whose class's chain is fully known — declared in the same file, in the kernel
or in a module already loaded — is checked by the compiler as before. In the
REPL, which compiles each input after the previous ones ran, a name that is
not a variable of the class reads the session global of that name, as other
REPL code does.

The `subclass:instanceVariableNames:` message records the names it is given,
as the declaration does (`Kid instVarNames`), and a class may not redeclare
an instance variable it inherits: the declaration signals `Error` (`instance
variable 'secret' of Kid is already defined in its superclass Base`) when the
superclass is one the compiler could not check.

### 4.11 Multiple inheritance and mixins (`uses:`)

A class may be defined with **several superclasses / mixins**. A *mixin* is not
a separate kind of entity — it is just a class. "Mixing in" means adding that
class as an additional parent. The `uses:` clause of a class declaration takes
a collection of class objects (typically a `{ … }` dynamic array) to add as
extra parents, alongside the primary superclass:

```smalltalk
Object subclass: #Comparable.
Comparable >> > other  ^ (self compareTo: other) > 0.
Comparable >> < other  ^ (self compareTo: other) < 0.

Object subclass: #Printable.
Printable >> describe  ^ 'a ', self typeName.

Object subclass: #Money
  instanceVariableNames: 'cents'
  uses: { Comparable. Printable }.

Money >> compareTo: other  ^ cents - other cents.
Money >> typeName         ^ 'Money'.
Money >> cents            ^ cents.
Money >> cents: n         cents := n.

"A Money now understands >, < (from Comparable) and describe (from Printable)."
a := Money new cents: 500.
b := Money new cents: 250.
a > b.                    "=> true"
a describe.               "=> 'a Money'"
```

`uses:` is also available in the message form, so the primary superclass may
be an expression — including a class imported from a module:
`(lib Counter) subclass: #Fast uses: { LoggingMixin }`. The two forms
`subclass:uses:` and `subclass:instanceVariableNames:uses:` are ordinary
messages on every class object.

**Resolution order.** Method and attribute lookup walks the parents
**depth-first, left-to-right**: the primary superclass subtree first, then each
`uses:` mixin subtree in the order listed. A selector reachable through two
parents (the *diamond* case) resolves to the **first** in this order; shared
ancestors are visited once. `super` from a method of a multiply-inheriting
class searches this same order, starting after the method's defining class.

**Type tests count mixins.** A mixin is a parent class, so it is part of
the type: `isKindOf: aClass` is true when aClass is the receiver's class or
any of its ancestors, superclasses and `uses:` / `addBehavior:` mixins alike,
and `aClass inheritsFrom: anotherClass` asks the same of a class. This is the
ancestor set method lookup walks and `on: aClass do:` selects an exception by
(§8), so a handler for a mixin catches what `isKindOf:` says is one.
`isKindOf:` is a primitive over the receiver's real class: a method `class`
that answers another class does not change it, as in Pharo, where `class`
is a bytecode no method overrides (0.10.0; until then a `class` override
was used).
`allSuperclasses` lists the primary superclass chain only. Pharo's traits
are not classes and do not count for `isKindOf:`; protoST's mixins are
classes, as in languages with multiple inheritance (Python's `isinstance`).

**Instance variables.** Each parent may declare its own instance variables;
they combine as the union. A mixin declaring `instanceVariableNames:` works as
a parent: the mixin's own methods read and write its instance variables on an
instance of the using class (instance variables are resolved by name on
`self`, walking the prototype chain), and a method written on the using class
may name them too: they are the same slots.

> A class assembled with `uses:` has its full parent chain baked in at
> definition time, before any instance exists. Composing a *further*
> behaviour into a class *after* it is defined is the on-the-fly capability
> of §4.12.

### 4.12 On-the-fly behaviour composition (`addBehavior:`)

A behaviour can be composed into a class **at runtime**, with no
recompilation. A *behaviour* is just a mixin — an ordinary class carrying
methods. `addBehavior:` adds it as a further parent of the class:

```smalltalk
Object subclass: #Greeter.
Object subclass: #Loud.
Loud >> shout  ^ 'HEY!'.

Greeter addBehavior: Loud.
Greeter new shout.          "=> 'HEY!' — Greeter gained Loud's behaviour at runtime"
```

After `addBehavior:`, the class object **and every instance created from it
afterwards** respond to the mixin's methods. The class keeps all of its own
methods, its instance variables, and its `super` path; the mixin is searched
**after** the class's existing superclass / `uses:` subtrees, consistent with
the [§4.11] resolution order. `addBehavior:` composes freely with `uses:` — a
class defined with mixins can be given still more behaviour later — and may be
called more than once.

`addParent:` is a lower-level alias of `addBehavior:` — the same operation
named after the underlying prototype mechanism.

This is the most direct demonstration of what the prototype kernel allows: a
class's behaviour assembled incrementally at runtime from independent mixins.

> **Future instances only.** `addBehavior:` affects the class object and every
> instance created *after* the call. An instance created *before* the call
> does **not** gain the new behaviour — it keeps the parent chain it was
> constructed with. This is a deliberate, documented limitation
> (`STATUS.md` D21): protoCore captures an object's parent chain at
> construction and the object never re-reads it, so a class can only present a
> new chain to *future* instances. `addBehavior:` rebuilds the class and
> rebinds its name, so a pre-existing instance keeps the old class entirely:
> it also misses methods installed or redefined with `>>` after the call, and
> it is not `isKindOf:` the rebuilt class. (Before any `addBehavior:`, methods
> installed with `>>` *are* seen by existing instances.)
> Lifting this to "all instances" would require protoCore to make a
> constructed object observe later parent mutations of its prototype, which it
> deliberately does not do.

`removeBehavior:` is **not provided**: protoCore's parent API offers no clean
removal of a parent baked into a frozen base chain, so it is out of scope for
this release.

### 4.13 Instance-variable modifiers

*(0.17.0.)* An instance variable can be declared with a **modifier** that
states how it may change. The runtime enforces it on every write path, so a
mistake is an error at the point it is made, never a value that travels on.

<!-- snippet-group: modifiers -->
```smalltalk
Object subclass: #Account
  instanceVariableNames: 'history'
  constantNames: 'number owner'
  writeOnceNames: 'oid'
  atomicNames: 'balance'.
```

| Modifier | `:=` in methods | Allowed writes | Read |
|---|---|---|---|
| plain | anywhere | any | plain |
| `constant` | only in `initialize`, outside closures | at most once, and set (not nil) by the end of construction | **checked**: reading it while unset signals `UnsetConstantError` (§4.13.2) |
| `writeOnce` | anywhere | at most once, by CAS from nil; a later or losing write is silent when its value is `=` to the installed one, and signals `ModificationForbidden` otherwise | plain |
| `atomic` | **never** (compile error) | `update:with:`, `compareAndSet:from:to:` | plain |

Every read is a read of the current snapshot. A protoCore attribute read is
one pointer, so it is never torn. A constant's read adds one nil test; no
other read changes.

#### 4.13.1 Declaration

- Each clause declares instance variables with a modifier;
  `instanceVariableNames:` declares **plain** variables, as before. Each
  clause may be left out, and the clauses may be written in any order.
- A name appears in one clause only. A repeat is the compile error
  `instance variable 'x' is declared twice in Account`.
- **Order.** `instVarNames` and `allInstVarNames` answer the names in source
  order: clause by clause as written, and names in order within each clause.
  `instVarAt:` indexes that order.
- **Message form.**
  `subclass:instanceVariableNames:constantNames:writeOnceNames:atomicNames:`,
  each argument a String (`''` for none), declares the same class from an
  expression receiver (§4.10). It is the one message selector with
  modifiers: mixins and modifiers together in the message form go through
  `addBehavior:` after the declaration.
- **Modifiers are inherited.** A subclass cannot redeclare an inherited
  variable. Two parents (`uses:`, `addBehavior:`) that declare one name with
  different modifiers signal an `Error`:
  `instance variable 'id' is constant in Keyed and atomic in Shared`.
  Re-running a class declaration (in the REPL, or in one program) that changes
  the modifier of an existing variable signals an `Error`:
  `Account is already declared with 'balance' atomic; a class keeps the
  modifiers it was declared with`.
  A redeclaration that brings back a variable an earlier one dropped, with
  another modifier, keeps the class's methods. Each method of the class or of
  a class that inherits it, if it uses that variable, must still fit. A method
  that assigns it breaks M1, M2 or M4, as a method installed late does; a
  method compiled for the old modifier does not fit either. Either one refuses
  the redeclaration with an `Error`, and the class keeps its previous
  declaration:
  `Foo >> initialize was compiled when 'a' was plain and does not fit 'a'
  constant: redefine it first, then declare Foo again`. A script file
  refuses the same program at compile time. The same rule applies from
  above: a declaration, or an `addBehavior:`, that gives a class a constant,
  write-once or atomic variable is refused while a superclass or mixin that
  does not see that declaration holds a method compiled when it declared the
  name itself (`Foo >> seta: was compiled when 'a' was plain: redefine it
  first, then declare Bar again`).
- **Reflection.** `Behavior >> instVarModifierOf:` answers `#plain`,
  `#constant`, `#writeOnce` or `#atomic`, and signals an `Error` for an
  undeclared name (`Account has no instance variable 'zork'`).

<!-- snippet-group: modifiers -->
```smalltalk
Account instVarNames.                                  "=> #('history' 'number' 'owner' 'oid' 'balance')"
(Account instVarModifierOf: #balance) == #atomic.     "=> true"
(Account instVarModifierOf: #history) == #plain.      "=> true"
```

Modifiers apply to instance variables only. Class variables and
class-instance variables take none.

#### 4.13.2 `constant`: assigned only during construction

**Where it may be assigned.** `:=` to a constant compiles only in the body of
an instance-side `initialize`, and in the blocks the compiler inlines there
(`ifTrue:`, `whileTrue:`, `and:` ...). Anywhere else it is a compile error,
also for a method installed later (§4.10), where the same text is reported
when the method is installed:

- outside `initialize`: `cannot assign to the constant 'owner' of Account
  outside initialize (line N)`;
- in a real closure inside `initialize`: `cannot assign to the constant
  'number' of Account inside a block: the block may run after construction
  (line N)`.

**The generated constructor.** A class with constants, own or inherited,
answers a class-side keyword constructor over them, inherited first:
`Account number:owner:`. It:

1. allocates the instance (`basicNew`);
2. writes the given constants in one write group on the fresh, still
   unpublished object, never writing `nil`;
3. sends `initialize`;
4. runs the end-of-construction check below, and answers the instance.

So `initialize` can read the constants the constructor was given. The
constructor cannot be redefined: a class-side method with its selector is
the compile error `number:owner: is the generated constructor of Account and
cannot be redefined; give your constructor another name`. A constructor of
another name can call it. `new` stays available; then `initialize` must set
the constants.

**`new` on a class with constants checks them.** The class inherits a
generated `new`, placed just above its own class side, that runs `super new`
(so `basicNew`, `initialize`, and any `new` an ancestor defines, such as
`SortedCollection`'s) and then the end-of-construction check. It is not one of
the class's methods: `Account class selectors` does not list it and
`Account class superclass` is still `Object class`. A class-side `new` of your
own overrides it like any inherited method. One that calls `super new` gets the
check; one written `^ self basicNew initialize` (the Pharo idiom) does not, and
a constant it leaves unset surfaces at its first read. A subclass inherits
whichever `new` its superclass answers; a subclass that declares constants of
its own is checked by its own generated `new`, which runs the inherited `new`
as its `super new`.

<!-- snippet-group: modifiers -->
```smalltalk
Account >> initialize
  history := OrderedCollection new.
  self compareAndSet: #balance from: nil to: 0.

Account >> number  ^ number.
Account >> owner   ^ owner.
Account >> balance ^ balance.

| acct |
acct := Account number: 7 owner: 'ada'.
acct owner.                                            "=> 'ada'"
acct balance.                                          "=> 0"
```

A subclass inherits the constructor and, when it declares constants of its
own, gets a longer one, the inherited constants first:

<!-- snippet-group: modifiers -->
```smalltalk
Account subclass: #Savings constantNames: 'rate'.
Savings >> rate  ^ rate.

(Savings number: 8 owner: 'bo' rate: 3) rate.          "=> 3"
```

**At run time a constant is set at most once.** The store is a
compare-and-swap from unset. A store that finds the constant set signals
`ModificationForbidden` and writes nothing, so a second `initialize` that
assigns a constant fails, and so does a racing write. Storing `nil` into an
unset constant succeeds and changes nothing.

**Set by the end of construction.** When `initialize` returns inside `new`
or inside the generated constructor, every constant of the class, own and
inherited, must be set. The first one that is unset signals an `Error`, and
the construction answers nothing. `nil` counts as unset, so a constant cannot
be "set to nil": a field that is optional is write-once or plain.

<!-- snippet-group: modifiers -->
```smalltalk
[Account new]
  on: Error
  do: [:e | e messageText].   "=> 'the constant ''number'' of an Account is not set at the end of construction (new)'"
```

- The check runs only for a class that has constants, and costs nothing
  anywhere else: `new` on a class without constants is the 0.16.1 method,
  with no test and no extra send. The class with constants carries the cost,
  in its generated `new` (benchmarks/reports/2026-11-23-release-0.17.0-const-read.md).
- A class-side `new` override that calls `super new` gets the check. One
  written `^ self basicNew initialize` (the Pharo idiom) does not.
- `basicNew` stays allowed and skips the check. It is the raw allocator that
  serializers and loaders use, filling constants by reflection afterwards.

**Reading an unset constant signals `UnsetConstantError`**
([§4.13.8](#4138-unsetconstanterror)) instead of answering nil. This covers
every object that left construction without the check: one made by
`basicNew` and filled partly or not at all, and one made by a `new` override
whose `initialize` forgot a constant. The mistake surfaces at the first read,
naming the constant.

<!-- snippet-group: modifiers -->
```smalltalk
[Account basicNew owner]
  on: UnsetConstantError
  do: [:e | e messageText].   "=> 'constant ''owner'' of an Account read before it was set'"
```

| Read path | Checks | Why |
|---|---|---|
| a compiled read in any method or block (`^ number`, `number + 1`), the class's own accessors included | yes | the compiler knows the variable is a constant and emits a checked read; plain reads keep their instruction |
| a read in a method installed late (§4.10) | yes | install-time resolution looks the modifier up and emits the same checked read |
| a read inside `initialize` before the constant is assigned | yes | `initialize` is code like any other; a constant given to the generated constructor is set before `initialize` runs, so it can be read there |
| `instVarAt:`, `instVarNamed:` | yes | reflection reads what a program reads |
| `instVarIsSet: #name` | no; it is the probe | answers whether the variable is set without reading it as a value (§4.13.7) |
| the private copy made by `shallowCopy`, `copy` and `deepCopy` | no | they move the attribute, unset included; the copy is checked when it is read |
| `inspect` | no | it prints `<unset constant>`; inspecting is not a program read |
| `compareAndSet:from:to:`, `update:with:` | not applicable | they refuse any constant (§4.13.5) |

What "constant" guarantees:

- an object answered by `new` or by the generated constructor has every
  constant set;
- no read of a constant ever answers nil, however the object was made;
- after construction, the value never changes;
- constants given to the generated constructor are visible from the
  instance's first moment, because they are written before `initialize`
  runs.

`initialize` can still let `self` escape, as before, and a thread that
receives it there may see a constant unset (and get `UnsetConstantError` at
its first read). Do not publish `self` from `initialize`.

**Subclasses of kernel classes.** `new` on a kernel class (`Object class >>
new`, and the `new` of `SortedCollection`, `WriteStream`, `Random` and `UUID`)
sends `initialize` once and runs the check, so a subclass whose `initialize`
sets its constants is made with `new`. The other kernel and library
constructors (`SortedCollection sortBlock:`, `WriteStream on:`,
`Random seed:`, the network constructors ...) do not send `initialize`, as in Pharo, where `initialize` belongs to
`new`; they only run the check. So a subclass with constants built through
one of them gets the end-of-construction error naming that constructor, and
**writes its own constructor**, which goes through the generated one:

```smalltalk
SortedCollection subclass: #Ranking instanceVariableNames: '' constantNames: 'title'.
Ranking >> title  ^ title.
Ranking class >> sortBlock: aBlock title: aString
  ^ (self title: aString) setSortBlock: aBlock.

[Ranking sortBlock: [:a :b | a > b]]
  on: Error
  do: [:e | e messageText].   "=> 'the constant ''title'' of a Ranking is not set at the end of construction (sortBlock:)'"
(Ranking sortBlock: [:a :b | a > b] title: 'top') title.          "=> 'top'"
```

A `Point` needs none of this: since 0.20.2 it is a value class (§4.14.9,
D84), whose fields are fixed at birth, and it has no setter. A point with a
label is a value subclass, made by its generated constructor, and a point is
"changed" by making another one, with `@` or a generated update:

```smalltalk
Point valueSubclass: #Pin instanceVariableNames: 'label'.

(Pin x: 1 y: 2 label: 'home') label.             "=> 'home'"
((Pin x: 1 y: 2 label: 'home') withX: 5) x.      "=> 5"
(3 @ 4) withY: 9.                                 "=> 3@9"
```

The same holds for inherited methods that build instances of the receiver's
class through such a constructor: `DateTime` arithmetic (through
`_fromLocal:zone:` and `utcFields:zoneName:`) and `MessagePackMap` decoding
(through `__fromAssociations:`) signal the error for a subclass with unset
constants, naming the private selector.

#### 4.13.3 `writeOnce`: a CAS from nil

`v := expr` on a write-once variable evaluates `expr`, then installs it
**only if `v` is unset** (nil), by one compare-and-swap.

- **A write that finds the variable set** (it lost a race, or came later) is
  judged by equality. When the installed value `w` and the written value are
  identical, or `w = value` answers `true`, the write is **silent**.
  Otherwise it signals `ModificationForbidden` (`the write-once variable
  'oid' of an Account already holds a different value; nothing was
  written`), and the variable keeps `w`. Like every `Error`, it is not
  resumable: `resume:` in its handler signals `IllegalResumeAttempt`.
- **The `=` used is the installed value's,** late-bound: `String`'s,
  `ByteArray`'s content `=`, or a class's own; for an object that does not
  define `=` it is identity. It runs on the writing thread, after the failed
  compare-and-swap, with no lock held. If `=` itself signals, that exception
  propagates and the variable keeps `w`; an `=` that answers something other
  than a Boolean signals `NonBooleanReceiver`.
- **The value of the assignment is the value the variable holds afterwards:**
  the written value when this write won, the equal winner's when it lost
  silently. So `^ oid := candidate` answers the one installed.
- **`nil` never replaces a value.** Assigning `nil` writes nothing and answers
  the current value.

<!-- snippet-group: modifiers -->
```smalltalk
Account >> oid     ^ oid.
Account >> oid: x  ^ oid := x.

| held |
held := Account number: 9 owner: 'cy'.
held oid: 'x-1'.                                       "=> 'x-1'"
held oid: 'x-1'.                                       "=> 'x-1'"
[held oid: 'y-2']
  on: ModificationForbidden
  do: [:e | e messageText].   "=> 'the write-once variable ''oid'' of an Account already holds a different value; nothing was written'"
held oid.                                              "=> 'x-1'"
```

`:=` states that every writer publishes the same fact, so an unequal value
is a bug the runtime reports. Racers that legitimately compute different
candidates (a random draw, a place chosen by each save) use
`compareAndSet: #oid from: nil to: candidate`, which never compares values:
it answers whether this write won, and every racer then reads the one
installed.

```smalltalk no-run
Account >> oid
  oid isNil ifTrue: [self compareAndSet: #oid from: nil to: self newOid].
  ^ oid.          "the first candidate wins; every racer answers it"
```

#### 4.13.4 `atomic`: `update:with:` and `compareAndSet:from:to:`

`:=` to an atomic variable is a compile error, in `initialize` too:
`cannot assign to the atomic variable 'balance' of Account: use update:with:
or compareAndSet:from:to: (line N)`. An atomic variable starts unset (nil);
`initialize` gives it a first value with `compareAndSet:from:to:`, as
`Account >> initialize` does above.

- **`anObject update: #name with: aBlock`** reads the variable's current
  value, evaluates `aBlock value: current`, and installs the result by
  compare-and-swap against the value read (identity). When another writer got
  there first, it starts again from the read. It answers the value installed.
- **`anObject compareAndSet: #name from: expected to: new`** installs `new`
  if the variable holds `expected` (identity; nil matches unset) and answers
  whether it did.

<!-- snippet-group: modifiers -->
```smalltalk
Account >> deposit: amount
  ^ self update: #balance with: [:old | old + amount].

Account >> withdraw: amount
  ^ self update: #balance with: [:old |
      old < amount ifTrue: [^ InvalidArgument signal: 'insufficient funds'].
      old - amount].

| till |
till := Account number: 10 owner: 'di'.
till deposit: 50.                                      "=> 50"
till deposit: 25.                                      "=> 75"
[till withdraw: 500] on: InvalidArgument do: [:e | e messageText].   "=> 'insufficient funds'"
till balance.                                          "=> 75"
till compareAndSet: #balance from: 75 to: 0.           "=> true"
till compareAndSet: #balance from: 75 to: 1.           "=> false"
```

- **The block must be pure:** no side effects, and no waits. It may run
  several times. A `wait` or `waitWithin:` evaluated while an `update:with:`
  block runs on that thread signals an `Error` (`wait inside an update:with:
  block: the block must be pure and may run several times`), whether the
  Future is pending or not. A wait there would block the worker, which then
  runs other actors' messages on top of it (§10.4); those could update the
  same variable, and the block would run and wait again, a livelock the
  deadlock detector cannot see.
- **Handlers count as part of the block.** An exception handler for an
  exception signalled inside the block runs on top of the block, so the block
  is still running: a `wait` in that handler signals the same error, and the
  handler is held to the same purity.
- **Leaving the block** by a non-local return (`^` in the block, as
  `withdraw:` above) or by an exception abandons the update: nothing is
  written.
- Both messages are understood by every object. The name must be a declared
  instance variable of the receiver, or they signal an `Error`: `an Account
  has no instance variable 'zork'`. Wrap them in domain methods
  (`deposit:`), as above.
- **ABA does not arise.** The comparison is between pointers to immutable
  snapshots, so an unchanged pointer means an unchanged value (§10.8).
- **No backoff and no bound.** The loop is lock-free: a failed
  compare-and-swap means another writer succeeded. A compare-and-swap that
  can never succeed, on an immutable receiver, signals
  `ModificationForbidden` instead of answering `false` or looping.
- A plain variable also accepts both messages. (`setInstVar:from:to:`, the
  name of `compareAndSet:from:to:` before 0.17.0, was removed in 0.20.0; a
  send is `MessageNotUnderstood`.)

An object with atomic variables can be shared between actors and threads
without a proxy, as an `Atom` can (§10.6): atomic, constant and write-once
variables stay consistent whatever path reaches them. `self update: #x with:
...` inside an actor's method is a direct call, with no lock and no mailbox.

#### 4.13.5 Which messages may write which variable

| Write path | plain | constant | writeOnce | atomic | value field (§4.14) |
|---|---|---|---|---|---|
| `:=` (compiled) | yes | `initialize` only, at most once | CAS from nil; a write that finds it set is silent if `=`, else `ModificationForbidden` | compile error | pre-birth `initialize` only; elsewhere a compile error |
| `update:with:` | yes | `ModificationForbidden` | `ModificationForbidden` | yes | `ModificationForbidden`, never `false` |
| `compareAndSet:from:to:` | yes | `ModificationForbidden` | only `from: nil`, answering whether it won (no equality check); otherwise `ModificationForbidden` | yes | `ModificationForbidden`, never `false` |
| `instVarNamed:put:` / `instVarAt:put:` | yes | only while unset, else `ModificationForbidden` | only while unset, else `ModificationForbidden` | `ModificationForbidden` | `ModificationForbidden` |

<!-- snippet-group: modifiers -->
```smalltalk
[till update: #owner with: [:o | o]]
  on: ModificationForbidden
  do: [:e | e messageText].   "=> 'update:with: cannot write the constant ''owner'' of an Account; assign it in initialize'"
[till instVarNamed: 'balance' put: 3]
  on: ModificationForbidden
  do: [:e | e messageText].   "=> 'instVarNamed:put: cannot write the atomic variable ''balance'' of an Account: use update:with: or compareAndSet:from:to:'"
```

Only `:=` on a write-once variable compares values, because only `:=`
states that every writer publishes the same fact. The CAS messages answer
`true` or `false`, or the installed value: their loser adopts or retries. A
reflective write never *replaces* a value, even with an equal one:
reflection is not a publication protocol. Unset constants and write-once
variables accept reflection, so that serializers, `deepCopy` and loaders can
fill them; a constant filled by reflection after `basicNew` is the caller's
responsibility, and a forgotten one signals `UnsetConstantError` at its first
read. `copy`, `shallowCopy` and `deepCopy` copy every variable, an unset
constant staying unset. `deepCopy` builds its copy in one write group and,
as in Pharo, does not send `shallowCopy`, so an override of `shallowCopy` is
not used by `deepCopy`.

#### 4.13.6 Runs of assignments

A run of assignments (§4.5) groups only **plain** variable stores. A constant
or write-once store is a compare-and-swap, its own publication, so it ends
the run before it, like a message send; a read of a constant ends it too,
because the read can signal. Atomic variables are never assigned. The
generated constructor writes its constants in one group. A run is about
**visibility**, not invariants: readers see all of a run or none of it, but
two threads running `x := x + 1. y := y + 1` on one object can still lose an
update. For an invariant over several fields, see §10.9.

#### 4.13.7 `instVarIsSet:`: asking whether a variable is set

`anObject instVarIsSet: #name` answers `true` or `false`. It never reads the
variable as a value and never signals for a declared name. It is the way to
ask whether a constant has been set, for loaders, serializers, tools and
`initialize` ("is it set yet?"), instead of reading the constant and catching
`UnsetConstantError`.

| Kind of variable | `true` when | Notes |
|---|---|---|
| plain | it holds a non-nil value | an assigned `nil` answers `false`, like a never-assigned variable |
| constant | it holds a value | the one kind where it answers something a read cannot: a read of an unset constant signals, `instVarIsSet:` answers `false` |
| writeOnce | it holds a value | once `true`, it stays `true` |
| atomic | it holds a non-nil value | a snapshot answer: another thread may change it right after |

- The name is a `Symbol` or a `String`, matched against the receiver's own
  declared instance variables, inherited and mixin ones included (for a class
  object, its class-instance variables), as `instVarNamed:` matches them. It
  tests the receiver's own attribute only.
- A name the receiver does not declare, or an argument that is not a `String`
  or a `Symbol`, signals an `Error`. It is never answered `false`: a misspelt
  name would then read as "not set yet".
- It allocates nothing: one own-attribute lookup and a nil test.

<!-- snippet-group: modifiers -->
```smalltalk
Account basicNew instVarIsSet: #owner.                 "=> false"
till instVarIsSet: #owner.                             "=> true"
[till instVarIsSet: #ownr]
  on: Error
  do: [:e | e messageText].   "=> 'instVarIsSet: an Account has no instance variable ''ownr'''"
[till instVarIsSet: 3]
  on: Error
  do: [:e | e messageText].   "=> 'instVarIsSet: expects a String or Symbol, not 3'"
```

#### 4.13.8 `UnsetConstantError`

A read of an unset constant signals `UnsetConstantError`, a direct subclass
of `Error` (§8.1), so that a caller can catch that and nothing else. It is a
kernel class, bound at start-up like `ModificationForbidden`. Its name is
reserved. A class declaration under it is refused with an `Error`
(`UnsetConstantError is a reserved kernel class name; a class cannot be
declared under it`), and so are `Smalltalk at: #UnsetConstantError put:`, a
REPL assignment to it and `addBehavior:` on it (`UnsetConstantError is a
reserved kernel class name; the global cannot be rebound`); nothing is
rebound. In a script file, `UnsetConstantError := 42` is an ordinary
top-level assignment: it creates an implicit top-level local that shadows the
global for the rest of the file's top level, while the global and
every method keep the kernel class, so the reservation holds. The runtime
signals it through the class it captured when the kernel loaded, never by
looking the name up. Like every `Error`, it
is not resumable: the read cannot be given a value after the fact.

- `receiver` answers the object whose constant was read, and `variableName`
  the constant's name, a `String`. Both are `nil` on an instance a program
  makes itself (`UnsetConstantError new signal`).
- `messageText` is `constant 'owner' of an Account read before it was set`.
  The receiver is named from its class, as `printString`'s default names it
  (§4.8); its own `printOn:`, which could read the constant again, is never
  sent.
- It is raised by every checking read path (§4.13.2), with the same class and
  accessors whichever path read.
- **Across actors:** an `UnsetConstantError` that an actor's method lets
  through rejects the message's `Future`, and `wait` re-signals it with its
  class, text and accessors (§10.7), so `on: UnsetConstantError do:` around
  the `wait` catches it.

<!-- snippet-group: modifiers -->
```smalltalk
[Account basicNew owner]
  on: UnsetConstantError
  do: [:e | e variableName].                           "=> 'owner'"
```

An unrelated `Error` in the protected block (a `MessageNotUnderstood`, a
`ModificationForbidden`, a program's own `Error`) is not caught by such a
handler.

#### 4.13.9 Errors, by kind of state

What a program sees when it gets the state rules wrong:

- Assigning an atomic variable: a compile error naming `update:with:`.
- A constant assigned outside `initialize`, or in a closure there: a compile
  error. A second set at run time: `ModificationForbidden`. A constant still
  unset when `new` or the generated constructor ends: an `Error` naming it
  and the constructor. A class-side method under the generated constructor's
  selector: a compile error, or an `Error` when installed late. A constant
  read while unset, on an object made any other way: an `UnsetConstantError`
  naming it; `instVarIsSet:` asks first without any error.
- A write-once variable assigned a value not `=` to the one installed:
  `ModificationForbidden`. An equal value is silent and answers the installed
  one.
- Any refused write at run time: `ModificationForbidden`, never a silent
  no-op, and never `false` from a compare-and-swap that can never succeed.
  This includes an instance-variable assignment to an immutable receiver.

### 4.14 Value classes

*(0.20.0, STATUS D74.)* A **value class** declares objects that are
complete at birth and never change afterwards: every instance variable of a
value, its **fields**, is fixed when the value is born. A value can be held,
shared and sent between actors and threads without a lock or a proxy, and a
change answers a new value. This section covers the declaration and its
checks (§4.14.1), the generated constructor and readers (§4.14.2), birth
through `initialize` (§4.14.3), the compile-time rules (§4.14.4), updates
(§4.14.5), equality and copying (§4.14.6), the run-time refusals and
reflection (§4.14.7), values shared between actors (§4.14.8) and the
library's and the kernel's value types (§4.14.9). Its
collection counterparts, `ValueSequence`, `ValueMap` and `ValueSet`, are in
§9.11; a value in an atomic variable is the pattern of §10.9. Tutorial
[chapter 11](tutorial/11-advanced-object-model.md#115-values-versions-and-retries)
teaches the model from the start.

#### 4.14.1 Declaration

<!-- snippet-group: value-classes -->
```smalltalk
Object valueSubclass: #Span
  instanceVariableNames: 'low high'.

Object valueSubclass: #Rect
  instanceVariableNames: 'width height'
  derivedNames: 'area'.

Span valueSubclass: #Span3
  instanceVariableNames: 'step'.
```

- `instanceVariableNames:` declares the fields the value's constructor
  receives; `derivedNames:` declares fields that its `initialize` computes
  before birth, which the constructor does not receive. The clauses may come
  in any order.
- The fields of a class are its superclass's fields followed by its own:
  per class, the `instanceVariableNames:` fields, then the `derivedNames:`
  fields. `instVarNames` and `allInstVarNames` list them in that order.
- `classVariableNames:` and class-instance variables are allowed: they are
  state of the class, not of its values, and stay mutable.
- The message forms `valueSubclass:`, `valueSubclass:instanceVariableNames:`,
  `valueSubclass:instanceVariableNames:derivedNames:` and
  `valueSubclass:instanceVariableNames:uses:` are understood by every class,
  for a superclass reached through an expression. A top-level statement that
  sends one of them with a literal class name (`#Span`) is known to the
  compiler as a value-class declaration, as the textual form is.

Reflection tells a value class apart (spec §11):

<!-- snippet-group: value-classes -->
```smalltalk
Span isValueClass.                         "=> true"
Object isValueClass.                       "=> false"
(Rect instVarModifierOf: #area) == #field. "=> true"
Span3 allInstVarNames.                     "=> #('low' 'high' 'step')"
```

`instVarModifierOf:` answers `#field` for every field of a value class,
non-derived and derived alike.

**Where a value class may sit in the hierarchy.** Each rule is checked when
the declaration runs, before anything is recorded, so a refused declaration
leaves no class bound and a refused redeclaration leaves the class as it was.

- Its superclass is a value class, or a class that declares and inherits no
  instance variables (`Object`, a stateless abstract class). A kernel class
  whose instances have a native representation (`Array`,
  `OrderedCollection`, `Set`, `Dictionary`, `Bag`, `Interval`, `String`,
  `Symbol`, `ByteArray`, `Number` and its subclasses, `Character`, `Boolean`,
  `UndefinedObject`, `BlockClosure`, `Future`, `Atom`, `ScopedValue`,
  `Exception` and its subclasses, `Actor`) declares none, yet cannot be one:
  hold such an object in a field instead.
- Its `uses:` mixins, and the mixins `addBehavior:` adds later, declare and
  inherit no instance variables.
- A value class is subclassed only with `valueSubclass:`. `subclass:` on a
  value class, or a mutable class that uses one as a mixin, is refused: a
  mutable "kind of `Span`" would break what every `Span` client relies on.
- `constantNames:`, `writeOnceNames:` and `atomicNames:` are refused on a
  value class (every field is fixed at birth), and `derivedNames:` on
  `subclass:`; both are compile errors.
- A class keeps the kind it was declared with: redeclaring a value class
  with `subclass:`, or a mutable class with `valueSubclass:`, is refused.
  Redeclaring a value class with other fields is allowed.
- A field may not be named after a unary selector that `Object` understands
  (`class`, `hash`, `value`, `printString`, `yourself`…), because the
  field's reader would hide it. Two fields may not generate the same
  one-field update selector (`x` and `X` both give `withX:`), and no field
  is named `all`, whose `withAll:` would be the generated several-fields
  update.

**Errors** (spec §12, addendum §7). Each is an `Error` signalled when the
declaration runs, except V4 and V19, which are compile errors and append
` (line N)`.

| Id | When | Text |
|---|---|---|
| V1 | the superclass has instance variables and is not a value class | `the value class P3 needs a value class or a class without instance variables as its superclass; Base declares 'a'` |
| V2 | a `uses:` / `addBehavior:` mixin has instance variables | `the value class P cannot use Tagged: it declares instance variables ('tag')` |
| V3 | `subclass:` on a value class (or a value class as a mixin of a mutable class) | `P is a value class: subclass it with valueSubclass:` |
| V4 | a modifier clause on `valueSubclass:`, even one whose string names nothing | `the value class P cannot declare atomicNames:: every field of a value is fixed at birth` |
| V7 | a field hides an `Object` selector, two fields generate one selector, or a field is named `all` | `the value class P cannot name a field 'hash': its reader would hide Object>>hash`; `the value class P cannot name the fields 'x' and 'X': both generate withX:`; `the value class P cannot name a field 'all': its withAll: would collide with the generated withAll:` |
| V18 | a superclass with a native representation | `the value class Ids cannot inherit from Array: its instances have a native representation; hold one in a field instead` |
| V19 | `derivedNames:` on `subclass:`, even `derivedNames: ''` | `derivedNames: is a clause of valueSubclass: only; Account is declared with subclass:` |
| V20 | a redeclaration with the other kind | `P is already declared as a value class; a class keeps the kind it was declared with` (or `… as a mutable class; …`) |

#### 4.14.2 The generated protocol

Declaring a value class installs its protocol when the declaration runs (late
binding), not when it is compiled (spec §5.2):

| Side | Selector | Meaning |
|---|---|---|
| class | the **constructor**: the non-derived fields as keywords, inherited fields first (root value class down), then the class's own in declaration order: `Point x:y:`, `Point3D x:y:z:`. With no non-derived field it is `new`. | Builds the value. |
| instance | one **reader** per field, derived fields included: `x`, `y`, `area` | Answers the field. |
| instance | **`withX:`** for every non-derived field, own and inherited | A new value with that field replaced (§4.14.5). |
| instance | **`withAll:`** | A new value with several fields replaced in one birth (§4.14.5). |
| instance | **`=`** and **`hash`**; **`copy`**, **`shallowCopy`**, **`deepCopy`** | Equality by fields; copying (§4.14.6). |

<!-- snippet-group: value-protocol -->
```smalltalk
Object valueSubclass: #Pt
  instanceVariableNames: 'x y'.

Pt valueSubclass: #Pt3
  instanceVariableNames: 'z'.

Pt class >> origin
  ^ self x: 0 y: 0

(Pt x: 1 y: 2) y.                  "=> 2"
(Pt3 x: 1 y: 2 z: 3) z.            "=> 3"
Pt origin x.                       "=> 0"
(Pt x: 1 y: 2) == (Pt x: 1 y: 2).  "=> false"
```

- **Birth.** The constructor answers one immutable object whose parent is the
  class, with every non-nil field set, made in one step on the class's
  instance template (§4.4): every value of a class shares one parent link and
  one protoCore shape, and a birth creates no mutable object. Two
  constructions with equal fields are two objects. A value class without
  fields answers a new value from `new` each time.
- **The constructor cannot be redefined.** A class-side method under the
  constructor's selector is a compile error for a class the compiler can see,
  and an install error for any other (a module that defines it for a class it
  imports). A class adds constructors under other names, which call the
  generated one (`Pt origin` above). A user class-side method under another
  selector, `new` included on a class with fields, is the user's.
- **The constructor is bound to its class.** A value subclass is made with
  its own constructor: `Pt3 x: 1 y: 2` reaches `Pt`'s constructor and signals
  an `Error`, `Pt3 is made with x:y:z:, not x:y:`.
- **Readers can be overridden.** They live on a hidden parent of the class,
  between the class and its superclass, so a method on the class wins
  whatever the order: defined after the declaration, or before a declaration
  that runs again (a REPL session). The hidden parent is never shown:
  `superclass` answers the declared superclass, `lookupSelector: #x` answers
  the class, and `selectors` lists only the methods defined on the class.
- **No other way makes an instance** (§4.4): `new` (on a class with
  non-derived fields), `new:`, `basicNew`, `basicNew:` and `newChild` signal
  an `Error`, `Pt is a value class: make one with x:y:`, as does a kernel
  class-side constructor that would make one. The refusals are bound on the
  value class's metaclass. A class-side `super basicNew`, `super new` or
  `super newChild`, in a method of the value class or of a class above it,
  starts its lookup above that metaclass; it makes no instance either: a
  value class has no template for `basicNew` to clone, so the allocator
  refuses it, and `newChild` refuses it itself. The 0.19.3 frame-free `new`
  never runs for a value class: the refusals are found first.
- **A redeclaration with other fields** replaces the generated methods: the
  constructor takes the new fields and a removed field's reader goes. Values
  born before keep their fields. A value subclass whose constructor is left
  out of date signals an `Error` naming the class to redeclare when it is
  called.

| Id | When | Class | Text |
|---|---|---|---|
| V5 | `new` (with non-derived fields), `new:`, `basicNew`, `basicNew:` or `newChild` on a value class | `Error` | `Pt is a value class: make one with x:y:` |
| V6 | an inherited constructor sent to a value subclass | `Error` | `Pt3 is made with x:y:z:, not x:y:` |
| V8 | a class-side method under the generated constructor's selector | compile/install error | `x:y: is the generated constructor of the value class Pt and cannot be redefined; give your constructor another name (line N)` |
| V8 | a method under a generated `withX:` or `withAll:` (§4.14.5) | compile/install error | `withX: is a generated update of the value class Pt and cannot be redefined; give your method another name (line N)` |

#### 4.14.3 Birth and `initialize`

A value is born complete, from the generated constructor. `initialize`
validates and derives fields **before birth**, from the received values
(spec §5.3). There is no mutable-then-freeze phase, because a half-built
`self` could escape, and there are no builder blocks. The constructor:

1. receives one value per non-derived field;
2. binds the **pending fields**, one per field of the class, inherited ones
   included: each received field holds its argument, each derived field
   holds `nil`;
3. runs the class's **pre-birth initializers**, from the root value class
   down to the receiver's class; each runs only if its class defines
   `initialize`. The chaining is automatic, so a subclass can never skip its
   superclass's invariants;
4. **gives birth**: one immutable object whose parent is the class, with every
   non-nil field set, made in one step. Nothing exists before this step;
5. answers that object.

If an initializer signals an exception, or exits through a non-local return
to a method outside it, nothing is born and the exception (or the return)
propagates. A `^ expr` in `initialize`, or in a block whose home is
`initialize`, only ends that initializer: the value of `expr` is ignored and
the constructor goes on with the fields as they are.

`initialize` in a value class is compiled in **pre-birth mode**:

- **Each field is a temporary of the method,** preloaded with its pending
  value. It may be read and **assigned** (to normalise a received value or to
  compute a derived one). This is the only place a field of a value class is
  ever assigned.
- A block in `initialize` captures fields exactly as it captures temporaries.
  If such a block outlives birth, it holds its own captured variables, and
  writing them changes nothing in the value.
- **`self` is a compile error** (V10): the value does not exist yet. So are
  `super`, because the chaining is automatic (the superclass's initializer
  has already run when the subclass's starts), and `thisContext`. Helpers are
  class-side methods reached by the class name (`Rect checkCorner: corner`);
  class variables are read and assigned as in any method.
- **Validation** signals an exception: the idiom is
  `^ InvalidArgument signal: '…'`, or an `Error` subclass of the program's
  own. `self error:` is not available, as there is no `self`.
- **A wait** (`aFuture wait`) blocks its worker, which helps (§10.4), as a
  wait in a block a primitive evaluates does. Nothing is born yet, so no
  other thread can observe anything; still, avoid waiting in `initialize`.

<!-- snippet-group: value-initialize -->
```smalltalk
Object valueSubclass: #Span
  instanceVariableNames: 'low high'.

Span >> initialize
  (low isNumber and: [high isNumber]) ifFalse: [
    ^ InvalidArgument signal: 'Span: low and high are numbers'].
  low > high ifTrue: [ | t | t := low. low := high. high := t ].   "normalise"

Object valueSubclass: #Rect
  instanceVariableNames: 'width height'
  derivedNames: 'area'.

Rect >> initialize
  area := width * height.

(Span low: 5 high: 2) low.                                              "=> 2"
[Span low: 1 high: 'x'] on: InvalidArgument do: [:e | e messageText].  "=> 'Span: low and high are numbers'"
(Rect width: 3 height: 4) area.                                         "=> 12"
```

**`initialize` sent to a born value** signals V11. Reflection lists the
method (`Span includesSelector: #initialize` is true), but it never runs on
a value:

<!-- snippet-group: value-initialize -->
```smalltalk
[(Span low: 1 high: 2) initialize] on: Error do: [:e | e messageText].  "=> 'initialize of the value class Span runs only before birth, from low:high:'"
Span includesSelector: #initialize.                                       "=> true"
```

The compiler must know the class as a value class to compile its
`initialize` before birth: the class is declared in the same module, in a
module compiled earlier, or in an earlier REPL input, with the textual form
or a top-level message form with a literal class name (§4.14.1). An
`initialize` for a value class bound any other way (`Smalltalk at: #K put:
(Object valueSubclass: #K …)`) is refused when it is installed (V9).

An `initialize` is compiled for the fields its class has at that moment. If
the class is later redeclared with other fields (a later REPL input or
module) and keeps that `initialize`, a construction signals an `Error`
naming the class, `the initialize of the value class Pt was compiled for
other fields than it has now; define it again` (V21), as a constructor left
out of date by a redeclaration does (§4.14.2); defining `initialize` again
makes the class constructible.

#### 4.14.4 Compile-time rules

In any method of a value class, and in any block in it, assigning a field is
an error (V12), except in its `initialize` (spec §5.5). The compiler reports
it for a class it can see; a method compiled without the class in view (a
late method, §4.10, or a method a module adds to a value class it imports)
is refused when it is installed, with the same text. A change answers a new
value instead. Reads compile as for any class, and there is no write-group
analysis (§4.5) for a value class, since nothing is assigned.

| Id | When | Kind | Text |
|---|---|---|---|
| V9 | `initialize` for a value class the compiler could not identify, or compiled for other fields than the class has when it is installed | install error | `initialize of the value class K must be compiled with its class declaration in view (line N)`; in the second case the text names both field lists before ` (line N)`: `…; it was compiled for the fields 'x y z', and K has 'x y'` (a later declaration of `K` in the same module, or a chain seen only in part) |
| V10 | `self`, `super` or `thisContext` in a value class's `initialize` | compile error | `self is not available in initialize of the value class Pt: the value does not exist yet (line N)` |
| V11 | `initialize` sent to a value | `Error` | `initialize of the value class Pt runs only before birth, from x:y:` |
| V21 | a construction after a redeclaration with other fields left the class's `initialize` compiled for the old ones | `Error` | `the initialize of the value class Pt was compiled for other fields than it has now; define it again` |
| V12 | assigning a field outside `initialize` | compile/install error | `cannot assign to the field 'x' of the value class Pt: a value is complete at birth; answer a new one with withX: (line N)`; for a derived field the text ends `a value is complete at birth; initialize derives it (line N)` |

#### 4.14.5 Updates: `withX:` and `withAll:`

A value never changes; an update answers a new value (spec §5.4).

- **`withX:`** changes one field: `p withX: 3` answers a new value of the
  *receiver's* class (a value subclass included) with `x` replaced and every
  other non-derived field copied. It is exactly the class's constructor
  called with those fields, so every pre-birth initializer runs again and the
  invariants hold for the new value; derived fields are computed again.
  There is one `withX:` per non-derived field, own and inherited
  (`lowBound` gives `withLowBound:`, `_oid` gives `with_oid:`).
- **`withAll:`** changes several fields in one birth. Its argument is a
  `Dictionary` or a `ValueMap` (§9.11.2), whose entries are taken, or a
  kernel collection of
  `field -> value` associations: an `Array` (`{ #low -> 5. #high -> 10 }`),
  a `ValueSequence` (`#{ #low -> 5. #high -> 10 }`, §2.9), an
  `OrderedCollection`, a `Bag` or a `Set`. A key is a `Symbol` or a
  `String`. Every pre-birth initializer runs once, over the final values.
  The argument is read from its own immutable snapshot, never converted, so
  `withAll:` itself makes no mutable object. A `Collection` subclass of the
  program's own without a native store (one that only defines `do:`) is
  refused with V17: walking it would gather its elements into a mutable
  collection; pass `aPairs asArray` instead.
- **The fields are read raw.** Both read the receiver's fields themselves,
  never its readers, so an overridden reader does not leak into the copy.
- **Identity.** When the new value is identical (`==`) to the current one,
  `withX:` answers the receiver and nothing is born; so does `withAll:` when
  every named value is identical, or the collection is empty.
- **Neither can be redefined** (V8): a method under one of their selectors
  is a compile error for a class the compiler can see, and an install error
  for any other. A declaration also refuses a method the class already holds
  under the `withX:` of any of its fields, an inherited one included: a
  subclass's `withW:` written before its superclass gained the field `w` is
  refused when the subclass is declared again, which it must be before it
  makes a value.

Several fields that must change together change with `withAll:`, not with
chained `withX:`. Each `withX:` is a birth, and each birth is validated, so a
chain passes through intermediate values that can break a cross-field
invariant the final value satisfies:

<!-- snippet-group: value-updates -->
```smalltalk
Object valueSubclass: #Bounds
  instanceVariableNames: 'low high'.

Bounds >> initialize
  low <= high ifFalse: [
    ^ InvalidArgument signal: 'Bounds: low ' , low printString , ' > high ' , high printString].

Object valueSubclass: #Rect
  instanceVariableNames: 'width height'
  derivedNames: 'area'.

Rect >> initialize
  area := width * height.

[((Bounds low: 0 high: 3) withLow: 5) withHigh: 10] on: InvalidArgument do: [:e | e messageText].  "=> 'Bounds: low 5 > high 3'"
((Bounds low: 0 high: 3) withAll: { #low -> 5. #high -> 10 }) low.                                "=> 5"
((Bounds low: 0 high: 3) withAll: #{ #low -> 5. #high -> 10 }) high.                              "=> 10"
((Rect width: 3 height: 4) withWidth: 5) area.                                                     "=> 20"
((Bounds low: 0 high: 3) withAll: (Dictionary new at: 'high' put: 7; yourself)) high.             "=> 7"
((Bounds low: 0 high: 3) withAll: (ValueMap new withAt: #high put: 5)) high.                       "=> 5"
```

The checks of `withAll:` are all made before anything runs; each signals an
`InvalidArgument` (spec §12):

| Id | When | Text |
|---|---|---|
| V14 | a key that names no field of the receiver's class | `withAll: Bounds has no field 'width'` |
| V15 | a key that names a derived field (`initialize` computes it, it is never given) | `withAll: 'area' is a derived field of Rect; initialize computes it` |
| V16 | a field named twice, even with the same value (`#low` and `'low'` are one name) | `withAll: names the field 'low' of Bounds twice` |
| V17 | an element that is not an `Association`, an argument that is not a collection, or a program's `Collection` subclass without a native store | `withAll: expects field -> value Associations, not 3` |

A brace literal of associations creates a mutable `Array` for the call, in
the caller (its `Association`s are values, §9.9); the value literal
`#{ #low -> 5. #high -> 10 }` reads the same and makes no mutable at all. A
`Dictionary` or `Set` argument built once can be passed to many `withAll:`
sends, which read its entries directly and make no mutable. A `ValueMap`
argument is itself a value and makes none to build.

#### 4.14.6 Equality, copying, no freeze

- **`=`** answers true for a value of the same class (`==`) whose non-derived
  fields are each `=`; derived fields are functions of the others and are not
  compared. **`hash`** folds the class's identity hash with each non-derived
  field's `hash`, so `=` values have equal hashes within a run. Values work
  as `Dictionary` keys and `Set` elements. Two constructions with equal
  fields are `=` but not `==`: values are not interned. `=` has no identity
  shortcut, as Pharo's field-wise `=` has none: a value whose field is not
  `=` to itself (a Float NaN) is not `=` to itself either.
- **`copy` and `shallowCopy` answer the receiver.** A value never changes, so
  a copy is indistinguishable from it, as with a `String` or a number. So
  does `Object`'s `shallowCopy`, reached by a `super shallowCopy` in a method
  of an ordinary superclass. No route makes a mutable copy of a value.
- **`deepCopy`** answers a new value of the same class, built through the
  constructor from the `deepCopy` of each non-derived field; its initializers
  run. It is `=` to the receiver, not `==`. `Object`'s `deepCopy`, reached by
  a `super deepCopy` in a method of an ordinary superclass, answers the same.
- `=`, `hash`, `copy`, `shallowCopy` and `deepCopy` live on the hidden
  parent with the readers, so a method on the class overrides them, and a
  value subclass inherits an override of its superclass.
- **Immutability is shallow.** A field's binding never changes, but a field
  may refer to a mutable object (an `OrderedCollection`, a mutable instance),
  and that object may change. The generated `=` and `hash` read the fields'
  own `=` and `hash`, so a value whose field holds a mutable object can change
  its `=` and `hash`: such a value should not be a `Dictionary` key or a
  `Set` element. A value whose fields hold only values, immutable kernel
  objects (numbers, `String`, `ByteArray`, blocks) or actor references is
  immutable all the way down; that is the recommended form, not a checked
  one.
- **No freeze.** protoST offers no way to turn a mutable instance into a
  value: the copy would be a different object, so references to the mutable
  original would stay mutable, and the mutable phase before the freeze is
  where a half-built object escapes. Birth from the constructor has neither
  problem.

<!-- snippet-group: value-equality -->
```smalltalk
Object valueSubclass: #Pt
  instanceVariableNames: 'x y'.

(Pt x: 1 y: 2) = (Pt x: 1 y: 2).                                  "=> true"
(Pt x: 1 y: 2) hash = (Pt x: 1 y: 2) hash.                        "=> true"
(Set new add: (Pt x: 1 y: 2); add: (Pt x: 1 y: 2); yourself) size. "=> 1"
| p | p := Pt x: 1 y: 2. { p copy == p. p deepCopy = p. p deepCopy == p }.  "=> #(true true false)"
```

#### 4.14.7 Run-time semantics and reflection

A value is an immutable protoCore object: no write after birth can change it,
and protoST refuses every such write instead of losing it. Each path signals
`ModificationForbidden` (V13), names the class and the field, and writes
nothing:

- a store opcode (`:=` to a field in a method that reached the value by a
  route the compiler could not check, §4.10);
- `instVarNamed:put:` and `instVarAt:put:`;
- `compareAndSet:from:to:` and `update:with:`. These **never answer `false`**:
  a retry loop would spin for ever on a write that can never succeed. The
  refusal is found after the compare-and-swap fails, so a successful one on a
  mutable object pays nothing for it; `update:with:` has then run its block
  once, which is harmless because the block is pure (§4.13.4).

The column "value field" of the table in §4.13.5 sums this up.

<!-- snippet-group: value-runtime -->
```smalltalk
Object valueSubclass: #Pt
  instanceVariableNames: 'x y'.
| p |
p := Pt x: 1 y: 2.
[p instVarNamed: 'x' put: 9]
  on: ModificationForbidden
  do: [:e | e messageText].   "=> 'Pt is a value class: its field ''x'' is fixed at birth; nothing was written'"
[p compareAndSet: #x from: 1 to: 2]
  on: ModificationForbidden
  do: [:e | e messageText].   "=> 'Pt is a value class: its field ''x'' is fixed at birth; nothing was written'"
p x.                          "=> 1"
```

**Reflection** (explicit-state spec §11):

| Message | On a value or a value class |
|---|---|
| `instVarNamed:`, `instVarAt:` | read the field |
| `instVarIsSet:` (§4.13.7) | whether the field is non-nil: true for a field given a value or a derived field `initialize` computed, false for a field given `nil` |
| `instVarNamed:put:`, `instVarAt:put:`, `compareAndSet:from:to:`, `update:with:` | `ModificationForbidden` (V13) |
| `isValueClass` | `true` for a value class and its subclasses, `false` for every other class |
| `instVarModifierOf:` | `#field`, for non-derived and derived fields alike |
| `instVarNames` | the class's own fields, non-derived then derived |
| `copy`, `shallowCopy`, `deepCopy` | §4.14.6 |

**Where the generated methods live, and what reflection shows.** The
constructor, `withX:` and `withAll:` are methods of the class (or its
metaclass), so `selectors` lists them and `includesSelector:` answers `true`.
The readers, `=`, `hash` and the copies live on the class's hidden parent
(§4.14.2), the way an inherited method lives on a superclass, so that a user
method on the class overrides them: `selectors` and `includesSelector:`,
which describe the class's own methods, do not list them, while
`canUnderstand:` and `respondsTo:` answer `true`. The hidden parent is not a
class: `lookupSelector:` answers the value class whose declaration generated
the method. A value subclass answers the value superclass for an inherited
reader. The answer is the class object asked, also when that object is the
class an `addBehavior:` rebuilt (§4.12; the values born before it keep it as
their class) or a copy of a class; each shares the hidden parent of the class
it came from, so the generated methods of a later redeclaration of the class
reach them too. The generated `new` of a class with constants, held by a
hidden parent of its metaclass (§4.13.2), shows the same way:
`Account class includesSelector: #new` is false and
`Account class lookupSelector: #new` answers `Account class`.

<!-- snippet-group: value-reflection -->
```smalltalk
Object valueSubclass: #Pt
  instanceVariableNames: 'x y'.
Pt isValueClass.                          "=> true"
(Pt instVarModifierOf: #x) == #field.     "=> true"
Pt instVarNames.                          "=> #('x' 'y')"
Pt includesSelector: #x.                  "=> false"
Pt canUnderstand: #x.                     "=> true"
Pt lookupSelector: #x.                    "=> Pt"
(Pt x: 1 y: nil) instVarIsSet: #y.        "=> false"
```

#### 4.14.8 Values cross actors without a proxy

A value can be passed to an actor, kept by one, and read by many at once, as
it is: no proxy, no copy and no lock. Nothing can write it after birth, so
two threads reading it can never see a difference, and the consequences of
§10.6 that guard a mutable object (one actor per object, no direct
reference) do not apply to it. A mutable object that several actors change
holds the value in one atomic variable instead, and every change is an
`update:with:` over the constructor or `withX:` (§10.9): readers see one
whole version, which passed `initialize`, and a writer that loses the
compare-and-swap re-runs its pure block on the newer version, so no update
is lost.

The conformance programs `16-explicit-state/value-shared-between-actors.st`
(one value read by 16 actors), `value-sensor-race.st` (§10.9's sensor with a
`Gauge` value, 4 writer and 4 reader actors, no snapshot ever breaking
`low <= last <= high` and no update lost) and
`value-births-under-gc-pressure.st` (60,000 values born on one actor and read
on another, with a heap limit low enough that the collector runs during the
exchange: 2 collections, measured with `PROTOCORE_HEAP_TRACE=1`) check this,
and run under ThreadSanitizer with no report (§9.11 has the value-collection
counterparts).

#### 4.14.9 The library's and the kernel's value types

*(0.20.2, STATUS S65, D82.)* The standard library's values are value
classes: `Decimal` (§12.13), the calendar values `CalendarDate`,
`TimeOfDay`, `DateTime`, `TimeSpan`, `ZoneOffset` and `ZoneName` (§12.14),
`UUID` (§12.16), the `Timestamp` and `Duration` of the `time` module, and
the `HTTPRequest` of the `http` module; and, in the kernel *(STATUS S66)*,
`Duration`, `Time`, `Date`, `FileReference`, `OSProcessResult`,
`MessagePackExt`, `MessagePackMap` and `Point` (D84). Each is born complete from its generated constructor, which every other
constructor, parser and arithmetic result calls, and its pre-birth
`initialize` checks the fields, so a generated update such as `withDay:` is
checked as a construction is. Everything in §4.14.6 and §4.14.7 holds for
them: a reflective write (`instVarAt:put:`, `instVarNamed:put:`, by
`perform:` too) signals `ModificationForbidden` and writes nothing, `copy`
and `shallowCopy` answer the receiver, `deepCopy` answers an equal new
value, and `basicNew` and `new` (on a class with fields) are refused (V5).
A value held in shared state, such as the constant of a check that other
threads run, can therefore not be changed under them. The classes keep
their own `=`, `hash`, `printString` and comparisons.

| Class | Generated constructor | Derived fields |
|---|---|---|
| `Decimal` | `sign:coefficient:exponent:kind:` (`kind` is `#finite`, `#infinite`, `#nan` or `#snan`) | |
| `UUID` | `bytes:` (16 bytes) | `integer` (`asInteger`) |
| `CalendarDate` | `year:month:day:` | |
| `TimeOfDay` | `hour:minute:second:microsecond:fold:zone:` | |
| `DateTime` | `zone:year:month:day:hour:minute:second:microsecond:fold:`: the stored fields, a wall clock for `nil` or a `ZoneOffset`, the UTC instant for a `ZoneName` | `local` (`localOrdinalMicroseconds`) |
| `TimeSpan` | `days:seconds:microseconds:`, normalised before birth as Python's `timedelta` | `total` (`totalMicroseconds`) |
| `ZoneOffset` | `microseconds:name:` | |
| `ZoneName` | `key:` | |
| `Timestamp` (`time`) | `millis:` | |
| `Duration` (kernel; the `time` module's is a value subclass of it, S67) | `milliseconds:` | |
| `Time` (kernel; the `time` module's is a value subclass of it, S67) | `hours:minutes:seconds:` | |
| `Date` | `year:month:day:` | `weekday` (`dayOfWeek`, 1 = Sunday; `nil` when a part is not an Integer) |
| `FileReference` | `path:` | |
| `OSProcessResult` | `exitCode:output:errorOutput:` | |
| `MessagePackExt` | `type:data:` (the type from -128 to 127, a `ByteArray`) | |
| `MessagePackMap` | `associations:` (an `Array` of `Association`s; `withAll:` checks it) | |
| `HTTPRequest` (`http`) | `method:path:query:headers:body:peer:` (the server passes the query and the headers as `ValueMap`s) | |
| `Point` | `x:y:` (`x @ y` calls it; `withX:`, `withY:`) | |

The documented constructors are unchanged; most of them are the generated
constructor itself. `DateTime`'s takes the zone first, so that the
wall-clock constructor `year:month:day:hour:minute:second:microsecond:fold:zone:`
keeps refusing a `ZoneName` with `TimeZoneUnavailable`. An instant form (a
`ZoneName` zone) has fold 0, whichever route builds it. A `Timestamp`'s
`millis:` takes an Integer. A `Duration`'s `milliseconds:` takes any number
whose value is an exact Integer and keeps that Integer, so `Duration
seconds: 1.5` is 1500 milliseconds and the `time` module's `Duration
minutes: 1.5` is 90000, while `Duration seconds: 1.0005` is refused, with
the text `Duration: the milliseconds must be an Integer, not 1000.5` (it is
not rounded). A `Date`'s weekday is derived from the date, so `withDay:`
derives it again and there is no `withWeekday:`. A `MessagePackMap`'s
`Array` is shallow state (§4.14.6): the value never changes which object it
holds, and that object is the decoder's or the caller's. The server gives an
`HTTPRequest` its query and its headers as `ValueMap`s, so a request holds
values only.

A `Fraction` is born immutable too (D84), but it is not declared with
`valueSubclass:`: `Number` has a native representation (V18). The kernel
marks the class, as it marks `NumericInterval`, and every `Fraction` (the
reducing `numerator:denominator:`, every inexact division, the arithmetic,
`Float asExactFraction`, a Fraction range's elements) comes from one private
birth that stores both parts in one step. A reflective write signals
`ModificationForbidden`, `copy`, `shallowCopy` and `deepCopy` answer the
receiver, as an Integer's do, and `basicNew` answers an immutable Fraction
without parts. `setNumerator:denominator:` is removed (it had no caller
outside the kernel). Its `=`, `hash` (equal to the hash of an equal
Integer, Float and Decimal) and arithmetic are unchanged.

```smalltalk
[(1/2) instVarAt: 1 put: 3. 'written'] on: ModificationForbidden do: [:e | 'refused'].   "=> 'refused'"
([:h | h copy == h] value: 1/2).                                                      "=> true"
((1/3) + (1/6)) printString.                                                          "=> '(1/2)'"
```

**A generated update replaces a stored field and converts nothing.** On a
`DateTime` the stored fields are the wall clock, or the UTC instant in the
instant form, so `withHour:` of an instant form sets the UTC hour, and
`withZone:` keeps the fields as they are: 12:00 at -03:00 `withZone:` a
`ZoneName` is the instant 12:00Z in that zone, another instant, and the
instant form `withZone: nil` is a naive value holding the UTC fields. To move
an instant to another zone, build it from the instant
(`utcOrdinalMicroseconds:zone:`); to state a wall clock, use the wall-clock
constructor. `TimeOfDay withZone:` likewise keeps the wall clock, and
`TimeSpan`'s updates are normalised as a construction is.

A program's subclass of one of them is a value class too (§4.14.1): it is
declared with `valueSubclass:`, and `subclass:` is refused (V3). A value
subclass without fields of its own is made by the library's constructors
and parsers; one with fields is made by its own generated constructor, and
the library's constructors, which reach the superclass's, signal V6.

<!-- snippet-group: library-values -->
```smalltalk
Import from: 'decimal'.
Import from: 'calendar'.
| limit d |
limit := Decimal fromString: '500.5'.
[limit instVarNamed: 'coefficient' put: 50000]
  on: ModificationForbidden do: [:e | e messageText].   "=> 'Decimal is a value class: its field ''coefficient'' is fixed at birth; nothing was written'"
limit printString.                                      "=> '500.5'"
limit copy == limit.                                    "=> true"
d := CalendarDate year: 2026 month: 1 day: 31.
(d withDay: 30) printString.                            "=> '2026-01-30'"
[d withMonth: 2] on: Error do: [:e | e messageText].    "=> 'CalendarDate: day must be an Integer in 1..28, not 31'"
[Decimal subclass: #Money] on: Error do: [:e | e messageText].   "=> 'Decimal is a value class: subclass it with valueSubclass:'"
Decimal valueSubclass: #Money.
(Money fromString: '1.5') class.                         "=> Money"
| w |
w := DateTime year: 2026 month: 11 day: 10 hour: 12 minute: 0 second: 0
  microsecond: 0 fold: 0 zone: (ZoneOffset microseconds: -10800000000).
(w withZone: (ZoneName key: 'Europe/Paris')) printString.   "=> '2026-11-10 12:00:00Z[Europe/Paris]'"
```

---

## 5. Messages and dispatch

### 5.1 Sending a message

A message send names a *receiver*, a *selector*, and zero or more *arguments*.
Dispatch resolves the selector against the receiver:

1. The runtime looks up the selector on the receiver, walking the prototype
   chain from the receiver's own attributes up through its ancestors.
2. The first prototype that defines the selector wins. If it is a **primitive**
   (a C++-implemented operation, e.g. integer `+`), the primitive runs. If it
   is a **user method** (a compiled `.st` method), the method is invoked with
   the receiver bound to `self` and the arguments bound to the parameter names.
3. If the receiver's prototype is the actor prototype, the send is instead
   *enqueued* on the actor and a `Future` is returned (see [§10](#10-actors-and-futures)).
4. If no prototype defines the selector, the send is **doesNotUnderstand**.

### 5.2 `doesNotUnderstand`

Sending a selector that no prototype in the receiver's chain understands is a
**doesNotUnderstand** condition.

The runtime sends `doesNotUnderstand: aMessage` to the receiver, where
`aMessage` is a `Message` answering `selector` and `arguments`. A class may
override it to intercept unknown sends (a proxy, a forwarder); whatever the
override answers is the value of the original send:

```smalltalk
Object subclass: #Echo.
Echo >> doesNotUnderstand: aMessage
  ^ aMessage selector.

Echo new frobnicate: 1 with: 2.    "=> #frobnicate:with:"
```

The inherited `Object>>doesNotUnderstand:` signals a
**`MessageNotUnderstood`** exception — a subclass of `Error` — through the
normal exception machinery. An `on: Error do:` (or
`on: MessageNotUnderstood do:`) handler catches it, and the caught exception's
`messageText` reads `doesNotUnderstand: <selector> (receiver class: <class>)`.
With no handler the run aborts (an actor rejects its `Future`; a script
terminates with an error message and a trace).

### 5.3 `super` dispatch

A `super`-send (`super selector ...`) is resolved exactly as in [§5.1] except
that the lookup begins at the **parents of the defining method's class**,
skipping any override on the receiver itself. The receiver bound to `self` in
the invoked method is still the original receiver.

With single inheritance the defining class has one parent and the lookup
begins there. With multiple parents (a class assembled with `uses:` mixins —
see §4.11) the parents are searched in the resolution order: the primary
superclass subtree first, then each mixin subtree in listed order; `super`
binds to the first match.

The defining class is located by walking the receiver's prototype chain by
**object identity** for the class whose name matches the one the compiler
recorded for the running method. Because the chain is traversed by identity —
not by re-resolving the class name through globals — `super` is correct even
when the defining class is not a global, such as a class defined inside an
imported module and then subclassed locally (see [§4.10]).

### 5.4 Argument count

A send carries a fixed number of arguments determined by the selector form:
unary = 0, binary = 1, keyword = the number of keyword parts. There is no
limit on the number of keyword parts.

---

## 6. Blocks and closures

### 6.1 Block syntax

A block `[ :args | temps body ]` is a literal closure object — an instance of
`BlockClosure`. Evaluating a block *literal* produces the closure; it does not run the
body. The body runs only when the block is *evaluated* with `value`/`value:`/…

A closure is an immutable value (since 0.10.0): it has no instance variables,
and `aBlock instVarNamed: 'x' put: v` signals `ModificationForbidden` instead
of storing anything. Each evaluation of a literal still makes a distinct
closure (two of them are neither `==` nor `=`). Captured variables are not
part of the closure's own state, so a block can still write the variables it
captures (§6.3).

### 6.2 Evaluating a block

A block is evaluated by sending it a `value`-family message whose arity matches
the block's argument count:

| Selector | Block arity |
|----------|-------------|
| `value` | 0 |
| `value:` | 1 |
| `value:value:` | 2 |
| `value:value:value:` | 3 |
| `value:value:value:value:` | 4 |

```smalltalk
[ 42 ] value                          "=> 42"
[ :x | x * x ] value: 5               "=> 25"
[ :a :b | a + b ] value: 3 value: 4   "=> 7"
```

The value of a block is the value of its last statement, or `nil` if the block
is empty. Evaluating a block with the wrong number of arguments is a runtime
error.

### 6.3 Closures: variable capture

A block **captures** the variables of the scope it is textually written in:

- a block written inside a method sees that method's arguments, temporaries,
  `self`, and instance variables;
- a block written inside another block sees the outer block's variables;
- a block written at module top level sees module-level variables.

Capture is by *reference* for mutable variables: if a block writes a captured
variable, the enclosing method observes the change, and vice versa.

```smalltalk
Foo >> sumUpTo: n
  | total |
  total := 0.
  1 to: n do: [ :i | total := total + i ].   "the block mutates `total`"
  ^ total.
```

A block that outlives the method that created it keeps the captured variables
alive (a true closure).

**Sealed environments** (0.20.0). The rule is decided per scope (a method or
a block), not per variable: when **no** captured variable of a scope is
assigned once the first closure that reads it exists (each is an argument,
or a temporary assigned only before that point and not in a loop that also
makes the closure), the scope's captured variables are copied, when that
closure is made, into one immutable environment shared by every closure of
the same activation, instead of living in a mutable one: making the closure
creates no mutable object. The program cannot tell: no assignment could have
reached those closures. If even one captured variable of the scope is
assigned later, by the method, by a block, or in such a loop, the whole
scope keeps the mutable environment, and every captured variable of it is
shared by reference exactly as above. The compiler errs only that way: it
keeps a mutable environment for a few other shapes too (`docs/VM.md` §1.4),
and never seals a scope that some path assigns after capture.

`self` inside a block is the `self` of the enclosing method — a block does not
have its own receiver. `super` is likewise inherited.

Every evaluation of a block has its own arguments and temporaries. A block
created in each iteration of a loop captures that iteration's variable, and a
block argument or temporary that reuses an enclosing name is a distinct
variable that shadows the outer one:

```smalltalk
blocks := OrderedCollection new.
1 to: 3 do: [ :i | blocks add: [ i ] ].
(blocks collect: [ :b | b value ]) asArray.    "=> #(1 2 3)"
x := 10.
[ :x | x * 2 ] value: 3.                       "=> 6"
x.                                             "=> 10"
```

### 6.4 Control flow with blocks

protoST has no built-in control-flow statements. Conditionals and loops are
**ordinary message sends** that take blocks as arguments.

**Conditionals** — sent to a boolean:

```smalltalk
x := 5.
(x > 0) ifTrue: [ 'positive' ].                 "=> 'positive'"
(x > 0) ifFalse: [ 'non-positive' ].            "=> nil"
```

`ifTrue:` evaluates its block argument and returns the result when the
receiver is `true`, otherwise returns `nil`. `ifFalse:` is the mirror image.

**Loops** — `whileTrue:` is sent to a block (the condition):

```smalltalk
| i |
i := 1.
[ i <= 10 ] whileTrue: [ i := i + 1 ].
```

The receiver block is the condition; while it evaluates to `true`, the
argument block is evaluated. `whileTrue:` returns `nil`.

A condition that answers anything but `true` or `false` signals
**`NonBooleanReceiver`** (an `Error`, resumable, as in Pharo), whose
`object` is the value. The loop takes the value a handler resumes with as
true unless it is `false`. The rule is the same for `whileTrue:`,
`whileFalse:`, `whileTrue` and `whileFalse`, compiled inline or sent (since
0.10.0; before, an inlined loop signalled `doesNotUnderstand:` of its
selector to the value, a sent `whileTrue:` stopped and a sent `whileFalse:`
ran its body).

```smalltalk
[ [ 3 ] whileTrue: [ ] ] on: NonBooleanReceiver do: [ :e | e object ]   "=> 3"
```

**Numeric iteration** — `to:do:` and `to:by:do:` on a number iterate:

```smalltalk
sum := 0.
1 to: 5 do: [ :i | sum := sum + i ].          "i takes 1,2,3,4,5"
sum.                                          "=> 15"
10 to: 1 by: -1 do: [ :i | i printNl ].       "counts down"
```

**Yieldable collection iteration** — `doYielding:` is the compiler-
recognised counterpart of `do:` for `SequenceableCollection`s
(Array, OrderedCollection, Interval, String) when the block needs to
cooperatively `wait` inside an actor method:

```smalltalk
sensors doYielding: [ :s | results add: (s read) wait ].
```

`do:` itself is a polymorphic primitive that loops in C++ and calls
the block via a recursive engine; a cooperative yield inside the
block loses the iteration state. `doYielding:` instead emits a
bytecode loop using `at:` + `value:` that lives entirely inside the
engine's dispatch, so the block may yield at any iteration without
losing place. A receiver that does not respond to `at:` (a non-empty
`Set`, `Dictionary` or `Bag`) raises `doesNotUnderstand: at:` at runtime —
iterate those with `do:`, which may not contain `wait`, or convert them
first (`aSet asArray doYielding: […]`). See
Chapter 10.8 of [the tutorial](TUTORIAL.md) for a worked example.

**Inlined control messages.** The compiler compiles `ifTrue:`, `ifFalse:`,
`ifTrue:ifFalse:`, `ifFalse:ifTrue:`, `and:` and `or:` whose arguments are
literal blocks without arguments, `whileTrue:` / `whileFalse:` with a literal
receiver and argument block, `to:do:` with a literal one-argument block, and
`ifNil:`, `ifNotNil:`, `ifNil:ifNotNil:`, `ifNotNil:ifNil:` with literal
blocks (0.10.0), into the enclosing code: no closure is built and nothing is
sent. The blocks may declare temporaries (0.10.0); as for any block, every
evaluation starts with them nil, in a loop too, and a block created inside
the body that captures one sees the binding of its own evaluation (such a
send is then compiled as a real send). The meaning is the send's, with one
exception the nil tests share with Pharo: they test identity with nil, so a
class's own `ifNil:` is not run. When the receiver of one of the six
conditionals is not a Boolean, the message is sent for real, with closures
for the block literals (since 0.10.0): a class that defines `ifTrue:` or
`and:` answers it, and a `doesNotUnderstand:` override receives the whole
Message (a forwarding proxy forwards it). Those closures are real ones: they
share the method's variables with the method for as long as either lives,
so a receiver may keep one and evaluate it later, on any thread, and each
entry of an inlined block with temporaries has its own variables, as each
activation of a block would (before fix round 1 of 0.10.0 a kept closure that
used a variable of the method signalled an `Error`). This
differs from Pharo 10 and later, where such a receiver gets
`NonBooleanReceiver` and its own method is not run; Pharo 9 re-sent the
expression without inlining, as protoST does.

**Conditional and boolean protocol on `Boolean`** — `ifTrue:`, `ifFalse:`,
`ifTrue:ifFalse:`, `ifFalse:ifTrue:`; the short-circuit combinators `and:` /
`or:` (the argument is a block, evaluated only when needed); the eager
combinators `&` / `|` / `xor:` (the argument is an already-evaluated boolean);
and `not`.

**Nil-test protocol on `Object`** — `isNil`, `notNil`, `ifNil:`, `ifNotNil:`,
`ifNil:ifNotNil:`. `nil` (the sole `UndefinedObject`) answers `isNil` → `true`;
every other object answers `isNil` → `false`. An `ifNotNil:` block may take the
receiver as an argument (`anObject ifNotNil: [ :x | … ]`) or take none.
`ifNotNil:ifNil:` is the same test with the arms in the other order (bound
since 0.10.0). With literal blocks these four sends are compiled inline (see
*Inlined control messages* above) and test identity with nil, as Pharo's
compiler does: a class that defines its own `ifNil:` is reached only when the
blocks are not literals.

**Block loop protocol** — `whileTrue:`, `whileFalse:`, `whileTrue`,
`whileFalse` and `repeat` (an unbounded loop, exited by a non-local return).

---

## 7. Non-local return

`^ expression` inside a block returns from the block's **home method** — the
method activation in which the block was *textually* created — abandoning any
intervening computation. This is standard Smalltalk semantics.

```smalltalk
Foo >> firstEven: aCollection
  aCollection do: [ :x | x isEven ifTrue: [ ^ x ] ].
  ^ nil.
```

Here `^ x` returns from `firstEven:`, abandoning the `do:` loop and the
trailing `^ nil`. The `^` targets the home method even from arbitrary block
nesting depth (a `^` in a block in a block in a method still returns from the
method).

A `^` written directly in a method body (not inside a block) is an ordinary
method return.

A block that *falls off its end* without a `^` simply returns its last value
to whoever evaluated it — that is a local block return, not a method return.

### 7.1 Dead home

If a block outlives its home method — the home method has already returned, and
the block (an escaped closure) is then evaluated with a `^` inside it — the
non-local return has no live method to target. This is the **dead-home**
condition.

This signals a catchable **`BlockCannotReturn`** exception — a subclass of
`Error` — through the normal exception machinery, so an `on: Error do:` (or
`on: BlockCannotReturn do:`) handler catches it; the caught exception's
`messageText` reads `non-local return: the block's home method is not active on
this thread (it has returned, or the block runs in another actor or thread)`.
With no handler the run aborts; inside an actor it rejects that actor's `Future`.

Whether the home is alive is asked of the engines of the current thread, so a
`^` does not cross threads: a block with a `^` sent to another actor signals
`BlockCannotReturn` there even while its home method is still running, waiting
for the reply. The text names both cases for that reason.

---

## 8. Exceptions

protoST provides a Smalltalk-style exception protocol: a class hierarchy,
signalling, protected blocks, and handler actions.

### 8.1 The exception hierarchy

```
Exception                  (root; resumable)
  Error                    (NOT resumable)
    ArithmeticError
      ZeroDivide           (resumable)
    MessageNotUnderstood
    SubscriptOutOfBounds   (a bad index: #(1 2) at: 5)
    KeyNotFound            (Dictionary>>at: with an absent key)
    NotFound               (remove: of an absent element)
    BlockCannotReturn      (§7.1)
    ModificationForbidden  (at:put: on a String or a ByteArray; instVarNamed:put: on a block;
                            a refused instance-variable store: a set constant, an unequal
                            write-once value, a write to an immutable receiver; §4.13;
                            a write to a value, a value collection, a literal Array or
                            an Association; §4.14.7, §9.11, §2.9, §9.9)
    UnsetConstantError     (a constant read before it was set; §4.13.8)
    NonBooleanReceiver     (resumable; a loop condition that is not a Boolean; §6.4)
    TimeoutError           (a Future did not settle before its deadline; §10.3)
    InvalidArgument        (protoCore: a malformed argument, a wrong-typed operand; §8.7)
  Warning                  (resumable)
```

- **`Exception`** — the root. Resumable by default.
- **`Error`** — a serious fault. **Not resumable** — calling `resume:` on an
  `Error` is itself an error. `ZeroDivide` is the exception: as in Pharo it
  is resumable, so `[ (1 / 0) + 1 ] on: ZeroDivide do: [ :e | e resume: 5 ]`
  answers `6`.
- **`Warning`** — a non-fatal condition. Resumable.
- **`ModificationForbidden`** covers every write the runtime refuses. Since
  0.17.0 that includes an instance-variable assignment whose receiver is an
  immutable value (before, a plain `Error` without a class of its own), and
  every refusal of an instance-variable modifier (§4.13.5). Since 0.20.0 it
  also covers every write to a value (V13, §4.14.7), an in-place mutator sent
  to a value collection (VC1, §9.11), a write into a literal `Array` (VC4,
  §2.9) and `key:`, `value:` or `key:value:` on an `Association` (VC5, §9.9);
  the last three texts name what to send instead. It is an `Error`, so it is not
  resumable.
- **`UnsetConstantError`** (0.17.0) is signalled by a read of a constant that
  is still unset; `receiver` and `variableName` name the object and the
  constant (§4.13.8).

Users may subclass any of these: `Error subclass: #AppError.` A subclass
instance *is* an instance of its superclass for handler-matching purposes (an
`AppError` is caught by `on: Error do:`).

### 8.2 Signalling

```smalltalk
Error signal.                 "signal a bare Error"
Error signal: 'disk full'.    "signal an Error with a message text"
anExceptionInstance signal.   "signal an existing instance"
```

`signal` builds (or takes) an exception instance and searches the active
handler stack — innermost first — for a handler whose guard class matches the
exception's class. The matching handler runs (see [§8.4]).

If **no handler matches**, the exception's *default action* runs:

- `Error` — aborts the current activation (an actor rejects its `Future`; a
  script terminates with exit status 1). An uncaught error prints `error: `
  and its description — `AppError: too much` for a subclass of `Error`, the
  bare text for a plain `Error` or a `doesNotUnderstand:` — followed by one
  `at Class>>selector (file:line)` line per active method, innermost first
  (kernel methods included, with the path of their `lib/kernel/` file):

  ```
  error: AppError: too much
    at Acct>>check: (bank.st:6)
    at Acct>>withdraw: (bank.st:4)
    at <module> (bank.st:9)
  ```
- `Warning` — prints `Warning: <text>` and resumes with `nil`.
- `Exception` — the same as `Warning`: it prints its text and resumes with
  `nil`.

An exception carries at least `messageText` (set by `signal:` or via
`messageText:`); read it with `messageText`.

### 8.3 Protected blocks: `on:do:`

`[ protected ] on: ExceptionClass do: [ :ex | handler ]` evaluates the
`protected` block; if it signals an exception matching `ExceptionClass`, the
`handler` block runs with the exception instance bound to `:ex`.

```smalltalk
[ self risky ]
  on: Error
  do: [ :ex | Transcript show: ex messageText. ex return: nil ].
```

- If `protected` completes normally, `on:do:` yields its value.
- If a matching exception is signalled, `on:do:` yields whatever the handler
  decides (see [§8.4]).
- A non-matching exception propagates outward to the next enclosing handler.
- `on:do:on:do:` registers two guard/handler pairs in one construct:
  `[ ... ] on: E1 do: [ ... ] on: E2 do: [ ... ]`. It is a protoST extension
  (Pharo has no `on:do:on:do:`). The pairs are searched in written order,
  `E1` first, as the clauses of a try/catch: `[1/0] on: ZeroDivide do: [:e |
  1] on: Error do: [:e | 2]` answers `1`, with the pairs swapped `2`, and an
  exception the first guard does not match goes to the second. As in a
  try/catch, the pairs of one construct do not catch each other: what one
  handler signals, or passes with `pass` / `outer`, goes past both pairs to
  an enclosing handler. (Until 0.9.0 the second pair was searched first, and
  a handler's signal was caught by its sibling.)

While a handler block runs, its own handler entry (and any inner ones) are
disabled — a `signal` inside a handler is caught by an *outer* handler, never
by itself.

### 8.4 Handler actions

The handler block runs with the signalling computation still on the stack.
What the handler does determines whether — and how far — to unwind:

| Action | Effect |
|--------|--------|
| handler falls off its end | `on:do:` yields the handler block's last value; the protected computation after the `signal` is abandoned. |
| `ex return: v` | `on:do:` yields `v`; the protected computation is abandoned. |
| `ex resume: v` | `signal` *returns* `v`; the protected computation **continues** from the `signal` point. Only valid for a resumable exception: otherwise it signals `IllegalResumeAttempt` in the handler (§8.6). |
| `ex resume` | as `resume: nil`. |
| `ex retry` | the protected block is re-evaluated from the start. |
| `ex retryUsing: aBlock` | `aBlock` becomes the protected block of the handler's `on:do:` and is evaluated in its place, under the same handlers (a later `retry` evaluates `aBlock` again), as in Pharo. |
| `ex pass` | yield to the enclosing handler, as if this one had not handled the exception: the next matching enclosing handler runs (if none, the default action). A resumption **resumes the `signal`**; any other outcome unwinds through this handler. `pass` never answers. |
| `ex outer` | evaluate the enclosing handler (or, with none, the default action) and, if it resumes, **answer the resumption value here**, inside this handler, which continues. If it returns, retries or unwinds, the unwind passes through this handler and `outer` does not answer. For a non-resumable exception `outer` is `pass`. |

```smalltalk
"resume: — continue past the signal"
[ Warning signal: 'low ink'. 'done' ]
  on: Warning
  do: [ :ex | ex resume: nil ].          "=> 'done'"

"retry — re-run the protected block"
[ self attempt ]
  on: Error
  do: [ :ex | ex retry ].
```

`outer` and `pass` run the enclosing handler *in place*, on top of the handler
that sends them, as Pharo does (`Exception>>outer`, `pass` and
`resumeUnchecked:`). They differ in where a resumption goes: under `outer` it
answers the value inside the handler, which continues; under `pass` it resumes
the `signal`. Under either, the enclosing handler's `return:`, `retry` or
falling off its end unwinds through the handler that sent it, so that
handler's `ensure:` blocks run after the enclosing handler, not before.

```smalltalk
"outer — ask the enclosing handler, then continue here"
[ [ Warning signal: 'w'. 'body' ]
    on: Warning
    do: [ :ex | (ex outer + 1) printString , ' from the inner handler' ] ]
  on: Warning
  do: [ :ex | ex resume: 41 ].           "=> '42 from the inner handler'"
```

```smalltalk
"pass — the enclosing handler's resumption resumes the signal"
[ [ (Warning signal: 'w') + 1 ]
    on: Warning
    do: [ :ex | ex pass. 'never reached' ] ]
  on: Warning
  do: [ :ex | ex resume: 41 ].           "=> 42"
```

With no enclosing handler, `outer` answers the default action's value for a
resumable exception (`nil` for an unhandled `Warning`, after its text is
printed; §8.2), and for an `Error` the default action ends the activation,
as for any unhandled `Error`. Handlers belong to the thread that runs the
code (§10), so the search never crosses an actor message: inside an actor
method `outer` sees only the handlers of that method's activation, and an
`Error` it does not handle rejects the message's Future, which `wait`
re-signals in the caller. The same holds when a waiting actor's thread runs
another actor's message meanwhile: that message sees neither the waiting
actor's handlers nor the handler blocks it is running, so an exception the
two share has no active handler there.

Because the enclosing handler runs on top of the one that sends `pass` or
`outer`, a chain of handlers that each pass outward uses one nested engine
per handler on top of the signalling stack, as Pharo's context stack does.
Such a chain reaches the engine nesting limit (D38) at about half the depth
of a plain recursion: about 500 levels of handlers that pass a resumed
`Warning` (995 before 0.10.0, when `pass` unwound first). The limit is the
usual catchable `Error`, delivered once to the handler that could not
start.

### 8.5 `ensure:` and `ifCurtailed:`

`ensure:` and `ifCurtailed:` register cleanup blocks that run during unwinding:

- `[ block ] ensure: [ cleanup ]` — `cleanup` runs **whether `block` completes
  normally or is abandoned** by an unwind.
- `[ block ] ifCurtailed: [ cleanup ]` — `cleanup` runs **only on an abnormal
  exit** (an unwind passing through), not on normal completion.

```smalltalk
[ file write: data ] ensure: [ file close ].
```

### 8.6 Resumability

Resumability is answered by `isResumable`: `Exception`, `Warning` and
`ZeroDivide` are resumable, `Error` and its other subclasses are not, and a
class may override `isResumable` (`MyException >> isResumable ^ false`, the
ANSI way to declare a non-resumable exception); `resume:` and the default
action ask the method, so the override is honoured. A `resume:` on a
non-resumable exception signals `IllegalResumeAttempt` inside the handler
that tried it, as in Pharo; like Pharo's it is an `Exception`, not an
`Error` (catch it with `on: IllegalResumeAttempt do:` or `on: Exception
do:`), it is itself not resumable, and unhandled it ends the activation with
`cannot resume a non-resumable exception`. The default action of an
unhandled exception that is not resumable ends the activation, as an
`Error`'s does. An exception translated from a native C++ exception (see [§8.7]) is
forced non-resumable, because the native stack between its origin and the
catch is already gone, and so is a foreign exception (a module's error type,
another language's exception). An error protoCore raises keeps its class's
resumability: `resume: v` on a `ZeroDivide` answers `v` as the result of the
native call that failed — the primitive, or the whole module method.

### 8.7 Errors from protoCore, from modules and from other languages

Every language on protoCore raises the same C++ exception,
`proto::ProtoException`, carrying the thrown value, and every handler selects
by the value's **prototype chain** (protoCore `docs/EXCEPTIONS.md`). For
protoST that means:

**A module's error type is caught by naming it.** A module written in C++ or
in another language defines its error types as protoCore objects and raises
instances of them. Import the module and name the type in `on:do:`; the
handler matches when the type is on the raised value's prototype chain, as for
a protoST class, and receives the very value that was raised:

```smalltalk no-run
geo := Import from: 'example/geometry'.
[geo circleArea(-1)] on: geo NegativeRadius do: [:e | e messageText].
    "=> 'circleArea: the radius -1.000000 is negative'"
[geo circleArea(-1)] on: geo GeometryError do: [:e | e name].   "the base type"
    "=> 'NegativeRadius'"
[geo triangleArea(1, 2, 10)] on: ZeroDivide, geo GeometryError do: [:e | 'set'].
```

Such a *foreign* exception is not a subclass of `Error`: `on: Error do:` does
not select it, and a handler for an unrelated type lets it pass.

**`on: Exception do:` is the catch-all.** `Exception` is the root of the signal
hierarchy, and a handler for it catches *every* signalled value: a protoST
exception, a module's error type, another language's exception, and a value
that is not an exception at all (a module or another language may raise a
SmallInteger or a plain object):

```smalltalk no-run
[geo circleArea(-1)] on: Exception do: [:e | e messageText].
    "=> 'circleArea: the radius -1.000000 is negative'"
[raising raiseInteger()] on: Exception do: [:e | e].     "=> 42"
[[geo circleArea(-1)] on: Error do: [:e | 'Error']]
    on: Exception do: [:e | 'only Exception catches it'].
```

`on: Error do:` catches protoST's errors and protoCore's own errors (below),
which are `Error`s; it is the form for "a fault of this program", and
`on: Exception do:` the form for "anything at all". It is also a member of an
exception set (`ZeroDivide, Exception`). While its handler runs, it answers the Exception protocol —
`messageText` (its `message` attribute), `description`, `return:`, `retry`,
`pass`, `outer`, `signal` — and its own attributes as unary sends (`e name`,
`e message`). It is never resumable: `resume:` signals an `Error`. No handler
taking it, it **leaves the program unchanged**: the C++ embedder, or the
language that called protoST, receives the same `ProtoException`, and the
`protost` command prints its `name` and `message`
(`error: NegativeRadius: circleArea: the radius -1.000000 is negative`) and
exits with status 1.

**protoCore's own errors arrive as protoST classes.** protoCore raises its
failures through the error factory protoST installs in its space, so they are
caught by protoST's names wherever they happen — in a primitive or inside a
module's method:

| protoCore error (`ProtoErrorKind`) | protoST class | Resumable |
|---|---|---|
| `DivisionByZero` — integer division or modulo by zero | `ZeroDivide` | yes |
| `Overflow` — an integer that does not fit the representation asked for | `ArithmeticError` | yes |
| `InvalidArgument` — an unparsable integer literal, a radix outside 2..36, a negative shift | `InvalidArgument` | no |
| `TypeMismatch` — an integer operation on a value that is not an integer | `InvalidArgument` | no |
| `ArityMismatch` — more positional arguments than the method's parameters | `Error` | no |

The instance carries protoCore's message as its `messageText`. protoST's own
numeric primitives raise their division by zero the same way, so
`[10 // 0] on: ZeroDivide do: [...]` and a division by zero inside a module
are the same `ZeroDivide`.

**A C++ exception is a module defect.** A `std::exception` (or anything else
that is not a `ProtoException`) thrown by a primitive or a module method is
translated at the native boundary into a non-resumable `Error` whose
`messageText` is the exception's `what()`, so it can still be caught by
`on: Error do:`.

**An unhandled protoST error leaves as a `ProtoException`.** An `Error` no
handler takes ends the activation (§8.2); to a C++ embedder, or to another
language that loaded a protoST module, it arrives as a `proto::ProtoException`
whose value is the exception object itself, selected there by its prototype
chain (`isInstanceOf(context, Error)`).

The top levels — the `protost` command, the REPL, `-e`, the debugger, an
actor's worker thread and a `Future` callback — report an uncaught exception
of any kind (with its `at` trace when protoST raised it) instead of
terminating the process.

### 8.8 Scoped values: a binding for the extent of a block

A **`ScopedValue`** (0.19.0) is a value bound for the dynamic extent of a
block and read without signalling anything. A library uses it to know that it
runs inside a scope its caller opened, without any handler of the application
seeing the question, as a resumable notification answered by a handler would
let it see (`on: Exception do:` catches every signal, §8.7).

```smalltalk
Smalltalk at: #Extracting put: (ScopedValue default: false).

Object subclass: #Index.
Index >> keyOf: anObject
  ^ Extracting value: true during: [ anObject key ].
Index >> checkNotExtracting
  Extracting value ifTrue: [ ^ self error: 'a read inside a key extractor' ].

Extracting value.                                   "=> false"
Extracting value: true during: [ Extracting value ] "=> true"
```

| Message | Answer |
|---------|--------|
| `ScopedValue new` | a new scoped value whose default is `nil` |
| `ScopedValue default: anObject` | a new scoped value whose default is `anObject` (an instance of the receiver, built by `new`, so a subclass works) |
| `value: anObject during: aBlock` | evaluates `aBlock` with the receiver bound to `anObject`, and answers the block's value |
| `value` | the innermost binding visible here, or the default |
| `default` | the default |

A scoped value is never assigned: a binding changes only by binding again in
an inner block, and the default is fixed when the instance is made. An
instance is therefore an immutable definition that any number of actors may
share; each binding lives on the thread that made it, never in the instance.

**A binding is visible exactly where a handler established at the same point
would be eligible:**

- **The extent.** A binding is visible to the code that runs while its block
  is being evaluated: the block, every method and block it calls
  synchronously (a self-send inside an actor included, §10.5) and the
  primitives it calls. The innermost binding of a scoped value wins.
- **Every exit ends it**: a normal return, an exception that unwinds through
  the block (a handler's `return:` or fall-through, an unhandled `Error`), a
  non-local return out of it (§7), a `retry` or `retryUsing:` of a handler
  outside it, a `resume:` that abandons it.
- **A handler block sees the bindings of its `on:do:`**, not those its
  protected block made between the `on:do:` and the `signal`, as it sees
  none of the handlers disabled while it runs (§8.3); the bindings the
  handler block makes are visible to it. `outer` and `pass` run the
  enclosing handler with the bindings of its own `on:do:`, and when a
  handler resumes, the protected block continues with its own bindings. So a
  library scope opened inside a protected block is never seen by an
  application handler outside it. Pharo's handler blocks run on top of the
  signal and see its bindings; this is one of the differences recorded as
  deviation D73.
- **`ensure:` and `ifCurtailed:` blocks** run during an unwind with the
  bindings of the point where they were written: the bindings inside them
  have already ended.
- **Another actor's code sees none of them.** A message sent to an actor
  (another actor or the sender itself, through its proxy) runs in its own
  turn with no binding: a message does not carry the sender's bindings, so
  what the receiver sees never depends on who sent it last. A library that
  needs the value there passes it as an argument. The same holds for another
  actor's message run on the thread of an actor that waits inside a block
  (§10.4), for a `thenDo:` / `catch:` callback (§10.3), for a timer's
  settle, for a send from another language into protoST, and for an
  expression the debugger evaluates: exactly the places where the handlers
  below are not visible either.

```smalltalk
s := ScopedValue new.
s value: #outer during: [
    [ s value: #inner during: [ Error signal: 'x' ] ]
        on: Error do: [ :e | s value ] ].        "=> #outer"
```

Reading `value` costs a walk of the current thread's visible bindings
(normally none to a few) and, when none binds the receiver, one read of the
default. It allocates nothing and signals nothing. `value:during:` costs
about what `ensure:` costs. A wait inside the block of `value:during:` blocks
its worker instead of suspending the actor, as a wait inside any block a
primitive evaluates does (§10.4), so a suspended actor never holds a
binding.

---

## 9. Collections

protoST provides a Smalltalk collection hierarchy built on protoCore's
structural-sharing primitives.

```
Collection                    (abstract — the shared iteration protocol)
  SequenceableCollection      (abstract — ordered, integer-indexed)
    Array                     fixed-size, indexed
    OrderedCollection         growable, indexed
      SortedCollection        kept in order by a sort block
    Interval                  lazy arithmetic sequence
    ValueSequence             a value: immutable, updates answer new ones (§9.11)
  HashedCollection            (abstract)
    Set                       deduplicating
    Bag                       counts duplicates
    Dictionary                key -> value map
    ValueMap                  a value: key -> value, updates answer new ones (§9.11)
    ValueSet                  a value: distinct elements, updates answer new ones (§9.11)
```

`Association` (a key/value pair) is a direct child of `Object`, not a
collection. Every collection above is a mutable wrapper except
`ValueSequence`, `ValueMap` and `ValueSet`, which are values (§9.10, §9.11).

### 9.1 Indexing

Sequenceable collections are **1-indexed**: `at: 1` is the first element.
`#(10 20 30) at: 2` evaluates to `20`. An out-of-range index signals a
`SubscriptOutOfBounds` error catchable by `on:do:`.

### 9.2 The iteration protocol

These messages are defined on `Collection` and inherited by every collection:

| Selector | Meaning |
|----------|---------|
| `do:` | evaluate the block for each element; returns the receiver |
| `collect:` | a new collection of the block's results |
| `select:` | a new collection of elements for which the block is `true` |
| `reject:` | a new collection of elements for which the block is `false` |
| `detect:` | the first element for which the block is `true`; signals an `Error` if none |
| `detect:ifNone:` | as `detect:`, but evaluates the fallback block when none matches |
| `inject:into:` | fold: `inject: seed into: [ :acc :each | ... ]` |
| `do:separatedBy:` | `do:`, running the separator block between elements |
| `count:` | the number of elements satisfying the block |
| `anySatisfy:` | `true` if any element satisfies the block |
| `allSatisfy:` | `true` if every element satisfies the block |
| `,` | concatenation — a new collection of both operands' elements |
| `asArray` | an `Array` copy of the receiver |
| `size` | the element count |
| `isEmpty` / `notEmpty` | emptiness tests |
| `species` | the class used to build derived collections |

```smalltalk
#(1 2 3 4) size                                  "=> 4"
sum := 0.
#(1 2 3) do: [ :e | sum := sum + e ].
sum                                              "=> 6"
(#(1 2 3 4) collect: [ :e | e * e ])             "=> #(1 4 9 16)"
(#(1 2 3 4) select: [ :e | e isEven ])           "=> #(2 4)"
(#(1 2 3 4) inject: 0 into: [ :a :e | a + e ])   "=> 10"
(#(3 1 4 1) detect: [ :e | e > 2 ])              "=> 3"
(#(1 2) , #(3 4))                                "=> #(1 2 3 4)"
```

`collect:`, `select:`, `reject:` produce a collection of the receiver's
*species* (an `Array` from an `Array`, an `OrderedCollection` from an
`OrderedCollection`, a `Set` from a `Set`, a `Bag` from a `Bag`).

### 9.3 `Array`

A fixed-size, integer-indexed collection. Created from a literal (`#( ... )` or
`{ ... }`) or from class-side constructors:

| Operation | Meaning |
|-----------|---------|
| `Array new: n` | a new Array of `n` `nil`s |
| `Array withAll: aCollection` | a new Array copying another collection |
| `Array with: a` … `with:with:with:with:` | a new Array of the given elements |
| `at:` / `at:put:` | read/write a slot (`at:put:` returns the stored value) |
| `size`, `do:`, `isEmpty`, `notEmpty` | as the protocol |

An `Array`'s *size* is fixed; `at:put:` replaces an existing slot but does not
grow the array.

### 9.4 `OrderedCollection`

A growable, integer-indexed collection.

| Operation | Meaning |
|-----------|---------|
| `OrderedCollection new` | a new empty collection |
| `OrderedCollection withAll: aColl` | a new collection copying another |
| `add:` / `addLast:` | append an element (returns the argument) |
| `addFirst:` | prepend an element |
| `addAll:` | append every element of another collection |
| `removeFirst` / `removeLast` | remove and return an end element |
| `remove:` | remove a matching element; signals `NotFound` if absent |
| `remove:ifAbsent:` | as `remove:`, with a fallback block |
| `at:` / `at:put:`, `first`, `last`, `size`, `do:` | as expected |

```smalltalk
| oc |
oc := OrderedCollection new.
oc add: 1; add: 2; add: 3.
oc removeFirst.        "=> 1; oc now holds 2 3"
oc size.               "=> 2"
```

#### 9.4.1 Replacing a range (`Array` and `OrderedCollection`)

| Selector | Effect |
|----------|--------|
| `replaceFrom: i to: j with: aCollection` | writes the elements of `aCollection` over elements `i`..`j`; `aCollection` must hold exactly `j - i + 1` elements; answers the receiver |
| `replaceFrom: i to: j with: aCollection startingAt: k` | the same, taking the `j - i + 1` elements of `aCollection` that begin at its element `k`; `aCollection` may be longer |
| `copyReplaceFrom: i to: j with: aCollection` | answers a new collection of the receiver's species with elements `i`..`j` replaced by every element of `aCollection`, of any size; the receiver is unchanged |

The rules, for the three (`SortedCollection` keeps its order, so it refuses
both `replaceFrom:…` selectors with `Error`, as it refuses `at:put:`; its
`copyReplaceFrom:to:with:` answers an `OrderedCollection`):

- The range is inside the receiver: `1 <= i <= size + 1` and
  `i - 1 <= j <= size`. `j = i - 1` is the empty range before element `i`:
  `copyReplaceFrom:to:with:` inserts there (`i = size + 1` appends), and
  `replaceFrom:to:with:` accepts it with an empty replacement. Any other range
  signals `SubscriptOutOfBounds`.
- With `startingAt: k`, the elements `k`..`k + j - i` lie inside the
  replacement, or `SubscriptOutOfBounds` is signalled.
- The range is checked before the replacement is read, so a call with both a
  bad range and a replacement of the wrong size signals
  `SubscriptOutOfBounds` (Pharo checks the size first).
- A replacement of the wrong size for `replaceFrom:to:with:` signals `Error`.
  An index that is not an `Integer` signals `Error`.
- The replacement is a sequence: an `Array` or `OrderedCollection` (or a
  subclass), a `ValueSequence` or an `Interval`. Any other collection (`Set`,
  `Bag`, `Dictionary`, `ValueMap`, `ValueSet`, a `String`, a `ByteArray`, a
  user collection) signals `InvalidArgument`, whose text ends
  `send it asArray first`: it has no order of its own to write. Anything that
  is no collection, a class object included, signals `InvalidArgument` too.
- The replacement is read before anything is written, so the receiver may be
  its own replacement. A refused or failed replacement writes nothing.
- Each send builds one new store from protoCore slices: the elements outside
  the range are shared, not copied, and reading the replacement creates no
  mutable object. When the replacement is an `Array`, `OrderedCollection`
  or `ValueSequence` the cost is O(log n).

A literal `Array` refuses both `replaceFrom:…` selectors (§2.9); its
`copyReplaceFrom:to:with:` answers a writable `Array`. A `ValueSequence`
refuses them too (§9.11.1) and answers a new `ValueSequence` to
`copyReplaceFrom:to:with:`. `Interval` and `String` understand none of the
three (a `String` has `copyReplaceAll:with:`; `ByteArray` has its own
`copyReplaceFrom:to:with:`).

```smalltalk
| a |
a := {1. 2. 3. 4. 5}.
a replaceFrom: 2 to: 3 with: #(20 30).
a                                                        "=> #(1 20 30 4 5)"
a replaceFrom: 4 to: 5 with: #(7 8 9) startingAt: 2.
a                                                        "=> #(1 20 30 8 9)"
(#(1 2 3) copyReplaceFrom: 2 to: 2 with: #(7 8))         "=> #(1 7 8 3)"
(#(1 2 3) copyReplaceFrom: 4 to: 3 with: #(4))           "=> #(1 2 3 4)"
(#(1 2 3) copyReplaceFrom: 1 to: 2 with: #())            "=> #(3)"
```

### 9.5 `Interval`

A **lazy** arithmetic sequence — it stores `start`, `stop`, and `step` and
computes elements on demand; it has no backing store. Created with `to:` /
`to:by:` on a number:

```smalltalk
1 to: 10            "the Interval 1,2,...,10"
1 to: 10 by: 2      "the Interval 1,3,5,7,9"
```

Supports `do:`, `at:`, `first`, `last`, `size`, `isEmpty`, `notEmpty` and the
inherited iteration protocol. An `Interval` with native bounds (SmallInteger
bounds and step, at least two elements, a stop the stride reaches exactly) is
immutable and making it creates no mutable object; its `copy` is another
`Interval`, immutable too. Reflection cannot write it either:
`instVarNamed:put:` signals `ModificationForbidden` (up to 0.19.3 it wrote
the name), while `instVarNamed:` still reads.

Every other range (empty or single-element, an inexact stride, Float,
Fraction or LargeInteger bounds) is a `NumericInterval`, the kernel's
`Interval` subclass that keeps its bounds in the instance variables `start`,
`stop` and `step`. Since 0.20.1 it is immutable as well: `to:`, `to:by:`,
`from:to:by:`, its `copy` and `shallowCopy` (another `NumericInterval`) and
`NumericInterval basicNew` (without bounds) make no mutable object, and
`instVarNamed:put:` on one is refused in the same way (up to 0.20.0 it wrote
the variable). So is `setFrom:to:by:` on `NumericInterval basicNew`, the
way Pharo-style code fills a range it allocated: build one with
`from:to:by:` (or `to:by:`) instead. Since 0.20.2 the `Fraction`s a
Fraction range's `size` and elements compute are born immutable too (D84). An instance of a program's subclass of `Interval` or
`NumericInterval` is an ordinary mutable object.

No copy of either is writable (0.20.1, S59). A super send from a program's
extension method skips the kernel's `shallowCopy` and reaches `Object`'s,
which answers an immutable receiver itself; `Object`'s `deepCopy` reached
the same way, and the private `__copyWithInstVarValues:`, answer another
immutable `NumericInterval` built as `from:to:by:` builds it (an `Interval`
declares no instance variable, so for it they answer the receiver). Up to
0.20.0 those routes answered a writable copy. A mutable instance (of a
program's subclass, say) keeps its ordinary copies.

`basicNew` answers the immutable empty form by every route (0.20.1, S61):
sent to `Interval` or `NumericInterval`, and through a class-side
extension method's `super basicNew`, which skips the class's own `basicNew`
and reaches the generic allocator (up to 0.20.0 that route answered a
writable instance). The same holds for `Association` (§9.9) and the value
collections (§9.11). `newChild`, the prototype derivation a class
declaration sends to the superclass, still answers an ordinary mutable
child (STATUS D81). A program's subclass stays mutable: its `basicNew`, by
every route, makes an ordinary instance of the subclass. Its `new` does
not: `Interval class >> new` answers `from: 1 to: 0`, a kernel
`NumericInterval`, whatever the receiver (STATUS S63).

```smalltalk
[(1 to: 5) instVarNamed: 'zork' put: 9] on: ModificationForbidden do: [:e | e messageText].   "=> 'instVarNamed:put: cannot write the instance variable ''zork'' of an Interval: the receiver is immutable; nothing was written'"
[(1 to: 0) instVarNamed: 'stop' put: 9] on: ModificationForbidden do: [:e | e messageText].   "=> 'instVarNamed:put: cannot write the instance variable ''stop'' of a NumericInterval: the receiver is immutable; nothing was written'"
[NumericInterval basicNew setFrom: 1 to: 2 by: 1] on: ModificationForbidden do: [:e | #refused].   "=> #refused"
((1 to: 10 by: 4) __copyWithInstVarValues: #(5 50 5)) printString   "=> '(5 to: 50 by: 5)'"
```

### 9.6 `Set`

A deduplicating hashed collection — adding an element already present is a
no-op.

| Operation | Meaning |
|-----------|---------|
| `Set new`, `Set withAll: aColl` | construction |
| `add:` | add (no-op if already present) |
| `remove:` / `remove:ifAbsent:` | remove an element |
| `includes:` | membership test |
| `size`, `do:` | as expected |

> **Which equality decides membership.** `=`, with `==` as a fast path. "Already
> present" in a `Set`, "the same key" in a `Dictionary` and "the same element"
> in a `Bag` all mean the same thing, and they mean what `=` means everywhere
> else in the language. Two consequences are worth stating because they are the
> ones people trip over:
>
> - **Numbers compare across the tower.** §12.2 says `2 = 2.0`, so a `Set`
>   holding `1` includes `1.0`, adding both leaves one element, and
>   `aDictionary at: 1 put: x` is read back by `at: 1.0`. Storing under an equal
>   key of another kind replaces the value and keeps the key already stored.
> - **A NaN is found only by identity.** §12.2 also says `Float nan = Float nan`
>   is false, so a NaN can never be found by value. The `==` fast path means the
>   very NaN object a collection holds is still found; a *different* NaN object
>   is a different element. `Set new add: Float nan; add: Float nan; yourself`
>   therefore has two elements.
>
> A class that overrides `=` must override `hash` to match, as in any Smalltalk:
> the collections group elements by `hash` and only then compare with `=`, so two
> objects that are `=` but hash differently will both be stored.

> **Iteration order is unspecified.** `do:`, `keysDo:`, `valuesDo:`,
> `keysAndValuesDo:`, `associationsDo:`, `keys`, `values`, `associations`,
> `collect:`, `select:`, `detect:` and `asArray` visit a hashed collection in an
> order that depends on the elements' hashes and is not the insertion order.
> It is stable within one run for one collection, and nothing more is promised —
> in particular it may differ between runs and between releases. `detect:`
> answering "the first element" (§9.2) is therefore only meaningful on a
> sequenceable receiver. Use an `OrderedCollection` when the order matters.
> A `Bag` is the exception: it stores one slot per occurrence and `do:` visits
> them in the order they were added.

### 9.7 `Bag`

A counting hashed collection — it records how many times each element was
added.

| Operation | Meaning |
|-----------|---------|
| `Bag new`, `Bag withAll: aColl` | construction |
| `add:` | add one occurrence |
| `add:withOccurrences:` | add `n` occurrences |
| `remove:` / `remove:ifAbsent:` | drop one occurrence |
| `occurrencesOf:` | the count of an element |
| `includes:`, `size`, `do:` | `size` counts occurrences; `do:` visits each occurrence |

Element equality is the rule stated in §9.6. Unlike `Set` and `Dictionary`, a
`Bag` keeps its occurrences in the order they were added, and `do:` visits them
in that order.

### 9.8 `Dictionary`

A map from arbitrary object keys to values.

| Operation | Meaning |
|-----------|---------|
| `Dictionary new` | a new empty dictionary |
| `at:put:` | store a key/value (returns the value) |
| `at:` | the value for a key; an absent key signals `KeyNotFound` |
| `at:ifAbsent:` | the value, or the fallback block's value if absent |
| `at:ifAbsentPut:` | the value, computing and storing the fallback if absent |
| `removeKey:` / `removeKey:ifAbsent:` | remove a key |
| `includesKey:` | key-presence test |
| `keys` / `values` / `associations` | collections of the parts |
| `keysDo:` / `valuesDo:` / `keysAndValuesDo:` / `associationsDo:` | iteration variants |

```smalltalk
| d |
d := Dictionary new.
d at: #one put: 1.
d at: #two put: 2.
d at: #one.                  "=> 1"
d at: #three ifAbsent: [ 0 ] "=> 0"
d includesKey: #two.         "=> true"
```

Keys may be symbols, strings, integers, or other objects. Two keys are the same
key when they are `=`, by the rule in §9.6 — so a key `1` is found as `1.0` —
and the entries are visited in the unspecified order §9.6 describes. A key whose
value is `nil` is still a key: `includesKey:` answers `true` for it and `at:`
answers `nil` rather than signalling.

### 9.9 `Association`

An `Association` is a key/value pair, produced by the `->` binary operator:

```smalltalk
#name -> 'Ada'        "an Association whose key is #name, value is 'Ada'"
```

It responds to `key` and `value`, and `=` compares both (`hash` agrees with
it).

**An `Association` is a value** (STATUS D77). Every one the kernel makes is
born immutable, with its key and value written once: `->`,
`Association key:value:`, `Association new` and `Association basicNew` (key
and value `nil`), `associations`, `associationsDo:` and the MessagePack
decoder. Making one creates no protoCore mutable. `copy` and `shallowCopy`
answer the receiver, and `deepCopy` answers a new `Association` of the deep
copies of key and value, as for value classes and value collections. A
super send from a program's extension method that reaches `Object`'s
`shallowCopy` or `deepCopy` answers the receiver too (0.20.1, S59; up to
0.20.0 a writable copy), and so does the generic copy of a value collection.
`withKey:` and `withValue:` answer a new `Association` and leave the
receiver unchanged; `key:`, `value:` and `key:value:` signal
`ModificationForbidden`, never a silent no-op:

```smalltalk
((1 -> 2) withValue: 3) value                        "=> 3"
| a | a := 1 -> 2. a copy == a                       "=> true"
((1 -> 2) withKey: 0) printString                    "=> '0->2'"
[(1 -> 2) value: 3] on: ModificationForbidden do: [ :e | e messageText ]  "=> 'an Association is a value: value: cannot change it; answer a new one with withValue:'"
[(1 -> 2) key: 3 value: 4] on: ModificationForbidden do: [ :e | e messageText ]  "=> 'an Association is a value: key:value: cannot change it; answer a new one with ->'"
```

`key:` names `withKey:` in the same way. This differs from Pharo, whose
`Association` is mutable because its dictionaries hold their associations.
protoST's `Dictionary` never held them (it holds a protoCore map, and
`associations` makes fresh ones), so a write into an `Association` never
reached a dictionary: nothing a dictionary does changes.

`Association basicNew` answers `nil -> nil` by every route, a class-side
extension method's `super basicNew` included (0.20.1, S61; up to 0.20.0
that route answered a writable `Association`); `Association newChild`, the
prototype derivation a class declaration sends, answers an ordinary
mutable child (STATUS D81).

The refusal is by representation, not by class: an instance of a **user
subclass** of `Association` made with `new` (or `basicNew`) through its own
class is an ordinary mutable instance, and `key:`, `value:` and `key:value:`
write it (its `copy`, `shallowCopy` and `deepCopy` are the ordinary ones).
`withKey:` and `withValue:` on such an instance answer a plain `Association`,
a value, not an instance of the subclass:

```smalltalk
Association subclass: #Slot instanceVariableNames: ''.
(Slot new key: #a value: 1; value: 2; yourself) value  "=> 2"
```

### 9.10 Mutable wrappers and values

protoCore's own collections are immutable: a protoCore list or map is never
changed, and every "change" answers a new one that shares structure with the
old (structural sharing, O(log n) per change). protoST offers two kinds of
collection over them.

A **mutable wrapper** (`Array`, `OrderedCollection`, `Set`, `Bag`,
`Dictionary`) is a mutable object that holds an immutable snapshot (a literal
array `#( ... )` is the exception: an immutable `Array` that refuses writes,
§2.9). A
mutating operation (`add:`, `at:put:`, `removeFirst`, …) replaces the
wrapped snapshot with the new one protoCore answers: copy-on-write, no full
rewrite. The wrapper's identity is stable across mutations, and every holder
of it sees each change. Being a mutable, it is registered in protoCore's
global mutable table on its first write, and every write publishes a new
state there.

A **value** collection (`ValueSequence`, `ValueMap`, `ValueSet`, §9.11) is
the snapshot itself,
exposed as an immutable object. It never changes: an update (`with:`,
`withAt:put:`, `withoutAt:` …) answers a new value, and an in-place mutator
(`add:`, `at:put:` …) signals `ModificationForbidden` naming the update to
use. A value needs no lock or proxy to be shared between actors or threads,
and makes no entry in the mutable table.

Converting between the two kinds shares the snapshot and copies no element:
`anArray asValueSequence`, `aValueSequence asArray`, `aDictionary
asValueMap`, `aValueMap asDictionary`, `aSet asValueSet` and `aValueSet
asSet` are each one new object (§9.11.5). A later write into the mutable
collection replaces its own snapshot and never reaches the value.

```smalltalk
| a v |
a := Array withAll: #(1 2 3).
v := a asValueSequence.
a at: 1 put: 99.
v first                                          "=> 1"
```

A **literal array** `#( ... )` is an `Array` born immutable (D76, §2.9): it
holds its snapshot as a value does and makes no entry in the mutable table,
but it is still an `Array` (`#(1 2) class == Array`), not a value
collection. Its writers `at:put:`, `sort`, `sort:`, `replaceFrom:to:with:`
and `replaceFrom:to:with:startingAt:` (§9.4.1) signal
`ModificationForbidden` (`a literal Array is read-only: … ; send copy for a
writable Array`); `copy` answers a mutable wrapper with the same snapshot.

```smalltalk
| a |
a := #(3 1 2) copy.
a sort.
a                                                "=> #(1 2 3)"
#(3 1 2) asValueSequence first                   "=> 3"
```

A `String` is not wrapped either: strings are immutable values (D34), and
`aString at: 1 put: $x` signals `ModificationForbidden`. Build strings with
`,`, `WriteStream on: String new`, `String new: n withAll: $c` or
`copyReplaceAll:with:`.

### 9.11 Value collections

A value collection is an immutable protoCore object holding the same
snapshot a mutable collection holds, with an update protocol that answers new
values. It is the collection counterpart of a value class (§4.14): a value
class whose field holds a value collection is immutable all the way down.

Three rules hold for every value collection:

- **The receiver never changes.** Each update answers a new value of the
  receiver's class.
- **The identity rule.** An update that changes nothing answers the receiver
  itself and allocates nothing: `withAt: i put: x` where element `i` is
  already `==` to `x`, `without:` of an absent element, `withAll:` of an empty
  collection.
- **Mutators are refused.** Every selector that changes a collection in place
  signals `ModificationForbidden` with a text that names the update to use;
  a refusal is never a silent no-op.

A value collection cannot be subclassed: `subclass:` and `valueSubclass:` on
one, and `newChild` (the prototype derivation), signal `ValueSequence cannot
be subclassed; hold one in a field of a value class instead` (`ValueMap` and
`ValueSet` alike). `basicNew` answers the empty value collection, as
`new` does, by every route: a class-side extension method's `super
basicNew` too (0.20.1, S61; up to 0.20.0 it answered a writable object).
A program that wants
a named kind of sequence or map holds one in a field of a value class. The
three names are reserved: `Object subclass: #ValueMap` signals the same
error.

**Measured cost.** Each figure below is the number of protoCore cells one
operation allocates, read from `ProtoContext::allocatedCellsCount` (unit
case `ValueCollections: cells per operation`, protoCore 3.7.2; cells are
64 bytes). The birth of a value-collection object from its template, **W**,
is **1 cell**: `ValueSequence new` is 2 (W and the empty list),
`ValueSequence with: 1 with: 2` is 2 too (the two elements sit inline in
the list cell). A value-class birth is 1 cell with 2 fields and 2 with 6,
and `withX:` on the 2-field value is 1. None of them makes a mutable.

| Operation | n = 2 | n = 5 | n = 100 | n = 10 000 |
|---|---|---|---|---|
| `ValueSequence withAt:put:` (the middle element) | 2 | 2 | 5 | 8 |
| `ValueSequence with:` | 2 | 3 | 3 | 3 |
| `ValueSequence withoutAt:` (the middle element) | 2 | 2 | 7 | 13 |
| `ValueMap withAt:put:` of a new key | 3 | 8 | 12 | 19 |
| an update that changes nothing (identity rule) | 0 | 0 | 0 | 0 |
| `anArray asValueSequence` (shares the snapshot) | 1 | 1 | 1 | 1 |

The same write on an `Array` or a `Dictionary` costs the same list or map
cells, plus what the mutable path adds (a new state in protoCore's global
mutable table and its retirement); that part is not counted here.

#### 9.11.1 `ValueSequence`

An ordered, 1-indexed, immutable sequence, a `SequenceableCollection`.

| Class side | Answers |
|---|---|
| `ValueSequence new` | the empty sequence |
| `ValueSequence new: n` / `new: n withAll: x` | `n` elements, `nil` / `x` |
| `ValueSequence with: a` … up to eight `with:` keywords | those elements |
| `ValueSequence withAll: aCollection` | the elements of any collection, in its iteration order |

Eight `with:` keywords cover a record of up to eight fields without a brace
`{…}`, which would make a mutable `Array` first. The value literal `#{ e1.
e2. … }` ([§2.9](#29-array-literal-syntax), 0.20.0, D78) evaluates its
elements as a brace does and answers a `ValueSequence` of any length in one
immutable birth (the instruction `MAKE_VALUE_SEQUENCE`), with no mutable
`Array` first; a brace `{…}` still answers a mutable `Array`. Values are not
interned: whether two empty sequences are `==` is not promised.

```smalltalk
#{ 'a' -> 1. 'b' -> 2 } first key                   "=> 'a'"
#{ 1. 2 } = (ValueSequence withAll: {1. 2})         "=> true"
```

The reads are `at:`, `first`, `last`, `size`, `isEmpty`, `notEmpty`,
`includes:`, `indexOf:`, and the iteration protocol of §9.2 (`do:`,
`collect:`, `select:`, `inject:into:`, `detect:` …). `collect:`, `select:`,
`reject:` and `,` answer a `ValueSequence`, and so do the derived results
`reversed` (and its alias `reverse`, which answers a reversed copy, not an
in-place reversal), `with:collect:`, `withIndexCollect:`, `sorted` and
`sorted:` (a stable sort, by `<=` or by the block): none of them makes a
mutable on the way. An index out of range signals `SubscriptOutOfBounds`, as
`Array at:` does.

```smalltalk
#{ 3. 1. 2 } reversed printString                "=> 'a ValueSequence(2 1 3)'"
(#{ 3. 1. 2 } sorted: [ :a :b | a >= b ]) class  "=> ValueSequence"
(#{ 1. 2 } with: #(10 20) collect: [ :a :b | a + b ]) asArray  "=> #(11 22)"
```

The updates (indices are 1-based; each answers a new sequence):

| Selector | Answers | protoCore operation |
|---|---|---|
| `with: x` / `withLast: x` | `x` appended | `appendLast` |
| `withFirst: x` | `x` prepended | `appendFirst` |
| `withAt: i put: x` | element `i` replaced by `x` | `setAt` |
| `withAt: i insert: x` | `x` inserted before element `i`; `i` may be `size + 1` | `insertAt` |
| `withoutAt: i` | element `i` removed | `removeAt` |
| `withoutFirst` / `withoutLast` | the first / last element removed; an empty sequence signals `SubscriptOutOfBounds` | `removeFirst` / `removeLast` |
| `withoutFrom: i to: j` | elements `i`..`j` removed | `removeSlice` |
| `without: x` | every element `=` to `x` removed | a rebuild, O(n) |
| `withAll: aCollection`, `, aCollection` | every element of `aCollection` appended | `extend` |
| `copyFrom: i to: j` | elements `i`..`j` | `getSlice` |
| `copyReplaceFrom: i to: j with: aCollection` | elements `i`..`j` replaced by those of `aCollection` (rules of §9.4.1) | `getSlice` and `extend` |

```smalltalk
| s t |
s := ValueSequence withAll: #(1 2 3).
t := s withAt: 2 put: 9.
s asArray                                        "=> #(1 2 3)"
t asArray                                        "=> #(1 9 3)"
(s withAt: 1 put: 1) == s                        "=> true"
(s withoutFirst , #(7)) asArray                  "=> #(2 3 7)"
(s collect: [ :e | e * 10 ]) printString         "=> 'a ValueSequence(10 20 30)'"
```

The refused mutators and the update each names:

| Refused | Named update |
|---|---|
| `at:put:` | `withAt:put:` |
| `add:`, `addLast:` | `with:` |
| `addFirst:` | `withFirst:` |
| `removeFirst` / `removeLast` | `withoutFirst` / `withoutLast` |
| `remove:` | `without:` |
| `removeAt:` | `withoutAt:` |
| `replaceFrom:to:with:`, `replaceFrom:to:with:startingAt:` | `copyReplaceFrom:to:with:` |
| `add:beforeIndex:` | `withAt:insert:` |
| `addAll:`, `addAllLast:` | `withAll:` |
| `remove:ifAbsent:`, `removeAll:`, `removeAll`, `removeAllSuchThat:`, `sort`, `sort:`, `add:afterIndex:`, `removeFirst:`, `removeLast:`, `addAllFirst:` | none: the text ends `build a new one with the with… messages` |

```smalltalk
| s |
s := ValueSequence with: 1.
[s at: 1 put: 0] on: ModificationForbidden do: [ :e | e messageText ]  "=> 'a ValueSequence is a value: at:put: cannot change it; answer a new one with withAt:put:'"
s first                                                                "=> 1"
```

`=` and `hash` are `SequenceableCollection`'s: equal when of the same species
with equal elements in order, so two equal sequences find each other in a
`Dictionary` or a `Set`, and `(ValueSequence withAll: #(1 2)) = #(1 2)` is
`false`, as `#(1 2) = (OrderedCollection withAll: #(1 2))` is.
Immutability is shallow: a `ValueSequence` holding an `OrderedCollection` can
change its `=` and `hash` when that collection changes. `copy` and
`shallowCopy` answer the receiver; `deepCopy` answers a sequence of the
elements' `deepCopy`.

Conversions:

| Message | Receiver | Answers | Cost |
|---|---|---|---|
| `asValueSequence` | `Array`, `OrderedCollection` (and `SortedCollection`), `Bag` | a `ValueSequence` sharing the snapshot | O(1) |
| `asValueSequence` | `Set`, `Dictionary` (its values), `Interval`, a `String` or `Symbol` (its characters) | its elements in iteration order | O(n) |
| `ValueSequence withAll:`, `withAll:`, `,` | a `ByteArray` (immutable; each byte a SmallInteger) | its bytes in order | O(n) |
| `asValueSequence` | a `ValueSequence` | the receiver | 0 |
| `asArray`, `asOrderedCollection` | `ValueSequence` | a new mutable collection sharing the snapshot | O(1) |

`ValueSequence withAll:`, `withAll:` and `,` accept the same arguments. None
of them makes a mutable object. A collection without a native store (a
program's `Collection` subclass, which can only be walked through its `do:`,
gathering into a mutable) is refused with `InvalidArgument`, as a value
class's `withAll:` refuses it; send it `asArray` first. An argument that is
not a collection is refused too:

```smalltalk
'abc' asValueSequence asArray                    "=> #($a $b $c)"
[ValueSequence withAll: 3] on: InvalidArgument do: [ :e | e messageText ]  "=> 'withAll: expects a collection, not 3'"
```

**Cost.** A `ValueSequence` is one immutable object over a protoCore list. An
update costs the list operation of the table above (O(log n) cells) plus one
object; it makes no mutable, so it never touches protoCore's global mutable
table, while the same write on an `Array` also publishes a new state there.
An update that changes nothing costs nothing.

#### 9.11.2 `ValueMap`

An immutable map from keys to values, a `HashedCollection`. Keys are
compared as a `Dictionary` compares them (§9.6: identity, then `=`, numbers
across the tower), through the same protoCore hashed map a `Dictionary`
holds.

| Class side | Answers |
|---|---|
| `ValueMap new` | the empty map |
| `ValueMap withAll: x` | from a `Dictionary` (sharing its map), a `ValueMap` (itself) or a collection of `Association`s, a later key replacing an earlier one as `Dictionary at:put:` does |
| `ValueMap with: anAssociation` … up to eight `with:` keywords | those entries |

The reads are `at:` (`KeyNotFound` for an absent key, as `Dictionary at:`),
`at:ifAbsent:`, `at:ifPresent:`, `at:ifPresent:ifAbsent:`, `includesKey:`,
`keyAtValue:`, `size`, `isEmpty`, `notEmpty`, and `keys`, `values` and
`associations`, each a `ValueSequence` (in the unspecified hashed order,
§9.6). A key stored with `nil` is present. `do:` and `valuesDo:` visit the
values; `keysDo:`, `keysAndValuesDo:` and `associationsDo:` are as for a
`Dictionary`. `associations` and `associationsDo:` make an `Association` per
entry; `keysAndValuesDo:` makes none. The derived protocol of §9.2 visits the
values, and `collect:`, `select:` and `reject:` answer a `ValueSequence` of
values, as a `Dictionary`'s derived results lose the keys.

| Update | Answers |
|---|---|
| `withAt: key put: value` | the map with that entry added or replaced; a present `=` key keeps the stored key, as `Dictionary` does |
| `withoutKey: key` | the map without that key; the receiver when the key is absent |
| `withAll: x` | the map with every entry of `x` (a `Dictionary`, a `ValueMap` or `Association`s) put, in order |

`withAt: key put: value` answers the receiver when the value at that key is
already `==` to `value`, and `withAll:` when nothing changes (an empty
collection included). `copyWith: anAssociation` is `withAt: anAssociation
key put: anAssociation value`, as a `Dictionary`'s copy adds the
`Association`.

```smalltalk
| m n |
m := ValueMap new withAt: #a put: 1.
n := m withAt: #b put: 2.
m size                                           "=> 1"
(n withoutKey: #a) size                          "=> 1"
(m withAt: #a put: 1) == m                       "=> true"
((ValueMap new withAt: 1 put: #one) withAt: 1.0 put: #uno) size  "=> 1"
(n collect: [ :v | v * 10 ]) class               "=> ValueSequence"
m printString                                    "=> 'a ValueMap(''a''->1)'"
```

The refused mutators and the update each names: `at:put:` and `add:` name
`withAt:put:`; `removeKey:` and `removeKey:ifAbsent:` name `withoutKey:`;
`addAll:` names `withAll:`; `at:ifAbsentPut:`, `remove:`, `remove:ifAbsent:`,
`removeAll`, `removeAll:` and `removeAllSuchThat:` end `build a new one with
the with… messages`.

```smalltalk
| m |
m := ValueMap new withAt: #a put: 1.
[m at: #a put: 9] on: ModificationForbidden do: [ :e | e messageText ]  "=> 'a ValueMap is a value: at:put: cannot change it; answer a new one with withAt:put:'"
```

An element of a `withAll:` or `asValueMap` argument that is not an
`Association`, and a `withAll:` argument that is not a collection, are
refused with `InvalidArgument` (VC3), naming the message sent:

```smalltalk
[ValueMap withAll: { 3 }] on: InvalidArgument do: [ :e | e messageText ]  "=> 'withAll: expects key -> value Associations, not 3'"
```

#### 9.11.3 `ValueSet`

An immutable set of distinct elements, a `HashedCollection`, compared as a
`Set` compares them (§9.6). It is stored as a `Set` is: each element under
itself in protoCore's hashed map.

| Class side | Answers |
|---|---|
| `ValueSet new` | the empty set |
| `ValueSet with: a` … up to eight `with:` keywords | the distinct elements |
| `ValueSet withAll: aCollection` | the distinct elements of any collection; a `Set` shares its map, a `ValueSet` answers itself |

The reads are `includes:`, `size`, `isEmpty`, `notEmpty` and the iteration
protocol of §9.2; `collect:`, `select:` and `reject:` answer a `ValueSet`.

| Update | Answers |
|---|---|
| `with: x` | the set including `x`; the receiver when an `=` element is present |
| `without: x` | the set without `x`; the receiver when `x` is absent |
| `withAll: aCollection`, `union: aCollection` | the set including every element; the receiver when all are present; a refusal names the message sent |
| `intersection: aCollection` / `difference: aCollection` | the elements also / not in `aCollection`, as a `ValueSet` |

```smalltalk
| s |
s := ValueSet withAll: #(1 2 2).
s size                                           "=> 2"
(s with: 1) == s                                 "=> true"
(s with: 3) size                                 "=> 3"
((s union: #(3 4)) intersection: #(2 3)) size    "=> 2"
(ValueSet with: 1) printString                   "=> 'a ValueSet(1)'"
[s add: 3] on: ModificationForbidden do: [ :e | e messageText ]  "=> 'a ValueSet is a value: add: cannot change it; answer a new one with with:'"
```

The refused mutators: `add:` names `with:`, `addAll:` names `withAll:`,
`remove:` and `remove:ifAbsent:` name `without:`; `removeAll`, `removeAll:`
and `removeAllSuchThat:` end `build a new one with the with… messages`.

`copy` and `shallowCopy` of a `ValueMap` or a `ValueSet` answer the
receiver; `deepCopy` answers one built from the `deepCopy` of each value
(of each element, for a set).

#### 9.11.4 Equality and hash

- A `ValueSequence` uses `SequenceableCollection >> =` and `hash` (§9.11.1).
- `aValueMap = other` is true when `other` is a `ValueMap` of the same size
  whose value at each key of the receiver is `=`. `aValueSet = other` is true
  when `other` is a `ValueSet` of the same size including every element. So a
  `ValueMap` is never equal to a `Dictionary`, nor a `ValueSet` to a `Set`,
  as an `Array` is never equal to an `OrderedCollection`.
- `hash` of a `ValueMap` or `ValueSet` folds the entry count with the slot
  words of the first eight slots of its protoCore map, in the map's ascending
  order, and, for a map, the sum of the hashes of each slot's values. A slot
  word comes from the key's `hash`, so `=` collections have the same slots
  whatever order their entries were added in, and the sum inside a slot does
  not depend on the order of colliding keys: `hash` agrees with `=`, costs at
  most eight slots, and is better spread than the `size` that `Set >> hash`
  and `Dictionary >> hash` answer (those are unchanged).
- Immutability is shallow: a value collection holding a mutable object can
  change its `=` and `hash` when that object changes. One that holds only
  values is immutable all the way down.

```smalltalk
| a b |
a := ValueMap new.
1 to: 20 do: [ :i | a := a withAt: i put: i * i ].
b := ValueMap new.
20 to: 1 by: -1 do: [ :i | b := b withAt: i put: i * i ].
a = b                                            "=> true"
a hash = b hash                                  "=> true"
a = a asDictionary                               "=> false"
```

#### 9.11.5 Conversions

| Message | Receiver | Answers | Cost |
|---|---|---|---|
| `asValueSequence` | `Array`, `OrderedCollection` (and `SortedCollection`), `Bag` | a `ValueSequence` sharing the snapshot | O(1) |
| `asValueSequence` | any other collection (`Interval`, `Set`, `Dictionary` and `ValueMap` (their values), `ValueSet`, a `String` …) | its elements in iteration order | O(n) |
| `asValueMap` | `Dictionary` | a `ValueMap` sharing the map and count | O(1) |
| `asValueMap` | a collection of `Association`s | built | O(n log n) |
| `asValueSet` | `Set` | a `ValueSet` sharing the map and count | O(1) |
| `asValueSet` | any other collection (a `String` included) | built, deduplicated | O(n log n) |
| `asArray`, `asOrderedCollection` | `ValueSequence` | a new mutable collection sharing the snapshot | O(1) |
| `asDictionary` | `ValueMap` | a new `Dictionary` sharing the map and count | O(1) |
| `asSet` | `ValueSet` | a new `Set` sharing the map and count | O(1) |
| `asValueSequence` / `asValueMap` / `asValueSet` | a value of that class | the receiver | 0 |

A conversion is a new object, as `asArray` is: the mutable original stays
mutable and keeps its identity, and no reference to it becomes immutable.
None makes a mutable object, except the conversions to a mutable
collection, which make that one. A collection without a native store is
refused as in §9.11.1 (VC6).

```smalltalk
| d v |
d := Dictionary new at: #a put: 1; yourself.
v := d asValueMap.
d at: #a put: 2.
v at: #a                                         "=> 1"
v asDictionary class                             "=> Dictionary"
v asValueMap == v                                "=> true"
({ #x -> 1 } asValueMap) at: #x                  "=> 1"
(Set withAll: #(1 2)) asValueSet class           "=> ValueSet"
```

**Cost.** A `ValueMap` or `ValueSet` is one immutable object over a protoCore
map and its count. An update costs the map's path copy (O(log n) cells) and
one object, and makes no mutable; an update that changes nothing costs
nothing.

#### 9.11.6 Value collections cross actors without a proxy

Like a value (§4.14.8), a value collection can be given to any number of
actors and read by all of them at once, as it is: no proxy, no copy, no
lock. A mutable object that several actors change holds the collection in
one atomic variable, and each change is an `update:with:` whose block
answers the updated collection. A writer that loses the compare-and-swap
re-runs its block on the newer collection, so no entry is lost:

<!-- snippet-group: vcoll-atomic -->
```smalltalk
Object subclass: #Registry atomicNames: 'index'.
Registry >> initialize
  self compareAndSet: #index from: nil to: ValueMap new.
Registry >> register: key
  ^ self update: #index with: [:m | m withAt: key put: key].
Registry >> index
  ^ index.
| reg |
reg := Registry new.
1 to: 3 do: [:k | reg register: k].
reg index size                                   "=> 3"
(reg register: 2) == reg index                   "=> true"
```

The second `register: 2` changes nothing, so `withAt:put:` answers the map
itself (the identity rule) and the update installs the same map. Run by 8
actors with 1,000 distinct keys each, the same `Registry` ends with exactly
8,000 entries (`18-value-collections/vmap-in-atomic-race.st`);
`vcoll-shared-actors-gc.st` has 8 actors fold one 1,000-entry `ValueMap` and
one 1,000-element `ValueSequence` while a ninth churns new collections,
with a heap limit low enough that the collector runs during the folds (10
collections, measured), and every actor answers the same checksum. Both
run under ThreadSanitizer with no report.

---

## 10. Actors and futures

protoST's concurrency model is the actor model. It is built in, not a library.

**The worker pool.** Actor messages run on a pool of worker threads that
the runtime starts with one worker per hardware thread
(`std::thread::hardware_concurrency()`, 2 when it is unknown), at most 8.
The environment variable `PROTOST_WORKERS=n` (n ≥ 1) sets that size; it is
capped at 8 too, so `PROTOST_WORKERS=12` starts 8 workers. A worker blocked
in I/O, or in a wait past the helping cap, is replaced by a new worker, up
to 256 threads in all (§12.11); `sleep:` holds its worker without a
replacement (`src/runtime/STRuntime.cpp`, `STRuntime` construction and
`enterBlockingIO`).

### 10.1 Promoting an object to an actor

`anObject asActor` returns an **actor proxy** wrapping `anObject`. The wrapped
object is unchanged.

```smalltalk
sensor := TempSensor new.
actor := sensor asActor.
```

There are **three priority bands**:

```smalltalk
control  := dispatcher asHighPriorityActor.   "drained first"
data     := sensor      asActor.              "default; medium"
telem    := log         asLowPriorityActor.   "drained last"
```

The scheduler keeps three lock-free ready queues, drained in strict order
(High → Medium → Low). Within a band, the order in which ready actors are
picked is unspecified; *within* one actor, mailbox order is preserved
exactly as before. Priority affects WHICH actor a worker picks up next,
never the within-actor sequence — the single-method invariant
(§10.4) is unchanged. Use `asHighPriorityActor` for control-plane
messages that must drain ahead of bulk data; `asLowPriorityActor` for
background hygiene (telemetry flush, GC hints, log rotation) that should
yield to anything else.

Internally the priority is the actor's `__priority__` attribute
(SmallInteger 0/1/2). Absence is read as Medium, so any code written
before priority bands existed keeps the same scheduling behaviour.

The proxy forwards every message it receives to the wrapped object
asynchronously (see [§10.2](#102-sending-to-an-actor)), except the messages
about the reference itself, which it answers synchronously: `==`, `~~`, `=`,
`~=`, `hash`, `identityHash`, `yourself`, `isNil`, `notNil`, `ifNil:`,
`ifNotNil:` and their combinations, `isActor`, and `printString` / `printOn:`
/ `displayString` / `printNl` / `displayNl`, which print the wrapped object's
basic form marked `(actor)` (`'a Thing (actor)'`) without running its own
`printOn:` on another thread.

### 10.2 Sending to an actor

A message sent to an actor proxy is **not run synchronously**. It is placed on
the actor's mailbox and a `Future` is returned **immediately** to the caller.
The actor's worker runs the message later.

```smalltalk
reading := actor read.       "reading is a Future, not the sensor value"
```

An actor processes its mailbox messages **one at a time** — at most one method
runs on a given actor at any moment (the single-method invariant). This is what
serialises access to the wrapped object's state; the programmer does not write
locks.

### 10.3 `Future`

A `Future` is the eventual result of an asynchronous send. It is `pending`
until the actor finishes, then `resolved` with a value or `rejected` with an
exception.

| Selector | Meaning |
|----------|---------|
| `wait` | block until settled; return the value, or re-signal the rejection (see §10.7) |
| `thenDo:` | register a block to run with the value when resolved |
| `catch:` | register a block to run with the cause when rejected |
| `resolve:` | resolve the future with a value (settles waiters/callbacks) |
| `rejectWith:` | reject the future with a cause |
| `Future whenAll: futures` / `f1 & f2` | a future of the Array of all values; rejected if any is rejected |
| `Future whenAny: futures` / `f1 \| f2` | a future of the first value to arrive |
| `Future after: ms` | a new future, resolved with `nil` once `ms` milliseconds have passed |
| `within: ms` | a new future that settles as the receiver does if that happens within `ms` milliseconds, and is otherwise rejected with a `TimeoutError` |
| `waitWithin: ms` | `(self within: ms) wait` |

```smalltalk
f := actor compute.
f thenDo: [ :result | Transcript show: result printString ].
v := f wait.                 "v is the resolved value"
```

A `thenDo:` / `catch:` callback may run in the code that settles the future
(`resolve:`) or registers on a settled one, but it does not run under that
code's handlers: an error it signals is not caught by the settler's
`on:do:`, and it cannot `resume:`, `return:`, `pass` or `outer` an exception
the settler is handling. What escapes a callback is reported on stderr
(`error in a Future callback: ...`) and the next callback runs.

Deadlines (`after:`, `within:`, `waitWithin:`) are measured in milliseconds on
the monotonic clock; `ms` is a non-negative `SmallInteger`, anything else
signals `Error`. `TimeoutError` is a subclass of `Error`, and its
`messageText` states the deadline (`'the Future did not settle within 50
ms'`).

```smalltalk
(Future after: 10) wait.                                              "=> nil"
[Future new waitWithin: 20] on: TimeoutError do: [ :e | e class ].    "=> TimeoutError"
```

- `within:` does not cancel the receiver. If it settles after the deadline,
  the answer ignores that result (a future settles once); the receiver still
  settles for its own waiters. An already settled receiver gives an answer
  settled the same way at once. An actor error the receiver gets after the
  deadline reaches nobody through the answer, so, unless something else
  observes the receiver, it is reported on stderr as an unhandled actor error.
- Each `within:` adds one pair of callbacks to its receiver, kept until the
  receiver settles: repeated `within:` (or `waitWithin:`) on one long-lived
  future that never settles accumulates them.
- Timers are kept by one timer thread per runtime, which never runs Smalltalk
  code. When a deadline passes, a pool worker settles the future, so the
  callbacks (`thenDo:`, `catch:`) run on a worker. If every worker is blocked
  (in I/O, in `sleep:`), the settle waits for one.
- `waitWithin:` at the top level of an actor's method suspends the actor
  like `wait` (§10.4); nested in a block it blocks the worker, which helps
  other actors meanwhile, as `wait` does there. Catching its `TimeoutError`
  with `on:do:` nests it in a block (`[f waitWithin: 50] on: TimeoutError
  do: [...]`), so such a wait blocks its worker for up to the deadline; to
  keep the actor suspendable, react with `catch:` or let the caller handle the
  error.
- Timers still pending when the program ends are dropped: their futures never
  settle and no callback runs. They never keep the program alive.

### 10.4 Cooperative suspension

When an actor's running method sends `wait` to a *pending* `Future`, the actor
**suspends cooperatively**: its worker is freed to run other actors, and the
suspended actor resumes (on some worker) once the future settles. The suspend
is transparent — the method continues from the `wait` point with the resolved
value.

This is how the fleet pattern scales: thousands of actors share a small worker
pool because a `wait` does not tie up a worker.

> A `wait` only yields when invoked from Smalltalk bytecode. A `wait` from the
> main thread (a script's top level, the REPL) instead **blocks the calling OS
> thread** until the future settles — intentional, the main thread acts as a
> synchronous client of the actor world.

**A wait inside a block that a primitive evaluates** (`#(1) do: [:i | ^
server ping wait]`, the block of `on:do:` or `ensure:`, a `thenDo:` callback
run on a worker) cannot suspend the actor: the primitive's own state between
the method and the block is not part of what a suspension saves. Such a wait
**blocks its worker** instead, and while it waits the worker runs other
actors' messages on top of it, so the program keeps going. It runs one message
at a time (or one queued task, such as a timer's settle) and checks its own
Future after each, so the wait ends as soon as its Future settles and the
message on top of it returns, even under an actor that keeps sending itself
messages (0.16.1; before, one such turn ran the actor's whole mailbox, the
messages it sent itself meanwhile included, and could bury the wait for
good). The actor's remaining messages keep their order and wait for its next
turn, which only one worker runs at a time. A worker that is not waiting
runs, in one turn, every message of the actor it picked, including those the
actor sends itself during the turn (STATUS D59). Those messages can
wait the same way; one worker holds at most 16 such nested waits (each keeps
its frames on the worker's stack). A worker at that limit runs no more actor
messages and counts as a blocked worker: the pool adds a worker for the other
actors, as it does for a worker blocked in I/O, up to 256 workers (fewer if
the system refuses a thread). A program whose nested waits need more than
that — about 4,000 at once with 256 workers — cannot
proceed, and one of the waits signals an `Error` whose text starts with
`deadlock: too many nested waits` instead of hanging, but only when nothing
can still end a wait: every worker waits, at the limit, for an actor message
that has not started, the pool cannot grow, no timer is pending, no task is
queued or running, and the program's own thread is parked in its `wait`. The
error is never signalled while the program can still finish. In the cases
the runtime cannot prove stuck, the program waits for ever instead (STATUS
D56): when the program's thread is not parked in a `wait` (the REPL between
inputs, a loop that polls), a worker is blocked in I/O or `sleep:` that never
ends, a timer is pending whose callback never releases anything, a wait is
for a Future that no actor's message settles (`Future new`), protoST is
called from another runtime or another thread, or a debugger is attached.
While it waits there, a worker waiting at the helping cap parks until a
settle, a queued task or the end of an epoch wakes it (S43; before 0.14.1 it
polled about every 200 µs), and the workers added stay until the program
ends. A program that ends while such
waits are still running waits for them to end, as for any running message. Waiting outside a block (at the
top level of the method) suspends the actor and uses no worker.

### 10.5 `self` inside an actor

Inside a method running on behalf of an actor, `self` is the **wrapped base
object**, not the actor proxy. A self-send is therefore an ordinary
synchronous dispatch — it does *not* re-enqueue on the actor. The actor
boundary is crossed only by sending to the proxy.

### 10.6 The synchronization boundary

The serialisation belongs to the **actor proxy** and its mailbox, not to the
wrapped object. The wrapped object has no implicit lock; its instance
variables are plain storage.
Three consequences the programmer must honour:

1. **One actor per wrapped object.** Wrapping the same object in two proxies
   and driving both in parallel re-introduces unsynchronised access.
2. **A reference to the object that pre-dates `asActor` bypasses the mailbox.**
   Sending directly to the underlying object after promoting it runs on the
   caller's thread, unsynchronised against the actor's worker.
3. **An actor never reaches inside another actor's wrapped object directly** —
   cross-actor communication is exclusively by message send to the proxy.

A thread that reads the object directly (consequence 2) sees each run of
instance-variable assignments (4.5) as a whole, never a part of it; a
sequence of messages is still not atomic.

### 10.7 Errors in an actor

An exception unhandled inside an actor method propagates to the worker loop,
which **rejects that message's `Future`** with the exception. The actor stays
alive and processes its next message. Partial mutations performed before the
raise are *not* rolled back — protoST has no transactional default.

`wait` on a future rejected with an exception re-signals that exception in the
waiter, with its class and text: an `AppError` signalled inside the actor is
caught by `on: AppError do:` around the `wait`, and a `doesNotUnderstand:` by
`on: MessageNotUnderstood do:`. A future rejected with a value that is not an
exception (`aFuture rejectWith: 'cause'`) is re-signalled as an `Error` whose
text is `Future rejected: cause`. A module's error that an actor method lets
through (§8.7) rejects the future with the same value, and `wait` re-signals it,
so `on:do:` naming the module's type around the `wait` catches it.

**An actor that waits handles no other message** (D37). While its method is
parked on `wait`, the actor's mailbox is not processed, so two actors that
`wait` on each other could never proceed. The `wait` that would close such a
cycle signals an `Error` whose text starts with `deadlock:` instead of hanging.
Inside actors, chain with `thenDo:` / `catch:` or `Future whenAll:` rather than
waiting on an actor that may call back.

### 10.8 Atoms — optimistic-concurrency cells

An **`Atom`** is a shared mutable cell updated lock-free, by an optimistic
compare-and-swap. It is the third concurrency tool, alongside immutable values
and actors:

- an **immutable value** is shared freely — it cannot change;
- an **actor** serialises arbitrary logic over a piece of state;
- an **`Atom`** is a bare cell that many threads update *directly*, with a
  compare-and-swap retry rather than a lock.

This is the *agent / atom* pair: where an actor is the *agent*, an `Atom` is
the *atom*. Reach for an `Atom` when many actors must update one shared value
— a counter, a registry, a world graph — and routing every update through a
single owner actor would be a bottleneck.

<!-- snippet-group: atom -->
```smalltalk
total := Atom on: 0.        "a cell holding an initial value"
total value.               "=> 0   — read the current snapshot"
```

**`value:ifCurrent:`** is the raw compare-and-swap. It installs the new value
only if the cell still holds the expected one (by pointer identity), and
answers whether it did:

<!-- snippet-group: atom -->
```smalltalk
total value: 1 ifCurrent: 0.   "=> true  — 0 was current, cell is now 1"
total value: 9 ifCurrent: 0.   "=> false — 0 is not current; nothing written"
```

A failed CAS means another thread won the race. The caller drives its own
retry — re-reading the now-current value (the *updated* graph) and rebuilding:

```smalltalk
[ old := total value.
  new := old + 1.
  total value: new ifCurrent: old ] whileFalse.
```

**`swap:`** is that loop, done for you: it applies a block to the current value
and CASes the result in, retrying from a fresh read on contention. It answers
the value finally installed. The block may run more than once, so it must be
side-effect free:

```smalltalk
total swap: [ :running | running + 1 ].
```

An `Atom` made with `new` (or a subclass's `new` whose `initialize` does not
set it) holds `nil`: `swap:` applies its block to `nil`, and
`value: x ifCurrent: nil` installs `x`.

**Subclasses.** `Atom` can be subclassed like any class. `on:` is an
instance-creation message, as `new` is: `TaggedAtom on: 7` builds a
`TaggedAtom` (its `initialize` runs, as with `new`) and then puts 7 in its
cell. The atomic operations work on the cell itself: `swap:` applies its
block to the snapshot the cell holds, and `value:ifCurrent:` and `swap:`
compare against that snapshot. An override of `value` changes what the
atom's clients read, not what the atomic operations update — a
compare-and-swap that expected what an override answers, rather than what the
cell holds, could never succeed. (Clojure's atoms, which `Atom` follows, are
not extensible; the cell is the state, as an instance variable is the state
an accessor may present differently.)

Because the comparison is pointer identity over **immutable snapshots**, the
classic ABA hazard does not arise: if the pointer is unchanged the value
genuinely is the one observed. A CAS-retry over an `Atom` therefore needs none
of the guards a compare-and-swap over raw mutable memory would.

**An `Atom` is one atomic variable in an object of its own** (§4.13.4):
`Atom on: v` is an object whose cell holds `v`, `swap:` is `update: #value
with:`, and `value:ifCurrent:` is `compareAndSet:from:to:` with its arguments
swapped. An object that needs a shared cell can declare an atomic variable
instead of holding an `Atom`, and saves the `Atom` object:

```smalltalk
Object subclass: #Hits atomicNames: 'count'.
Hits >> initialize  self compareAndSet: #count from: nil to: 0.
Hits >> hit         ^ self update: #count with: [:n | n + 1].

| hits |
hits := Hits new.
hits hit; hit.
hits hit.                         "=> 3"
```

**`compareAndSet:from:to:`** is the same compare-and-swap on any object's
instance variable, the unwrapped form: it installs the new value only if the
variable holds the expected one (identity), and answers whether it did. An
unset variable reads as `nil`; pass `nil` as the expected value to match it.
The name must be a declared instance variable of the receiver, own or
inherited, never a method; the variable's modifier is honoured (§4.13.5).

**`setInstVar:from:to:` is removed** (0.20.0). It was the name of
`compareAndSet:from:to:` before 0.17.0, and a deprecated alias that printed a
warning from 0.17.0 to 0.19.3. A send is now `MessageNotUnderstood`; write
`compareAndSet:from:to:`:

```smalltalk
Object subclass: #Cell instanceVariableNames: 'v'.
| c |
c := Cell new.
c compareAndSet: #v from: nil to: 1.   "=> true"
c compareAndSet: #v from: 1 to: 2.     "=> true"
[c setInstVar: #v from: 2 to: 3]
  on: MessageNotUnderstood
  do: [:e | e messageText].            "=> 'doesNotUnderstand: setInstVar:from:to: (receiver class: Cell)'"
```

### 10.9 One pattern from the attribute to the commit

Fields that must change together form one value; the mutable object holds it
in one atomic variable, and every change is an `update:with:` whose block
builds the new value. Readers then see one whole version, writers never lose
an update (a failed compare-and-swap re-runs the pure block on the newer
version), and a reader can keep the version it read as long as it likes:

```smalltalk
Object subclass: #Range instanceVariableNames: 'low high'.
Range class >> low: l high: h
  ^ self new setLow: l high: h.
Range >> setLow: l high: h
  low := l. high := h.
Range >> low   ^ low.
Range >> high  ^ high.
Range >> with: x
  ^ Range low: (low min: x) high: (high max: x).

Object subclass: #Sensor atomicNames: 'range'.
Sensor >> initialize
  self compareAndSet: #range from: nil to: (Range low: 0 high: 0).
Sensor >> record: x
  ^ self update: #range with: [:r | r with: x].
Sensor >> snapshot
  ^ range.            "one consistent version; never a mix of two"

| s |
s := Sensor new.
s record: 5; record: -2.
{s snapshot low. s snapshot high}.          "=> #(-2 5)"
```

`Range` is never changed after its constructor answers it, which is what
makes a version safe to keep. A value class (§4.14) makes that a guarantee:
declared with `Object valueSubclass: #Range instanceVariableNames: 'low
high'`, its values are immutable, its `initialize` checks the invariant
before every birth, and `r withAll: #{ #low -> … . #high -> … }` changes
both fields in one validated birth. The same holds for a collection: an
index kept as a `ValueMap` (§9.11.2) in one atomic variable is updated with
`update: #index with: [:m | m withAt: key put: value]`, and every reader
keeps the whole map it read (§9.11.6). A value class's or value
collection's update makes no mutable object, so the only mutable is the
holder.

The same four steps appear at every level: a snapshot, a pure computation,
a conditional publish, and a re-run on conflict.

| Level | Unit | Read | Compute | Publish if current | On conflict |
|---|---|---|---|---|---|
| attribute, raw | one variable | read it | any | `compareAndSet:from:to:` | answers `false`; the caller loops |
| attribute, managed | one variable | `update:with:` reads it | pure block | CAS | re-reads, re-runs the block |
| cell | an `Atom` | `value` | pure block | `swap:` / `value:ifCurrent:` | same |
| invariant | a value in an atomic variable: a value-class instance (§4.14) or a value collection such as a `ValueMap` (§9.11) | `update:with:` | block over the constructor, `withX:` or `withAll:` (a value class), or `withAt:put:`, `with:` … (a value collection); `initialize` validates every birth | CAS | same |
| database | a protoBaseST transaction | snapshot at the transaction's start | the block passed to `run:` | commit | `PBConflictError`; `run:` re-runs the block with a fresh transaction, with backoff |

A run of assignments (§4.5) is not this tool: it makes several writes
visible together, but two writers can still lose an update. protoCore's
write groups publish several attributes as one version, unconditionally, so
they cannot express "only if these still hold what I read"; one value in one
atomic variable gives that guarantee with what exists.

---

## 11. Modules

### 11.1 File-to-module mapping

A `.st` file is a module. Loading a module executes its top-level forms in
order; the resulting module object exposes the classes the file declares as
attributes. Top-level variables are not exposed, and class names beginning
with `_` are not exported.

### 11.2 `Import from:`

`Import` is a global object; `Import from: aPath` loads the module identified
by `aPath` and returns the module object:

```smalltalk
m := Import from: 'json'.
(m JSON parse: '[1, 2, 3]') size.     "=> 3"
```

A module name is looked up, in order, in the current directory, the
directories listed in `$STPATH` (colon-separated), the active venv, and the
standard library `lib/`; `.st` is appended when missing. The directory of the
importing file is not searched.

The classes a module declares are also bound as globals of the running
program, as a class declaration always is (§4.3). Importing `random` from
`lib/` therefore rebinds the global `Random` to that module's class, which
has a different protocol from the kernel class of the same name (see the
tutorial, chapter 9). Importing `time` rebinds `Time` and `Duration` to the
module's classes, which are value subclasses of the kernel's *(0.20.2,
STATUS S67)*: they keep every kernel message (`Time utcMicroseconds`,
`Time hour:minute:second:`, a `Duration`'s `printString`), and add or
redefine the module's own. So code that reads the global `Time` after the
import gets the module's `Time now`, which answers a `Timestamp`, not a time
of day (the kernel's is `Time superclass now`). The module keeps binding its
classes, as every module does (D64), and the kernel's `=` and `hash` do not
read the globals: they compare through the receiver's own class chain, so a
`Time` or a `Duration` made before the import equals one made after it, in
both directions.

Module resolution goes through protoCore's **Unified Module Discovery (UMD)**.
A protoST module provider resolves `.st` files. UMD is shared by the protoCore
runtimes, and protoST's resolution chain can be extended with another
runtime's provider by a program that embeds it; what that has and has not
been shown to do with a real second runtime is recorded in
[`INTEROP.md`](INTEROP.md) §0 (the `protost` binary itself loads only `.st`
modules). Imported modules are cached — importing the same path twice yields
the same module object.

`Import from:` works on every thread: at a script's top level and inside actor
methods alike. A module's top level runs at most once per runtime. When several
actors import a module that is still loading, the later importers wait for the
first load to finish and receive the same module object. A load that fails is
not cached, so every importer sees the error. An import cycle — a module whose
top level, directly or through other modules, imports itself — raises an
`Error` (`cyclic module import: <path>`) instead of waiting forever.

An exception signalled by a module's top level is signalled inside the
importer's `Import from:` send, exactly as if the importer had signalled it
there. A matching handler around the import runs once, with the exception the
module signalled, and every handler action has its usual effect: falling off
the end or `return:` abandons the module's top level and answers from the
importer's `on:do:`, `retry` re-evaluates the protected block (importing the
module again), `resume:` continues the module's top level after a resumable
signal, and `pass` moves the search to the importer's outer handlers. The
module's `ensure:` and `ifCurtailed:` blocks run as the unwind leaves it; an
import nested in another module's top level propagates through both. A module
whose top level does not complete is not cached, so the next import runs it
again. Whatever that top level defined before the exception — classes and
their methods — stays defined.

> The cycle check sees only imports waiting for imports. A module's top level
> must not `wait` on an actor message that itself imports the same module:
> the importer waits for the module, the module waits for the Future, and
> neither finishes.

### 11.3 Virtual environments (venv)

protoST ships a Python-style venv mechanism for isolating projects: a `.venv/`
directory with its own installed modules, configuration, and bytecode cache.
The runtime discovers a venv via the `STENV` environment variable, then by
walking up from the working directory for a `.venv/`, then a home venv, then
system defaults. See [§13](#13-the-cli) for the `venv` CLI commands.

> The venv directory layout and the `create`/`activate`/`info` subcommands are
> implemented. The `install`/`freeze` subcommands and the `stproject.toml`
> manifest from the design spec are not yet present.

---

## 12. Built-in classes and selectors

This section lists the bootstrap classes and the selectors each understands.
It is a reference snapshot of the current implementation.

### 12.1 `Object` (root)

| Selector | Meaning |
|----------|---------|
| `printString`, `printOn:` | human-readable `String` (§4.8) |
| `displayString`, `displayNl` | as `printString` / `printNl`, strings without quotes |
| `printNl` | print the receiver followed by a newline; returns the receiver |
| `class`, `isKindOf:`, `respondsTo:`, `perform:` … `perform:with:with:` | reflection |
| `error:` | signal an `Error` with the given text |
| `doesNotUnderstand:` | sent by the runtime for an unknown selector; overridable (§5.2) |
| `yourself` | the receiver (for cascades) |
| `asActor` | wrap the receiver as an `Actor` (Medium-priority band) |
| `asHighPriorityActor` | same, but the actor sits in the High-priority ready queue (drained before Medium/Low) |
| `asLowPriorityActor` | same, but the actor sits in the Low-priority queue (drained after Medium/High) |
| `->` | build an `Association` (`key -> value`) |
| `==` `~~` | identity / non-identity — same object, or not. `==` is compiled to an identity test and never looked up (0.10.0), as in Pharo (`ProtoObject>>==`: "No Lookup. Do not override"): a class's own `==` is reached only by `perform: #==`. This holds for actor references and foreign objects too: `==` compares the references themselves |
| `=` `~=` | equality / inequality; the default is identity, overridden to value-equality on `SmallInteger`, `String`, `Symbol`, `Boolean` and other value types |
| `isNil` `notNil` | nil test — `false` / `true` for every object except `nil` |
| `ifNil:` `ifNotNil:` `ifNil:ifNotNil:` | nil-conditional evaluation; an `ifNotNil:` block may take the receiver as an argument |
| `on:do:`, `on:do:on:do:`, `ensure:`, `ifCurtailed:` | exception protocol (these are bound on `Block`; see §12.5) |
| `compareAndSet: #name from: expected to: new` | atomic compare-and-swap on a declared instance variable: install `new` only if the variable holds `expected` (identity; nil matches unset); answer whether it did (§4.13.4, §10.8) |
| `update: #name with: aBlock` | compare-and-swap loop on a declared instance variable: install `aBlock value: current`, re-running the pure block on contention; answer the value installed (§4.13.4) |
| `instVarIsSet: #name` | whether a declared instance variable is set (non-nil), without reading it as a value and without signalling (§4.13.7) |
| `sleep:` | sleep the current thread N ms (a test helper, not for production use) |

**`Behavior`** (the class protocol, answered by every class; §4.7, STATUS D52):

| Selector | Meaning |
|----------|---------|
| `new` | a fresh instance, sent `initialize` before it is answered; for a class with constants, every constant must then be set (§4.13.2) |
| `basicNew` / `newChild` | a fresh instance, without `initialize` |
| `subclass:` (and its `instanceVariableNames:` / `classVariableNames:` / `uses:` forms, and `subclass:instanceVariableNames:constantNames:writeOnceNames:atomicNames:`) | define a subclass (§4.3, §4.11, §4.13) |
| `valueSubclass:` (and its `instanceVariableNames:`, `instanceVariableNames:derivedNames:` and `instanceVariableNames:uses:` forms) | define a value class (§4.14.1) |
| `isValueClass` | whether the class is a value class or a subclass of one (§4.14.7) |
| `instVarModifierOf: #name` | `#plain`, `#constant`, `#writeOnce` or `#atomic` (§4.13.1); `#field` for a field of a value class (§4.14.1) |
| the generated constructor (`number:owner:` for constants `number owner`) | a class with constants: an instance with the given constants set, sent `initialize`, then checked (§4.13.2) |
| `name`, `superclass`, `selectors`, `includesSelector:`, `canUnderstand:` | reflection on the class and its instances' protocol |
| `instVarNames`, `allInstVarNames`, `subclasses`, `allSubclasses`, `allSuperclasses`, `withAllSuperclasses`, `inheritsFrom:` | hierarchy reflection |
| `addBehavior:` | on-the-fly composition (§4.12) |

### 12.2 `Number`, `SmallInteger`, `LargeInteger`, `Fraction`, `Float`

protoST has a full numeric tower. `SmallInteger` and `LargeInteger` (under
`Integer`), `Fraction` and `Float` all descend from `Number`, and arithmetic, comparison and the unary numeric
operations are bound **once on `Number`**, so every numeric kind understands
the same protocol:

| Selector | Meaning |
|----------|---------|
| `+` `-` `*` | arithmetic |
| `/` | exact division: between integers it answers a `Fraction` in lowest terms (`3 / 4`), or an `Integer` when it divides evenly (`4 / 2` is `2`); `/` by zero signals `ZeroDivide` |
| `//` | integer division, rounded toward negative infinity (`-7 // 2` is `-4`) |
| `\\` | modulo, with the sign of the divisor (`-7 \\ 2` is `1`) |
| `quo:` `rem:` | integer division and remainder truncated toward zero (`-7 quo: 2` is `-3`, `-7 rem: 2` is `-1`) |
| `<` `<=` `>` `>=` | ordered comparison → a boolean |
| `=` `~=` | equality / inequality → a boolean (value equality across the tower, so `2 = 2.0`) |
| `negated` | the receiver with its sign flipped |
| `abs` | the absolute value |
| `isEven` `isOdd` | integer parity (a non-integral `Float` is neither) |
| `printString` | a Smalltalk literal: a `Float` always shows a fractional part (`4.0`, `1.0e16`), a `LargeInteger` shows its exact digits in full, a `Fraction` prints as `(3/4)` |
| `printString:` `printStringRadix:` | the digits in another base (`255 printString: 16` is `'FF'`, `255 printStringRadix: 16` is `'16rFF'`) |

The arithmetic primitives delegate to protoCore's own `ProtoObject`
arithmetic, which gives the tower three properties for free:

- **Mixed-mode coercion.** An operation with one `Float` operand produces a
  `Float`: `1 + 2.5` → `3.5`, `2.5 + 1` → `3.5`, `1 / 2.0` → `0.5`. An
  operation between an `Integer` and a `Fraction` stays exact:
  `(1/3) + (2/3)` → `1`.
- **Transparent overflow promotion.** An integer result that exceeds the
  inline `SmallInteger` range, protoCore's 54-bit immediate (`SmallInteger maxVal` is 2^53 − 1)
  is automatically promoted to a heap
  arbitrary-precision `LargeInteger` and stays exact — a `whileTrue:` loop
  computing `25!` yields the exact `15511210043330985984000000`, not a
  wrapped value. The boundary is invisible to the program.
- **One protocol.** Because the primitives are bound on `Number`, a `Float`
  and a `LargeInteger` answer exactly the same selectors a `SmallInteger`
  does.

> **Division.** `/` between two integers is exact, as in Smalltalk-80:
> `1 / 3` is the `Fraction` `(1/3)`, `4 / 2` is `2`. If either operand is a
> `Float`, `/` is float division (`1 / 2.0` → `0.5`). A `Fraction` answers
> `numerator`, `denominator` and `asFloat`, and takes part in every
> arithmetic operation and comparison. `ZeroDivide` is a subclass of
> `ArithmeticError` and is resumable.

> **Comparing Fractions.** `<`, `<=`, `>`, `>=`, `=` and `~=` between a
> `Fraction` and a `Fraction`, an `Integer` of any size or a finite `Float`,
> in either order, are exact and take one primitive call: the operands are
> cross-multiplied (on machine words when all are `SmallInteger`s), a `Float`
> counts as its exact binary value, and nothing rounds through `Float`, so
> `(1/2) - (1 / (2 raisedTo: 80)) < 0.5` is true. No gcd is computed and no
> `Fraction` is built; an unnormalized `Fraction` (made with `basicNew`)
> compares by its value. A `Fraction` is above `Float infinity negated` and
> below `Float infinity`, however large. Against NaN, `<`, `>` and `=` are
> false and `~=` is true; a `Fraction`'s `<=` and `>=` are the negations of
> `>` and `<` and answer true (a NaN receiver answers false to every
> ordering).

Iteration helpers are bound on `Number`:

| Selector | Meaning |
|----------|---------|
| `to:` | an `Interval` from receiver to the argument, step 1 |
| `to:by:` | an `Interval` with the given step |
| `to:do:` | iterate `receiver..stop`, evaluating the block per integer |
| `to:by:do:` | iterate with a step |

#### Mathematical protocol

The mathematical operations are also bound on `Number` (so every numeric kind
understands them) — they are idiomatic unary / keyword messages on a number,
always available with no `Import`. They are C++ primitives, the transcendentals
thin wrappers over `<cmath>` (libm).

| Selector | Meaning |
|----------|---------|
| `sqrt` | square root → a `Float` |
| `sin` `cos` `tan` | trigonometric functions (radians) → a `Float` |
| `arcSin` `arcCos` `arcTan` | inverse trigonometric functions → a `Float` |
| `ln` | natural logarithm → a `Float` |
| `exp` | `e` raised to the receiver → a `Float` |
| `log` | base-10 logarithm → a `Float` |
| `log:` | logarithm in the given base → a `Float` |
| `floor` `ceiling` `rounded` `truncated` | round to an **integer** (an integer receiver answers itself) |
| `sign` | `-1` / `0` / `1` |
| `squared` | `self * self` (an integer square promotes to `LargeInteger` if it overflows) |
| `reciprocal` | `1 / self` (exact for an integer: `2 reciprocal` is `(1/2)`) |
| `isZero` | comparison with zero → a boolean |
| `min:` `max:` | the smaller / larger of receiver and argument |
| `between:and:` | inclusive range test `low <= self <= high` → a boolean |
| `asFloat` | the receiver as a `Float` |
| `asInteger` | the receiver as an integer (a `Float` is truncated toward zero) |
| `asCharacter` | the `Character` with this code point (the inverse of `Character>>asInteger`) |
| `even` `odd` | integer parity (aliases of `isEven` / `isOdd`) |
| `factorial` | `1 * 2 * ... * n` on a non-negative integer — exact, promotes to `LargeInteger` |
| `raisedTo:` | exponentiation — see below |
| `raisedTo:modulo:` | modular exponentiation of Integers, Python's `pow(b, e, m)` — see below |
| `gcd:` `lcm:` | greatest common divisor / least common multiple of two integers |
| `**` | exponentiation (`2 ** 3` is `8`) |
| `roundTo:` | round to a multiple of the argument |
| `bitAnd:` `bitOr:` `bitXor:` `bitShift:` | bit operations on integers |

Class-side **constants** are bound on `Float`: `Float pi`, `Float e`,
`Float infinity`, `Float nan`.

Class-side **correctly rounded sums** (0.15.0) are bound on `Float` too. Each
answers CPython's `math.fsum` of its terms, to the last bit:

| Selector | Meaning |
|----------|---------|
| `Float fsum: aSequence` | the exact sum of the `Float`s, rounded once (Shewchuk's algorithm, ported from CPython's `math_fsum`) |
| `Float fsumOfProducts: a with: b` | `fsum` of `a_i * b_i`, each product one IEEE double product |
| `Float fsumOfSquaredDifferences: a with: b` | `fsum` of `(a_i - b_i) * (a_i - b_i)`, the difference and the product each rounded |
| `Float fsumOfPowSquaredDifferences: a with: b` | `fsum` of `(a_i - b_i) raisedTo: 2`, the difference rounded, then squared by the C library's `pow` (0.16.0) |

> **Terms and sequences.** Every element must be a `Float`: an `Integer`, a
> `Fraction`, `nil` or any other element signals `Error` (convert with
> `asFloat` first). A sequence is an `Array` or an `OrderedCollection` (or a
> subclass of either), read directly, or any other object that answers `size`
> and `at:` from 1 to `size`, read through those messages (an `Interval` of
> `Float`s, a user-defined sequence). The two sequences of a two-argument form
> must have the same size. Special values behave as in CPython: a NaN term
> makes the sum NaN, an infinite term makes it that infinity, and `-0.0` terms
> sum to `0.0`. Two errors are signalled as `Error`, with the texts
> `fsum: intermediate overflow` (CPython's `OverflowError`: a partial sum left
> the `Float` range, even when the exact sum would not have) and
> `fsum: -inf + inf` (CPython's `ValueError`). The primitives are compiled
> without floating-point contraction (`-ffp-contract=off`), so no fused
> multiply-add changes a rounded product or a partial.

> **The pow form** (0.16.0). `Float fsumOfPowSquaredDifferences: a with: b`
> answers the same bytes as
> `Float fsum: ((1 to: a size) collect: [:i | ((a at: i) - (b at: i)) raisedTo: 2])`,
> and those of CPython's `math.fsum((x - y) ** 2 for x, y in zip(a, b))` on
> the same platform: all three square with the C library's `pow(d, 2.0)`.
> That is not always `d * d`. glibc's `pow` is not correctly rounded, so where
> the exact square lies half-way between two `Float`s (or very near it) the
> two may differ in the last bit, and so may the sums; use
> `fsumOfSquaredDifferences:with:` for the rounded `d * d`. Because the answer
> follows the platform's `pow`, it can differ between C libraries, as
> CPython's does. **Platform note:** on Windows, MSVC's `pow(x, 2.0)` is not
> correctly rounded on some exact half-way squares that glibc's rounds to
> even (CI measured three of the conformance cases, each one unit in the last
> place higher), so the answer there can differ from Linux's in the last
> bit. It still equals CPython's on Windows, which calls the same `pow` for
> `**`, and it equals `raisedTo: 2` on every platform. `raisedTo:` itself
> already had this property before 0.16.0: with a `Float` receiver it has
> always called the platform's `pow`. Sequences, elements, the size check and the two errors are
> those of `fsumOfSquaredDifferences:with:`, with this selector in the texts.
> One difference from CPython: a square that overflows is an infinite term,
> as `raisedTo: 2` answers, where CPython's `**` raises `OverflowError`.

> **NaN.** Comparisons follow IEEE 754. A NaN is unordered with every number,
> itself included: `<`, `<=`, `>`, `>=` and `=` answer `false` and `~=`
> answers `true`, so `Float nan = Float nan` is `false`, while identity (`==`)
> of one NaN object with itself still holds. `min:` and `max:` answer the
> argument when either side is a NaN (no ordering holds), and `between:and:`
> answers `false`. Collections compare elements and `Dictionary` keys the same
> way, so a NaN element or key is found only by identity. `Float nan` answers
> a new NaN object on every send.

> **Exact exponentiation and factorial.** `raisedTo:` with a non-negative
> integer exponent, and `factorial`, are computed by exact repeated
> multiplication, so each intermediate product promotes to a `LargeInteger`
> the moment it leaves the 54-bit `SmallInteger` range — `2 raisedTo: 100` and
> `30 factorial` are exact arbitrary-precision integers, never an overflowed
> `double`. A `Float` exponent (or a negative integer exponent) routes through
> libm `pow` and answers a `Float`.

> **Modular exponentiation.** `b raisedTo: e modulo: m` is b^e modulo m,
> computed without building b^e (its cost grows with the length of `e`, not
> its value), as Python's three-argument `pow`. All three must be integers
> (otherwise an `Error`); the result takes the sign of `m`, like `\\` (in
> [0, m) for a positive `m`, in (m, 0] for a negative one), and is `0` when
> `m` is `1` or `-1`. A negative `e` raises the inverse of `b` modulo `m`:
> `3 raisedTo: -1 modulo: 7` is `5`. A base with no inverse (`4 raisedTo: -1
> modulo: 8`) signals `ArithmeticError`, and `m = 0` signals `ZeroDivide`.

> **Numeric hash.** `hash` of a number is Python's numeric hash (Python's
> *Hashing of numeric types*, `sys.hash_info`), the same value for every
> `Integer`, `LargeInteger`, `Float`, `Fraction` and `Decimal` that are `=`:
> with P = 2^61 - 1, a value m / n hashes to its sign times |m| * n^-1 modulo
> P, so `1`, `1.0` and `Decimal 1.00` hash to `1`, `0.5` and `(1/2)` to
> 2^60, and `(2 raisedTo: 61) - 1` to `0`; a hash of `-1` becomes `-2`, the
> infinities hash to `314159` and `-314159` (and so does a value whose
> denominator is a multiple of P), and a NaN, equal to nothing, hashes by
> identity. These are the values `hash()` answers in CPython, which ProtoBase
> relies on for keys written by either language. A hash reaches 2^61 - 2, past
> the `SmallInteger` range (2^53 - 1), so the hash of a typical `Float` or
> `Fraction` is a `LargeInteger`: arithmetic on such hashes allocates, while
> a number used directly as a `Set` or `Dictionary` key does not (the
> collection computes its hash natively). To combine hashes, use
> `a __hashMix: b`, which answers `(a hash * 1000003 + b hash) \\ P` computed
> on machine words: the kernel's combined hashes (`Point`, `Association`,
> `SequenceableCollection`, `MessagePackMap`) are made with it, starting from
> the first element and mixing each next one in, so the high bits, where a
> `Float`'s fraction bits land, keep counting, and no `LargeInteger` is built.
> `(3 @ 4) hash` is Python's `(3 * 1000003 + 4) % (2**61 - 1)`.

> **Domain errors.** A libm domain error — `(-1) sqrt`, `0 ln` — is **not**
> turned into a protoST `Error`; the IEEE-754 result (`nan` / `inf`) is let
> through, the same total contract libm offers. The math protocol therefore
> never raises a domain error. Genuinely invalid *arguments* still raise a
> catchable `Error`: `factorial` of a negative integer, `gcd:` of zero and
> zero, a non-numeric argument to `min:` / `raisedTo:` / etc.

### 12.3 `Boolean` (`True` / `False`)

| Selector | Meaning |
|----------|---------|
| `ifTrue:` | evaluate the block if the receiver is `true`, else `nil` |
| `ifFalse:` | evaluate the block if the receiver is `false`, else `nil` |
| `ifTrue:ifFalse:` `ifFalse:ifTrue:` | two-armed conditional; exactly one block runs |
| `and:` `or:` | short-circuit conjunction / disjunction; the argument is a block |
| `&` `\|` `xor:` | eager conjunction / disjunction / exclusive-or; the argument is a boolean |
| `not` | logical negation |
| `=` | value equality (identity for the tagged boolean immediates) |

### 12.4 `String` / `Symbol` / `Character`

| Selector | Meaning |
|----------|---------|
| `,` | concatenation → a new `String` |
| `size` | character count (Unicode code points); constant time (protoCore keeps the count) |
| `at:` | the n-th `Character` (1-based); an out-of-bounds index signals `SubscriptOutOfBounds` |
| `at:put:` | signals `ModificationForbidden`: strings are immutable (D34) |
| `asInteger` / `asNumber` | the number the string spells (`'42' asInteger` is `42`, `'3.5' asNumber` is `3.5`), or `nil` when it spells none (`'abc' asInteger` is `nil`) |
| `asSymbol` / `asString` | conversion between `String` and `Symbol` |
| `=` `~=` `<` `>` | content equality and ordering. `=` compares a `String` or a `Symbol` argument by content (`'abc' = #abc` is true, and so is `#abc = 'abc'`; equal ones have equal `hash`es) and answers `false` for any other argument, which it never converts: `'' = 7`, `'' = nil`, `'' = $a`, `'a' = $a`, `'7' = 7` are all false, as their mirrors are. `~=` is its exact negation. `<` `>` `<=` `>=` signal an `Error` for a non-string argument (0.20.1, S55) |
| `copyFrom:to:`, `indexOf:`, `occurrencesOf:`, `includesSubstring:`, `beginsWith:`, `substrings:`, `asUppercase`, `asLowercase`, `trimBoth`, `reversed` | the everyday protocol |
| `copyFrom: i to: j` | the characters from `i` to `j`, a slice of the receiver's rope that costs O(log n), not a copy of the text; `''` when `j < i`; `SubscriptOutOfBounds` outside `1..size`. `copyFrom: 1 to: self size` answers the receiver itself, as `copy` does: strings are immutable, so sharing is safe (0.18.0) |
| `findString: aString startingAt: i` | the index (in code points) where `aString` next occurs at or after `i`, or 0; 0 for an empty `aString` and for a start past the end, however large; a start below 1 searches from 1, as in Pharo (`indexOf:startingAt:` still signals `SubscriptOutOfBounds` for it). Its cost is linear in the distance to the match, so `occurrencesOfString:` (non-overlapping, from the left) and `splitOn:` with a String are linear in the receiver (0.18.0). `findString:` is `findString: aString startingAt: 1` |
| `do:`, `collect:`, `select:`, `first`, `last`, `isEmpty` | the collection protocol, over `Character`s |
| `printNl` / `displayNl` | print followed by a newline, with / without quotes |

**`String basicNew` is the empty `String`** (0.20.1, S60). A string
literal, `String new`, `String basicNew`, `,` and every other string
operation answer a protoCore string cell, so `String basicNew` is `=` to
`''` and to every other empty `String`, and `,`, `asSymbol` and `hash` work
on it. Every `basicNew` route answers it: the message itself, `perform:
#basicNew`, and a class-side `super basicNew` in an extension method, which
skips `String`'s own `basicNew` and reaches the generic allocator. The rule
covers `Symbol` and every class that inherits from `String` or `Symbol`, a
program's subclass or a class given one as a mixin (`uses: {String}`,
`addBehavior: String`): they answer `''`, a `String`, not an instance of
their class, as `new` does,
because a `String`'s content lives in a string cell, whose class is always
`String`. protoST has no empty `Symbol` (`'' asSymbol` answers `''`, and
`#''` is no literal), so `Symbol basicNew` is the empty `String` as well.
Up to 0.20.0 each of these routes answered an object that inherits from
`String` without being a string cell.

`String newChild` (the prototype derivation, which a class declaration
`String subclass: #Tag` sends to `String`) still answers such an object.
So do the two allocators that write an instance's own state before anyone
sees it, on a class that inherits from `String`: a generated constant
constructor (`String subclass: #K constantNames: 'a'`, then `K a: 1`) and
the class-side `signal:` of one composed with `Exception`, which keep what
they wrote. Such an object has no content: its `=` is identity, from either
side, and `asSymbol` on it signals an `Error` (0.20.1, S55; up to 0.20.0
it was `=` to `''` and to every other such object); the other
receiver-side primitives read it as the empty string, so it answers
`isString` true, `size` 0 and prints as `''` (STATUS D81). On `String` or `Symbol` itself, given
`Exception` behaviour with `addBehavior: Error`, `signal:` is refused, as on
the other kernel classes whose instances are born immutable (0.20.1, S64).

**A class that inherits from `Fraction` follows the same rule** *(0.20.2,
D84)*. A `Fraction` is born immutable with its two parts, so on a
program's subclass of `Fraction`, or a class given it as a mixin, every
`basicNew` route (the message, `new`, `perform: #basicNew`, a class-side
`super basicNew`) answers an immutable `Fraction` of that class without
parts, which a write cannot fill; the arithmetic and `numerator:denominator:`
make the subclass's numbers. The two allocators that fill a new instance
(a constant constructor, the `signal:` of a class composed with `Exception`)
refuse such a class, and a class that inherits from `Fraction` cannot
declare instance variables of its own: the declaration signals `F3 inherits
from Fraction and cannot declare instance variables (unit): a Fraction is
born immutable with its numerator and denominator only (D84); hold other
state in another object`. `newChild`, the prototype derivation a class
declaration sends, keeps the exception it has for `String` (STATUS D81).

```smalltalk
String basicNew = ''                  "=> true"
(String basicNew , 'a') = 'a'         "=> true"
Symbol basicNew class == String       "=> true"
String newChild = ''                  "=> false"
| s | s := String newChild. s = s     "=> true"
```

A `Character` is written `$a` and answers `asInteger` / `value` (its code
point), `isVowel`, `isLetter`, `isDigit`, `asUppercase`, `asLowercase`;
`Character value: 65` and `65 asCharacter` answer `$A`. `'abc' at: 2` is `$b`.

### 12.5 `Block`

| Selector | Meaning |
|----------|---------|
| `value` … `value:value:value:value:` | evaluate with 0–4 arguments |
| `valueWithArguments:` | evaluate with the elements of an Array as arguments |
| `numArgs` | the number of arguments the block takes |
| `timeToRun` | evaluate and answer the elapsed time as a `Duration` |
| `whileTrue:` | loop: while the receiver block is `true`, evaluate the argument |
| `whileFalse:` | loop: while the receiver block is `false`, evaluate the argument |
| `whileTrue` `whileFalse` | loop: re-evaluate the receiver while it stays `true` / `false` |
| `repeat` | loop forever — exited only by a non-local return |
| `on:do:`, `on:do:on:do:` | run as a protected block |
| `ensure:`, `ifCurtailed:` | run with a cleanup block |

### 12.6 `Future`

`wait`, `thenDo:`, `catch:`, `resolve:`, `rejectWith:`, and the combinators
`Future whenAll:` / `&` and `Future whenAny:` / `|` — see [§10.3](#103-future).

### 12.6a `Atom`

A shared mutable cell with optimistic-concurrency compare-and-swap — see
[§10.8](#108-atoms--optimistic-concurrency-cells).

| Selector | Meaning |
|----------|---------|
| `Atom on: aValue` | a new instance of the receiver (Atom or a subclass, built by `new`) whose cell holds `aValue` |
| `value` | the current snapshot |
| `value: new ifCurrent: expected` | raw CAS — install `new` iff the cell still holds `expected`; answer whether it did |
| `swap: aBlock` | read-modify-CAS retry loop; applies `aBlock` to the current value, retrying on contention; answers the value installed |

### 12.6b `ScopedValue`

A value bound for the dynamic extent of a block — see
[§8.8](#88-scoped-values-a-binding-for-the-extent-of-a-block).

| Selector | Meaning |
|----------|---------|
| `ScopedValue new` | a new instance whose default is `nil` |
| `ScopedValue default: anObject` | a new instance of the receiver (built by `new`) whose default is `anObject` |
| `value: anObject during: aBlock` | evaluate `aBlock` with the receiver bound to `anObject`; answer its value |
| `value` | the innermost visible binding, or the default |
| `default` | the default |

### 12.7 `Exception` / `Error` / `Warning`

| Selector | Meaning |
|----------|---------|
| `signal`, `signal:` | raise the exception |
| `messageText`, `messageText:` | read/set the message text |
| `return:` | handler action — yield a value from `on:do:` |
| `resume`, `resume:` | handler action — resume the protected computation |
| `retry` | handler action — re-run the protected block |
| `retryUsing:` | handler action — make the argument the protected block and run it under the same handlers (§8.4) |
| `pass` | handler action — yield to the enclosing handler; its resumption resumes the `signal` (§8.4) |
| `outer` | handler action — evaluate the enclosing handler; its resumption is answered here (§8.4) |
| `description` | the message text, or the class name when there is none |
| `isResumable` | whether `resume:` is allowed (§8.6) |
| `,` | an `ExceptionSet`: `on: ZeroDivide, KeyNotFound do: […]` |

### 12.8 Collections

See [§9](#9-collections) for the full per-class protocol. The shared iteration
protocol (`do:`, `collect:`, `select:`, `reject:`, `detect:`, `detect:ifNone:`,
`inject:into:`, `do:separatedBy:`, `count:`, `anySatisfy:`, `allSatisfy:`, `,`,
`asArray`, `size`, `isEmpty`, `notEmpty`, `species`) is bound on `Collection`.
`asValueSequence` is bound on `Collection` too (§9.11.1). `ValueSequence`
adds the class-side `new`, `new:`, `new:withAll:`, `with:` (one to eight
keywords) and `withAll:`, and the updates `with:`, `withFirst:`, `withLast:`,
`withAt:put:`, `withAt:insert:`, `withoutAt:`, `withoutFirst`, `withoutLast`,
`withoutFrom:to:`, `without:`, `withAll:`, `,`, `copyFrom:to:` and
`copyReplaceFrom:to:with:`. `ValueMap` adds `new`, `with:` and `withAll:`
and the updates `withAt:put:`, `withoutKey:` and `withAll:`; `ValueSet` adds
`new`, `with:` and `withAll:` and the updates `with:`, `without:`,
`withAll:`, `union:`, `intersection:` and `difference:`. The in-place
mutators of all three signal `ModificationForbidden` (§9.11).
`asValueMap` (on `Dictionary` and on a collection of `Association`s) and
`asValueSet` convert to them, and `asArray`, `asOrderedCollection`,
`asDictionary` and `asSet` back (§9.11.5).

### 12.9 `Import`

`Import from: aPathString` — load and return a module (see [§11](#11-modules)).

### 12.10 `Transcript`

`Transcript` writes to standard output: `show:`, `showCr:`, `cr`, `tab`,
`space`, `print:` (the argument's `printString`), `display:` and `<<`. Its
output is interleaved in order with `printNl` and `displayNl`.

### 12.11 Input and output

Since 0.5.0. The classes of §12.11.1–12.11.4 are kernel classes
(`lib/kernel/io.st`), always loaded; sockets and HTTP are the modules `net`
and `http` (§12.11.5–12.11.6). The tutorial's
[chapter 15](tutorial/15-input-and-output.md) teaches this protocol with
worked examples; the design record is
`docs/superpowers/specs/2026-09-29-io-design.md`.

Common rules:

- Text is a UTF-8 `String`; binary data is a `ByteArray`
  (an immutable value, `#[0 127 255]`; `utf8Encoded` and `utf8Decoded` convert
  text).
- Every operation that waits blocks the calling thread. While blocked, the
  thread is outside the garbage collector's quorum, so it never delays a
  collection. When the caller is a pool worker (an actor's method), the
  runtime starts another worker if fewer than the configured pool size (§10)
  would remain free, up to 256 threads in total; added workers remain until the
  program ends. An actor blocked in I/O handles no other message until the
  call returns (as with `wait`, D37).
- A program does not exit while an actor is still blocked in I/O: after the
  last top-level statement the runtime waits for running actor messages, so
  an unclosed `accept`, a pending read or an `HTTPServer` that was never sent
  `stop` keeps the process alive. `Smalltalk exit:` ends it regardless.
- Failures signal subclasses of `Error`:

| Class | Superclass | Signalled when |
|-------|------------|----------------|
| `FileSystemError` | `Error` | a file-system operation fails (permission denied, directory not empty, path is a directory, …) |
| `FileDoesNotExist` | `FileSystemError` | the path does not exist |
| `FileAlreadyExists` | `FileSystemError` | `createDirectory` on an existing path |
| `NetworkError` | `Error` | a socket, TLS or HTTP failure not covered below |
| `ConnectionRefused` | `NetworkError` | the connection is refused |
| `ConnectionTimedOut` | `NetworkError` | a connect, read or write exceeds its timeout; for a write, `bytesWritten` answers how many leading bytes went out (nil for a connect or a read) |
| `NameLookupFailure` | `NetworkError` | the host name does not resolve |
| `BodyTooLarge` | `NetworkError` | an HTTP body exceeds the limit it is read with (`HTTPServer maxBodySize:`) |
| `LineTooLong` | `Error` | `nextLineMax:` meets a longer line |
| `OSProcessError` | `Error` | a program cannot be started, or `OSProcess command:` exits non-zero |
| `InternalError` | `Error` | a library protoIO relies on fails for a reason that is neither the program's nor its environment's (in practice an OpenSSL failure) |

`messageText` names the operation, the path or address, and the system's
reason (`'cannot read /tmp/a.txt: No such file or directory'`).

#### 12.11.1 Streams: `IOStream` and `Stdio`

`Stdio stdin`, `Stdio stdout` and `Stdio stderr` answer `IOStream`s on the
standard descriptors. Output written through `Stdio stdout`, `Transcript`,
`printNl` and `displayNl` appears in program order. File streams (§12.11.2)
and sockets (§12.11.5) are `IOStream`s too.

| Selector | Meaning |
|----------|---------|
| `nextLine` | the next line without its terminator (`LF` or `CRLF`); nil at the end |
| `nextLineMax: bytes` | `nextLine` for untrusted input: a line longer than `bytes` signals `LineTooLong` |
| `next`, `next: n` | the next character; up to `n` characters as a String (nil at the end). Whole UTF-8 characters are read, never a part of one |
| `nextByteCount: n` | up to `n` bytes decoded as UTF-8 text, for protocols that count bytes (HTTP `Content-Length`) |
| `nextBytes: n` | the next `n` bytes, as a `ByteArray` |
| `upToEnd`, `contents` | everything up to the end |
| `atEnd` | whether the end has been reached (may wait for input) |
| `linesDo: aBlock`, `lines` | each remaining line; an Array of them |
| `nextPutAll: aString`, `nextPut: aCharacter`, `nextPutBytes: aByteArray` | write |
| `print: x`, `display: x`, `<< x`, `show: x`, `showCr: x` | write `printString` / `displayString` (`<<` writes a String as is) |
| `lf`, `cr`, `nl` | write a line feed (all three) |
| `crlf`, `space`, `tab` | write `CR LF`, a space, a tab |
| `flush` | flush buffered output (standard output is buffered and flushed at each line end) |
| `timeout: ms` | later reads and writes signal `ConnectionTimedOut` after `ms` milliseconds (nil: no limit): a read when one wait for input lasts that long, a write when the whole write does, however large (0.16.1) |
| `close`, `isClosed` | close the descriptor (idempotent) |

A write that times out has written exactly `bytesWritten` leading bytes of
its argument (of its UTF-8 encoding, for a String), and no others. On a
socket without TLS the stream goes on after them: writing the rest, `rest :=
bytes copyFrom: e bytesWritten + 1 to: bytes size`, continues it with
nothing lost or repeated. A TLS socket refuses every later write after a
failed one (`NetworkError`), because the TLS record in progress can only be
finished with the same bytes: close it. Before 0.16.1 (protoIO 0.7.1) a large
write to a peer that stopped reading could wait without limit, whatever the
timeout.

Several actors may share one stream: reads are serialised (each line goes to
exactly one reader) and so are writes, independently, so one actor can read a
socket while another writes to it. `close` wakes an actor blocked on a
socket; the descriptor itself is released when that actor returns. A write to
a pipe or socket whose reader has gone signals an error (`NetworkError`,
`FileSystemError`); only the program's own standard output keeps the Unix
behaviour of ending the program, so a filter piped into `head` stops.

#### 12.11.2 Files: `FileReference`, `File`, `FileSystem`

A `FileReference` names a path; it holds no open descriptor.
`'path' asFileReference`, `File named: 'path'`, `FileSystem workingDirectory`,
`FileSystem home`, `FileSystem temp` and `FileSystem root` answer one;
`ref / 'name'` answers a child reference.

```smalltalk
'/var/log/app.log.gz' asFileReference extension                  "=> 'gz'"
'/var/log/app.log.gz' asFileReference basenameWithoutExtension   "=> 'app.log'"
('/var/log' asFileReference / 'app.log') pathString              "=> '/var/log/app.log'"
```

| Selector | Meaning |
|----------|---------|
| `exists`, `isFile`, `isDirectory`, `isReadable`, `isWritable` | tests (false when the path does not exist) |
| `size`, `modificationTime`, `linkCount` | size in bytes; milliseconds since the Unix epoch; the number of hard links (names) of the file, symbolic links followed (since 0.11.0) (`FileDoesNotExist` when missing) |
| `pathString`, `fullName` | the path as given; the absolute path (`.` and `..` folded lexically, symbolic links kept) |
| `realPath` | the canonical reference (since 0.12.0): absolute, every symbolic link resolved, `.` and `..` folded physically; the part of the path that does not exist yet is appended as written and a dangling link is followed to its target, as Python's non-strict `os.path.realpath`; a link loop signals `FileSystemError` |
| `basename`, `basenameWithoutExtension`, `extension`, `parent` | name parts (`extension` is `''` when there is none) |
| `children`, `files`, `directories` | the entries of a directory, sorted by name |
| `contents`, `contents: aString`, `appendContents: aString` | read the whole file; replace it; append to it |
| `binaryContents`, `binaryContents: aByteArray` | the same with bytes, as a `ByteArray` |
| `lines`, `linesDo: aBlock` | the file's lines |
| `readStream`, `writeStream`, `appendStream` | an open `IOStream` (`writeStream` truncates) |
| `readStreamDo:`, `writeStreamDo:`, `appendStreamDo:` | evaluate the block with an open stream and close it afterwards, also on error; answer the block's value |
| `createFile`, `createDirectory`, `ensureCreateDirectory` | create (an empty file if missing; one directory; with parents, no error if present) |
| `delete`, `ensureDelete`, `deleteAll` | delete a file or empty directory (`FileDoesNotExist` if missing); the same without the error; a whole tree |
| `copyTo: ref`, `moveTo: ref`, `renameTo: 'name'` | copy or move a file; answer the destination |

Two references are `=` when their `fullName`s are equal.

**Bytes are a `String` or a `ByteArray`, never an `Array`.** Every write that
takes bytes or a String refuses an `Array` of Integers since protoST 0.10.0:
`contents:`, `appendContents:` and `binaryContents:` here, `IOStream >>
nextPutAll:` and `nextPutBytes:` (§12.11.1; standard streams, file streams and
sockets, TLS included) and UDP `send:` (§12.11.5). The `Error` names the
selector that was sent and the replacement, `ByteArray withAll: anArray` (or a
literal `#[1 2 3]`), and nothing is written. 0.9.0 accepted such an `Array`
with a deprecation warning (STATUS D45).

For a file read and written at explicit offsets, with `sync` and a lock, see
`BinaryFile` in [§12.12.2](#12122-binaryfile).

#### 12.11.3 The program and its environment

Sent to `Smalltalk`:

| Selector | Meaning |
|----------|---------|
| `arguments` | the words after the script path on the command line (§13), an Array of Strings |
| `programPath` | the script path as given on the command line |
| `getenv: name`, `environment` | an environment variable (nil when unset); all of them as a Dictionary |
| `setenv: name to: value` | set a variable for this process and the programs it starts |
| `exit: n`, `quit` | flush output and end the process now with status `n` (0–255); `exit: 0`. Pending `ensure:` blocks do not run and open files are not closed by the program (the operating system closes them) |
| `pid`, `hostName`, `platform` | process id; host name; `'linux'` on Linux |
| `workingDirectory`, `changeDirectory: path` | the current directory as a `FileReference`; change it |

A program that ends normally exits with status 0; an unhandled error prints
the error and its trace on standard error and exits with status 1.

#### 12.11.4 Other programs: `OSProcess`

```smalltalk
OSProcess command: 'echo ready'                                           "=> 'ready'"
(OSProcess run: 'tr' arguments: #('a-z' 'A-Z') input: 'abc') output      "=> 'ABC'"
(OSProcess shell: 'exit 2') exitCode                                      "=> 2"
```

| Selector (class side) | Meaning |
|-----------------------|---------|
| `run: program`, `run:arguments:`, `run:arguments:input:` | run a program (looked up on `PATH`, no shell) to completion, feeding `input` (a String, or nil) to its standard input; answer an `OSProcessResult` |
| `shell: commandLine`, `shell:input:` | the same through `/bin/sh -c` |
| `command: commandLine` | the command's standard output without its final newline; `OSProcessError` on a non-zero exit |
| `spawn: program arguments: anArray` | start a program that shares this process's standard streams; answer its pid at once. Send `waitFor:` to it eventually: until then a finished program remains a zombie process |
| `waitFor: pid` | wait for a spawned program; answer its exit status (128 + signal number when a signal ended it) |
| `kill: pid`, `kill: pid signal: n` | send `SIGTERM`, or signal `n` |

An `OSProcessResult` answers `exitCode`, `output`, `errorOutput` and
`succeeded` (`exitCode = 0`). A program that cannot be started signals
`OSProcessError`.

#### 12.11.5 Sockets: the `net` module

`Import from: 'net'` declares `Socket`, `ServerSocket` and `UDPSocket`.

| Selector | Meaning |
|----------|---------|
| `Socket connectTo: host port: p` | a connected TCP `Socket` (an `IOStream`); gives up after 10 s |
| `Socket connectTo:port:timeout: ms` | the same with another connect timeout |
| `Socket connectToTLS: host port: p` | connect, then `tlsHost: host` |
| `aSocket tlsHost: name` | start TLS on the connection, verifying the certificate against the system's trust store and that it names `name` |
| `aSocket tlsHostUnverified: name` | start TLS without verification (test servers only) |
| `aSocket peerName`, `peerAddress`, `localPort` | `'host:port'`; `#(host port)`; the local port |
| `ServerSocket listenOn: port` | listen on every interface; port 0 picks a free port |
| `ServerSocket listenOn: port host: '127.0.0.1'` | listen on one address |
| `aServer port`, `accept`, `acceptTimeout: ms`, `close` | the port listened on; the next connection (a `Socket`); the same or nil after `ms`; stop listening |
| `UDPSocket bindTo: port`, `bindTo:host:` | a bound UDP socket (port 0: any) |
| `aUDPSocket send: data to: host port: p` | send a datagram (a String or a `ByteArray`; an `Array` of Integers is refused since 0.10.0) |
| `receive`, `receiveTimeout: ms` | the next datagram as `{data. host. port}` with the data as a String; nil after `ms` |
| `receiveBytesTimeout: ms` | the same, with the data as a `ByteArray` |

Each write on a `Socket` is sent when it is made. There is no non-blocking
mode and no multiplexing of several sockets on one thread: serve each
connection from its own actor.

#### 12.11.6 HTTP: the `http` module

`Import from: 'http'` declares `HTTPClient`, `HTTPResponse`, `HTTPServer`
and `HTTPRequest` (and imports `net` and `json`). HTTP/1.1, one request per
connection.

| Selector | Meaning |
|----------|---------|
| `HTTPClient get: url`, `delete: url` | a request without a body |
| `HTTPClient post: url body: aString`, `put:body:` | with a text body |
| `HTTPClient post: url json: anObject`, `put:json:` | with `JSON stringify: anObject` as an `application/json` body |
| `HTTPClient request: method url: url headers: aDictionaryOrNil body: aStringOrNil` | any request |
| `HTTPClient timeout: ms` | connect and read timeout for later requests (default 30000) |

`http` and `https` URLs are accepted (`https` verifies as `tlsHost:` does);
chunked response bodies are decoded (as bytes, so a character split between
chunks arrives whole); redirects (301, 302, 303, 307, 308) are followed up to
five times. A relative `Location` resolves against the request URL
(RFC 3986); a redirect to another origin (scheme, host or port) is sent
without the headers the program passed; a redirect from `https` to `http`
signals `NetworkError`. A method, URL, header name or header value containing
a line break or another control character signals `Error` before anything is
sent. A request without a body sends no `Content-Length` (except `POST`,
`PUT`, `PATCH`); the user agent is `protoST/<version>`. The client answers an `HTTPResponse`: `status`,
`reason`, `headers` (lower-case names), `headerAt:`, `body`, `contents`,
`json`, `isSuccess` (2xx), `contentType`.

`HTTPServer on: port handler: aBlock` builds a server (port 0: any free port;
`port` answers the actual one). `start` serves on the calling thread until
`stop`; `startInBackground` serves on an actor and answers the server;
`stop` ends serving; `isRunning`. Each connection is handled by its own actor.
The handler receives an `HTTPRequest` (`method`, `path` percent-decoded,
`query` a `ValueMap`, `headers` a `ValueMap`, `headerAt:`, `body`, `json`,
`peer`; a value, §4.14.9) and
answers an `HTTPResponse` (built with `ok:`, `json:`, `status:body:`,
`notFound`, `noContent`, adjusted with `contentType:` / `headerAt:put:`), a
String (200, `text/plain`), nil (204) or any other object (200, its JSON). An
error the handler does not handle, or a response header containing a line
break, answers a plain 500 (`Internal Server Error`) and is reported on
standard error; the error's text is not sent to the client. Percent-decoding
reads `%XX` as UTF-8 bytes; `+` is a space only in the query.

Before the handler runs, the server refuses: a request line over 8 KiB (414);
a header line over 8 KiB or more than 100 header lines (431); a
`Content-Length` that is not a decimal integer (400); a body larger than
`maxBodySize` (413; `server maxBodySize: bytes`, default 64 MiB).

Not provided: HTTP/2, WebSockets, keep-alive, a TLS server, proxies.

### 12.12 Bytes, binary files and encodings

Since 0.9.0. The tutorial's [chapter 15](tutorial/15-input-and-output.md)
(§15.11) teaches this with worked examples; the design record is
`docs/superpowers/specs/2026-11-09-bytes-files-timers-design.md`. Classes:
`ByteArray`, `BinaryFile`, `MessagePack`, `MessagePackMap`, `MessagePackExt`,
`CRC32` and `HMAC`, all kernel classes (no import). The codecs, digests and
file operations are protoIO's (0.3.0 or later).

#### 12.12.1 `ByteArray`

An immutable sequence of integers from 0 to 255, written `#[1 2 255]` (also
inside a literal array: `#(#[1 2] 3)`). Like `String` it is a value, a direct
subclass of `Object`, not a collection: `isKindOf: SequenceableCollection` is
false, and it understands only the protocol below. Two byte arrays are `=`
when their contents are equal, and they work as `Set` elements and
`Dictionary` keys.

| Selector | Meaning |
|----------|---------|
| `ByteArray new`, `new: n`, `withAll: aCollection`, `fromHex: aString` | the empty one; `n` zero bytes; from a collection of integers 0-255 (a `ByteArray` answers itself); from hexadecimal digits (either case; an odd length or another character signals `Error`) |
| `ByteArray randomBytes: n` | `n` bytes from the operating system's cryptographically secure generator (since protoST 0.10.0, on protoIO 0.5.0's `random::bytes`), for identifiers, nonces and keys; `n` is a SmallInteger from 0 to 1048576 (1 MiB), anything else signals `InvalidArgument`. The answer is a `ByteArray` like any other: immutable, so it can be shared without a lock |
| `size`, `isEmpty`, `notEmpty`, `at:` | `at:` answers an Integer 0-255 (1-based); an index outside 1..size signals `SubscriptOutOfBounds` |
| `at:put:` | signals `ModificationForbidden` (D41) |
| `do:`, `inject:into:`, `asArray` | iteration, as over an Array |
| `collect:` | answers an `Array`, because the block may answer anything (D41) |
| `,`, `copyFrom:to:`, `copyReplaceFrom:to:with:` | new byte arrays; the replacement is a `ByteArray` or a collection of integers 0-255; bounds as `String` (`SubscriptOutOfBounds`) |
| `hex` | the lowercase hexadecimal `String` (`#[1 255] hex` is `'01ff'`) |
| `printString` | the literal form, `#[1 2 255]` |
| `readStream`, `writeStream` | a `ReadStream` over the bytes; an empty byte `WriteStream` (it ignores the receiver) |
| `utf8Decoded` / `String >> utf8Encoded` | text from bytes (strict UTF-8: no overlong forms, no surrogates, nothing above U+10FFFF, no truncation; an invalid sequence signals `Error` naming the byte and its position) / bytes from text |

```smalltalk
#[1 2 255] hex                        "=> '0102ff'"
(ByteArray randomBytes: 16) size       "=> 16"
(#[1 2 3] copyFrom: 2 to: 3)            "=> #[2 3]"
'héllo' utf8Encoded size                "=> 6"
#[104 195 169] utf8Decoded              "=> 'hé'"
```

A byte stream is `WriteStream on: ByteArray new`: `nextPut: anInteger`
(0-255), `nextPutAll: aByteArray`, `<<` (an Integer or a `ByteArray`),
`contents` (a new `ByteArray` on every call), `size`; and `ReadStream on:
aByteArray` with `next`, `next: n` (a `ByteArray`), `peek`, `atEnd`,
`position`, `position:`, `skip:`, `upTo:`, `upToEnd`. `nextPutAll:` and `<<`
take a `ByteArray` only: an `Array` of Integers goes in through `ByteArray
withAll:`, text through `utf8Encoded`. Anything else, and any non-byte, signals
`Error` (there is no implicit conversion, neither Latin-1 nor UTF-8).

**Numbers in bytes.** Indices are 1-based and checked: a read past the end
signals `SubscriptOutOfBounds`. `bigEndian:` takes `true` or `false`.

| Read (on a `ByteArray`) | Write (on a byte `WriteStream`; each answers its argument) |
|---|---|
| `unsignedByteAt:`, `signedByteAt:` | `nextPutUnsigned: n width: w bigEndian: b`, `nextPutSigned: n width: w bigEndian: b` with `w` 1, 2, 4 or 8 |
| `unsignedShortAt:bigEndian:`, `signedShortAt:bigEndian:` | |
| `unsignedLongAt:bigEndian:`, `signedLongAt:bigEndian:` (4 bytes) | |
| `unsignedLong64At:bigEndian:`, `signedLong64At:bigEndian:` (8 bytes) | (64-bit values above 2^53 - 1 are `LargeInteger`) |
| `float32At:bigEndian:`, `float64At:bigEndian:` | `nextPutFloat32:bigEndian:`, `nextPutFloat64:bigEndian:` |
| `unsignedIntegerFrom: start to: stop bigEndian: b` (any number of bytes) | |

A value that does not fit its width signals `Error`; it never wraps.
`nextPutFloat32:` rounds a finite `Float` to single precision and refuses one
beyond the single range. Floats travel as bit patterns, so `-0.0`, infinities
and NaN payloads survive.

`unsignedIntegerFrom:to:bigEndian:` answers the unsigned Integer that the
bytes from `start` to `stop` spell, of any length: a 16-byte oid is one call,
`oid unsignedIntegerFrom: 1 to: 16 bigEndian: true`. The high bit is never a
sign (`#[255 255] unsignedIntegerFrom: 1 to: 2 bigEndian: true` is 65535). A
value below 2^53 is a `SmallInteger`, a larger one a `LargeInteger`, built by
the primitive from 48-bit chunks. The range is that of `copyFrom:to:`: a
`stop` before `start` is empty and answers 0; otherwise a range past either
end signals `SubscriptOutOfBounds`.

**Checksums, digests and base64.** One-shot functions; there are no
incremental objects. A digest is a new `ByteArray` (raw bytes; `hex` prints it).

| Selector | Answers |
|----------|---------|
| `crc32`, `crc32Continuing: anInteger` | CRC-32 (zlib's) as an Integer in [0, 2^32) |
| `CRC32 combine: crcA with: crcB length: n` | the CRC of `a , b` from the two CRCs and the length of `b` |
| `blake2b: size`, `blake2b: size key: aKey` | BLAKE2b, `size` 1-64, key at most 64 bytes |
| `sha256`, `HMAC sha256Key: aKey message: aByteArray` | SHA-256; HMAC-SHA-256 |
| `base64Encoded` / `aString base64Decoded` | a `String` / a `ByteArray` |

```smalltalk
'hello' utf8Encoded crc32                "=> 907060870"
'hello' utf8Encoded base64Encoded        "=> 'aGVsbG8='"
```

`base64Decoded` is strict: the standard alphabet, correct padding, and
canonical trailing bits (`'abd='` and `'ab=='` are refused). It has no
URL-safe variant and skips no whitespace.

#### 12.12.2 `BinaryFile`

A handle to an open file with no position: every read and write names its
offset (from 0). It is created with `BinaryFile open: aPath options: anArray`
(a `String` or `FileReference`; the options are symbols from `#read #write
#create #exclusive #truncate #append #nonBlocking`; at least one of `#read`,
`#write`, `#append` is required; an unknown option signals `Error` before
anything is opened). `#nonBlocking` (0.18.0) opens with `O_NONBLOCK |
O_NOCTTY` on POSIX, so a FIFO with no writer, or a device, opens at once and a
terminal never becomes the controlling terminal; a regular file reads and
writes as without it. On Windows it is accepted and changes nothing. A
directory opens for reading on POSIX (its `stat` tells it); on Windows it
signals `FileSystemError`.

| Selector | Meaning |
|----------|---------|
| `append: aByteArray` | write at the end; answers the offset where the bytes start |
| `readAt: offset size: n` | up to `n` bytes as a `ByteArray`: fewer only at the end of the file, none past it |
| `writeAt: offset bytes: aByteArray` | overwrite, extending the file as needed; answers the receiver. A file opened with `#append` refuses it |
| `size`, `truncateTo: n` | the size; cut the file, or extend it with zero bytes |
| `linkCount` | the number of hard links (names) of the open file (since 0.11.0): read from the descriptor, so it describes the file opened even if its path was renamed or replaced since; 0 on POSIX once the last name was removed |
| `stat` | (0.18.0) the Array `FileReference >> stat` answers, `#(isFile isDirectory size modificationMillis readable writable linkCount)`, read from the descriptor (`fstat`; `GetFileInformationByHandle`). `isFile` is true for a regular file only: a FIFO, a socket, a device and a directory answer false. `readable` and `writable` say whether this `BinaryFile` was opened for reading and for writing |
| `realPath` | (0.18.0) a `FileReference` on the absolute path the system gives for the descriptor (Linux `/proc/self/fd`, macOS `F_GETPATH`, Windows `GetFinalPathNameByHandleW`), as the system says it (Linux's `' (deleted)'` suffix included); `nil` when the platform has no such query or it fails |
| `isSameFileAs: aPath` | (0.18.0) true when the path (a `String` or `FileReference`, symbolic links followed) names the open file: the same device and inode on POSIX, the same volume serial number and file index on Windows; false when the path cannot be examined. A path that holds a NUL byte names no file and answers false; unlike the `FileReference` selectors, which signal `Error` for it, this is deliberate: the question is whether the path names the open file, and it does not |
| `sync`, `dataSync` | data and metadata durable; data (with what is needed to read it) durable |
| `tryLock`, `lock`, `unlock` | an exclusive advisory lock on the open file: `tryLock` answers a Boolean, `lock` waits |
| `close`, `isClosed`, `path` | `close` releases the descriptor and the lock and is idempotent; any other use after `close` signals `Error` |
| `FileSystem replace: from with: to` | rename over an existing file atomically |
| `FileSystem syncDirectory: aPath` | make the entries of a directory durable |

The lock is the one ProtoBase's `OwnerLock` takes (`flock` on POSIX,
`LockFileEx` on Windows), so a protoST process and a Python ProtoBase process
exclude each other. It belongs to the open file, not to the process: a second
`BinaryFile` on the same path conflicts with the first. Writes take a
`ByteArray` only; a `String` is refused. The contract, in full, is the class
comment of `lib/kernel/binfile.st`:

- one appender at a time per file. In one process, on one `BinaryFile` object,
  the end guard refuses a conflicting call with `Error` (naming its selector)
  and does nothing: `append:` while an `append:`, a `truncateTo:` or a
  `writeAt:bytes:` that extends the file is in progress; `writeAt:bytes:`
  while a `truncateTo:` is, and, when it extends the file, while an `append:`
  is; `truncateTo:` while any of the three is. So the bytes of an `append:`
  land at the offset it answers, and no write lands past the end of a file a
  `truncateTo:` cut meanwhile. Appenders and writers in other processes, or
  through another `BinaryFile` over the same file, cannot be detected;
- two `writeAt:bytes:` over the same bytes are the caller's race, as in any
  file API;
- `append:` needs a regular file: on a pipe, a FIFO, a socket or a device it
  signals `FileSystemError`;
- a lock file named after the path of a data file excludes only the openers
  that reach the data file through that path. A store built that way names
  the lock after the resolved path, `(ref realPath pathString , '.lock')`, so
  a symbolic link to the data file (or to a directory above it) and its real
  path name the same lock, as ProtoBase's log does (`os.path.realpath`;
  since 0.12.0). It then opens the
  data file and checks `linkCount = 1` on the open `BinaryFile` before reading
  or repairing it, as ProtoBase's log does (`os.fstat(fd).st_nlink`): the
  check describes the file actually opened, not whatever the path names by
  the time it runs. The count is a snapshot: a name another process adds
  after the check is not seen;
- to read exactly the file a check of its path allowed (the path may be
  renamed or replaced between the check and the open; the descriptor cannot),
  open it with `#(#read #nonBlocking)`, so a FIFO cannot hold up the open,
  check that `(f stat at: 1)` says a regular file, compare `f realPath` with
  what was checked, or, where it is `nil`, ask `f isSameFileAs:` the checked
  path, and read from `f`. This is what `proto_db`'s `read_data_file` does
  with `O_NONBLOCK`, `fstat`, `/proc/self/fd` or `F_GETPATH`, and `samestat`
  (0.18.0);
- an unclosed `BinaryFile` stays open, with its lock, until `close` or the end
  of the program; the collector never closes it.

#### 12.12.3 `MessagePack`

| Selector | Meaning |
|----------|---------|
| `MessagePack encode: anObject` | the bytes (a `ByteArray`) |
| `decode: aByteArray`, `decode:strictKeys:` | the object; bytes after it signal `Error`; map keys must be `str` or `bin` unless `strictKeys:` is `false` |
| `decodeFirst: aByteArray` | an `Association`: the first object -> the number of bytes it took; trailing bytes allowed |
| `decodeOrdered:`, `decodeOrdered:strictKeys:` | as `decode:`, but each map is a `MessagePackMap` holding its `Association`s in wire order |
| `MessagePackMap withAll: anArray` | an ordered map from an Array of `Association`s; `associations`, `size`, `at:ifAbsent:` (the last entry for a key) |
| `MessagePackExt type: n data: aByteArray` | an ext value (`n` from -128 to 127); `type`, `data` |

| protoST | MessagePack | Decoded as |
|---------|-------------|------------|
| `nil`, `true`, `false` | nil, bool | the same |
| an Integer, -2^63 to 2^64 - 1 | the smallest int / uint | an Integer |
| a `Float` | float 64 | a `Float` (a float 32 widens) |
| a `String`, a `Symbol` | str (UTF-8) | a `String` |
| a `ByteArray` | bin | a `ByteArray` |
| an `Array`, an `OrderedCollection`, a `ValueSequence` | array | an `Array` |
| a `Dictionary`, a `ValueMap` | map, entries in no specified order | a `Dictionary` |
| a `MessagePackMap` | map, in the order it holds | a `MessagePackMap` (`decodeOrdered:` only) |
| a `MessagePackExt` | ext | a `MessagePackExt` (ext -1, the timestamp, too) |

A `ValueSequence` and a `ValueMap` (§9.11) encode to the same bytes as the
`Array` and the `Dictionary` holding the same elements; decoding is
unchanged, so they come back as an `Array` and a `Dictionary` (send
`asValueSequence` / `asValueMap` to the result for a value again). A
`ValueSet`, like a `Set`, has no MessagePack form.

Anything else signals `Error` ("MessagePack cannot encode an instance of
...") and so does an Integer outside the range and a cyclic structure. A
structure nested deeper than 1024 levels signals `MessagePackDepthExceeded`, an
`Error`, on encode and on decode, so a caller can name its own limit without
reading the message. Decoding refuses truncated input,
invalid UTF-8 in a `str` and, by default, a map key that is not `str` or
`bin`. The bytes are those of msgpack-python as ProtoBase uses it
(`use_bin_type=True`, `raw=False`): `tests/cli/test_cli_binary_interop.sh`
exchanges documents with CPython in both directions when `python3` and
`msgpack` are installed.

### 12.13 Exact decimals: the `decimal` module

Since 0.10.0. `Import from: 'decimal'` binds the global
`Decimal`: an exact decimal value, a sign, a coefficient and a power-of-ten
exponent, or one of the special values Infinity, NaN and sNaN. The model and
the text are those of the General Decimal Arithmetic specification as
Python's `decimal` module implements them, which makes `Decimal` the value of
ProtoBase's `@dec` (format-spec "Decimal text"). It is written in protoST over
`LargeInteger` (`lib/decimal.st`).

A `Decimal` is a value **without arithmetic** (STATUS D49): it parses,
prints, compares and converts to an exact fraction. There is no context, no
precision and no rounding, so nothing is lost: `1.20` keeps its trailing
zero, `-0` its sign. `Decimal` is a value class (§4.14.9, since 0.20.2): a
`Decimal` is born complete, and a reflective write into it signals
`ModificationForbidden`.

| Message | Meaning |
|---------|---------|
| `Decimal fromString: aString` | parse Python's `Decimal(str)` grammar (below); a bad string signals `Error` naming it |
| `Decimal sign: s coefficient: c exponent: e` | the finite value (-1)^s × c × 10^e; `s` is 0 or 1, `c` a non-negative Integer, `e` an Integer |
| `Decimal infinity: s` | `Infinity` (s = 0) or `-Infinity` (s = 1) |
| `Decimal nan: p signaling: aBoolean sign: s` | a NaN with payload `p` (a non-negative Integer) |
| `sign` | 0 or 1; `-0` has sign 1 |
| `coefficient` `exponent` | of a finite value; `nil` for Infinity and NaN |
| `payload` | of a NaN (0 when it has none); `nil` otherwise |
| `isFinite` `isInfinite` `isNaN` `isSignaling` `isZero` | the kind; `isNaN` is true for a quiet and a signaling NaN |
| `printString` | the to-scientific-string, Python's `str(Decimal)` |
| `asExactFraction` | an Integer or a reduced `Fraction`; Infinity and NaN signal `Error` |
| `=` `~=` `<` `<=` `>` `>=` | exact comparison with a `Decimal` or any `Number`, in both directions |
| `hash` | consistent with `=` across `Integer`, `Fraction`, `Float` and `Decimal` (cost: see below) |
| `sameRepresentationAs:` | kind, sign, coefficient (or payload) and exponent all equal |

**Text in.** An optional sign, then digits with an optional point and an
optional exponent (`e` or `E`, an optional sign, digits), or `Infinity` /
`Inf`, or `NaN` / `sNaN` followed by optional payload digits; letters are
case-insensitive, digits are ASCII. Python also accepts surrounding
whitespace, underscores between digits and non-ASCII digits; `fromString:`
refuses them.

**Text out.** With `c` the coefficient's `n` digits, `e` the exponent and
`a = e + n - 1` the adjusted exponent: the plain form when `e <= 0` and
`a >= -6` (`1.20`, `0.000001`, `-0.00`), otherwise one digit, the rest after a
point, and `E` with the signed adjusted exponent (`1E-7`, `-1.5E+30`, `1E+2`,
`0E-10`). Specials print as `Infinity`, `NaN123`, `sNaN` (no payload digits
when the payload is 0), with a leading `-` for sign 1.

```smalltalk
Import from: 'decimal'.
(Decimal fromString: '1e5') printString        "=> '1E+5'"
(Decimal fromString: '.5') printString         "=> '0.5'"
(Decimal fromString: 'nan0123') printString    "=> 'NaN123'"
(Decimal fromString: '1.25') asExactFraction printString   "=> '(5/4)'"
(Decimal fromString: '1.00') = 1               "=> true"
1 = (Decimal fromString: '1.00')               "=> true"
(Decimal fromString: '0.1') = 0.1              "=> false"
(Decimal fromString: '1.0')
    sameRepresentationAs: (Decimal fromString: '1.00')   "=> false"
```

**Comparison.** Values compare exactly: a finite `Float` is read through its
`asExactFraction`, so the decimal `0.1` is not the binary `Float` `0.1`. The
comparison is symmetric, as in Python: with a number as the receiver
(`1 = aDecimal`, `(1/2) < aDecimal`), the numeric primitives and `Fraction`
ask the `Decimal` through `adaptToNumber:andSend:`, the double dispatch
`Fraction` uses, so `1`, `1.0` and `1.00` are one key of a `Set` or a
`Dictionary` whichever is added first. Arithmetic with a number, from either
side, signals `Error` (D49). The infinities order at the ends and equal the
`Float` infinities. A NaN, quiet or signaling, `Decimal` or `Float`, is never
`=` (so `~=` answers true), and `<`, `<=`, `>`, `>=` with one signal `Error`;
so does ordering against an object that is not a number. Python's `==`
signals for a signaling NaN; protoST's `=` answers `false`, because `=` is
what collections send. Ordering and equality never build a power of ten
larger than the operands' own digits, so `1E+999999 > 9E+999998` is
immediate.

**Cost of `hash` and `asExactFraction`.** `hash` is Python's hash of a
`Decimal` (§12.2, *Numeric hash*): the coefficient times 10^exponent modulo
2^61 - 1, the power taken modulo 2^61 - 1, so its cost grows with the length
of the exponent, not its value, and `1E+999999999999` hashes at once. A
signaling NaN cannot be hashed (`Error`, as Python's `TypeError`).
`asExactFraction` builds the exact value, so its cost grows with the size of
the exponent, without bound: for `1E+999999999999` it would try to build
10^(10^12) and exhaust memory. Do not convert a `Decimal` with an exponent of
untrusted size.

### 12.14 Calendar values: the `calendar` module

Since 0.10.0. `Import from: 'calendar'` binds the globals
`CalendarDate`, `TimeOfDay`, `DateTime`, `TimeSpan`, `ZoneOffset`, `ZoneName`
and the error `TimeZoneUnavailable` (a subclass of `Error`). They are exact,
immutable calendar values that count microseconds over the proleptic
Gregorian calendar, years 1 to 9999, with the model of Python's `datetime`
module (`date`, `time`, `datetime`, `timedelta`, `timezone`) as ProtoBase's
format 4 stores it (`@date`, `@time`, `@dt`, `@td`). They are written in
protoST (`lib/calendar.st`).

They are protoST's own classes (STATUS D50): the kernel's `Date`, `Time` and
`Duration` (§9.7 of the tutorial) keep their meaning and are not replaced by
the import. There is **no IANA time-zone database**: a `ZoneName` keeps its
key as text, and anything that needs the zone's rules signals
`TimeZoneUnavailable`.

**Zones.**

| Message | Meaning |
|---------|---------|
| `ZoneOffset microseconds: us name: aString` | a fixed offset east of UTC, \|us\| < 86400 × 10^6, with a name (Python's `timezone(timedelta(microseconds=us), name)`) |
| `ZoneOffset microseconds: us` | the same, named as Python names an unnamed offset: `UTC` for 0, else `UTC-03:00`, `UTC+05:30`, with `:SS` and `.ffffff` only when not zero |
| `ZoneOffset utc` | offset 0, named `UTC` |
| `microseconds` `name` `isoOffset` | the offset, the name, and the offset as `+HH:MM[:SS[.ffffff]]` |
| `ZoneName key: aString` | an IANA zone (`America/Argentina/Buenos_Aires`), kept as a non-empty String; no rules |
| `key` | the key |

A `ZoneOffset` is `=` to another of the same offset whatever the names (as
Python's `timezone`); a `ZoneName` to another of the same key. Zones have no
order.

**Dates, times and spans.**

| Message | Meaning |
|---------|---------|
| `CalendarDate year: y month: m day: d` | a day of years 1..9999 |
| `CalendarDate fromOrdinal: n` | the day number `n` (1 is 0001-01-01, 3652059 is 9999-12-31), Python's `date.fromordinal` |
| `year` `month` `day` `ordinal` | the fields; `ordinal` is Python's `toordinal` |
| `TimeOfDay hour: h minute: mi second: s microsecond: us fold: f zone: z` | a wall clock; `fold` is 0 or 1 (PEP 495), `z` is `nil`, a `ZoneOffset` or a `ZoneName` |
| `TimeOfDay hour: h minute: mi second: s` | naive, microsecond 0, fold 0 |
| `hour` `minute` `second` `microsecond` `fold` `zone` `microsecondsSinceMidnight` | the fields |
| `TimeSpan days: d seconds: s microseconds: us` | a signed duration, normalised as Python's `timedelta`: 0 ≤ `seconds` < 86400, 0 ≤ `microseconds` < 10^6, \|`days`\| ≤ 999999999 (beyond, `Error`); Integer arguments only |
| `TimeSpan microseconds: n` | the duration of `n` microseconds |
| `days` `seconds` `microseconds` `totalMicroseconds` | the normalised fields and the whole duration |

**Date and time.**

| Message | Meaning |
|---------|---------|
| `DateTime year:month:day:hour:minute:second:microsecond:fold:zone:` | from a wall clock: naive with `nil`, at a fixed offset with a `ZoneOffset`; with a `ZoneName` it signals `TimeZoneUnavailable` (turning a wall clock into an instant needs the zone's rules) |
| `DateTime utcFields: anArray zoneName: aZoneName` | the **instant form**: the seven fields of `anArray` (year, month, day, hour, minute, second, microsecond) are the UTC instant; `fold` is 0 |
| `DateTime utcOrdinalMicroseconds: n zone: aZone` | the value of the UTC instant `n` (microseconds since 0001-01-01T00:00) at a `ZoneOffset` (its fields are the wall clock there), or the instant form for a `ZoneName`; the fields must lie in years 1..9999 |
| `DateTime fromUnixMicroseconds: n zone: aZone` | the same for `n` microseconds since 1970-01-01T00:00Z (the count of `Time utcMicroseconds`) |
| `DateTime unixEpochOrdinalMicroseconds` | `62135596800000000`: 1970-01-01T00:00Z on the ordinal scale, the offset between the two counts |
| `DateTime nowUTC` | now, at `ZoneOffset utc`: `fromUnixMicroseconds: Time utcMicroseconds zone: ZoneOffset utc` (needs protoST 0.10.0) |
| `year` … `microsecond` `fold` `zone` | the fields (the UTC instant for the instant form) |
| `isNaive` `isInstantForm` | zone `nil`; zone a `ZoneName` |
| `localOrdinalMicroseconds` | the fields' microseconds since 0001-01-01T00:00 |
| `utcOrdinalMicroseconds` | the UTC instant since 0001-01-01T00:00: the fields minus the offset, or the fields of the instant form; a naive value signals `Error` |
| `unixMicroseconds` | the same instant since 1970-01-01T00:00Z (negative before it); a naive value signals `Error` |
| `wallClock` | the receiver; the instant form signals `TimeZoneUnavailable` |
| `date` `time` | the wall-clock `CalendarDate` and naive `TimeOfDay`; the instant form signals `TimeZoneUnavailable` |

**Two epochs, two names.** Every selector with `Ordinal` in its name counts
from 0001-01-01T00:00, the ordinal epoch of `CalendarDate` and of ProtoBase's
format (its order keys and hashes); every selector with `Unix` in its name
counts from 1970-01-01T00:00Z, as `Time utcMicroseconds` does. No selector is
shared between the two counts, and `unixEpochOrdinalMicroseconds` is the only
place the offset between them is written, so no caller adds it by hand.

**Comparison.** As Python compares the values. `CalendarDate` orders by day,
`TimeSpan` by duration. A `TimeOfDay` that is naive or in a `ZoneName` has no
offset (a time has no date), so it compares by wall clock; a fixed-offset one
by wall clock minus offset. A naive `DateTime` compares by its fields, an
aware one (fixed offset or instant form) by its UTC instant, so two aware
values of one instant in different zones are `=`. `fold` never takes part.
Two instant-form values of one zone also compare by instant, where Python
compares their wall clocks; the two disagree only inside a repeated
wall-clock hour (D50). A
naive value is never `=` to an aware one, and ordering the two signals
`Error`; so does ordering against another class. `=`, `~=`, `<`, `<=`, `>`,
`>=`, `max:` and `min:` are understood by all four value classes, and `hash`
agrees with `=` everywhere.

**Text out.** `printString` is Python's `str()`: `2026-11-10`,
`01:02:03.000040+05:30`, `2026-11-10 12:00:00-03:00`,
`-1 day, 23:59:59`; a `ZoneOffset` prints its name. Where Python would need the
zone's rules, the key is shown instead: a `TimeOfDay` in a `ZoneName` prints
`12:00:00[Europe/Paris]`, and the instant form prints its UTC fields, `Z` and
the key, `2026-11-01 06:30:00Z[America/New_York]` (the RFC 9557 reading: the
instant is known, the local offset is not).

```smalltalk
Import from: 'calendar'.
(CalendarDate year: 2000 month: 2 day: 29) ordinal          "=> 730179"
(CalendarDate fromOrdinal: 3652059) printString             "=> '9999-12-31'"
(DateTime fromUnixMicroseconds: 0 zone: ZoneOffset utc)
  utcOrdinalMicroseconds                                    "=> 62135596800000000"
(TimeSpan days: 0 seconds: -1 microseconds: 0) days         "=> -1"
(TimeSpan days: 0 seconds: -1 microseconds: 0) seconds      "=> 86399"
(DateTime year: 2026 month: 11 day: 10 hour: 12 minute: 0 second: 0
   microsecond: 0 fold: 0 zone: (ZoneOffset microseconds: -10800000000))
  = (DateTime year: 2026 month: 11 day: 10 hour: 15 minute: 0 second: 0
       microsecond: 0 fold: 0 zone: ZoneOffset utc)         "=> true"
(DateTime utcFields: #(2026 11 1 6 30 0 0)
   zoneName: (ZoneName key: 'America/New_York')) wallClock  "signals TimeZoneUnavailable"
```

Every out-of-range field, wrong type or wrong zone signals `Error` naming the
value. Each class is a value class (§4.14.9, since 0.20.2): a value is born
complete from its generated constructor, which checks its fields before
birth, and a reflective write into it signals `ModificationForbidden`. Its
generated updates (`withDay:`, `withZone:`, …) replace a stored field and
convert nothing: `withZone:` of a `DateTime` keeps its fields (§4.14.9).

### 12.15 Clocks: `Time`

The kernel's `Time` reads two clocks, and the selector says which:

| Selector | Answers |
|----------|---------|
| `Time utcMicroseconds` | the wall clock: microseconds since 1970-01-01T00:00Z (the Unix epoch, leap seconds not counted), a SmallInteger, since protoST 0.10.0, on protoIO 0.5.0's `clock::utcMicroseconds`. It dates events and is comparable across processes and machines, but it follows the system clock when that is set or adjusted, so it can jump in either direction. `DateTime nowUTC` (§12.14) is built on it |
| `Time microsecondClockValue`, `Time millisecondClockValue` | a **monotonic** clock (the steady clock) with an unspecified origin: only the difference between two readings means anything, and it never goes backwards. It measures durations (`Time millisecondsToRun:`, `timeToRun`) and must not be used as a date |
| `Time now` | the local time of day (§9.7 of the tutorial) |

Pharo's `microsecondClockValue` is a wall clock; protoST's is monotonic, and
the wall clock has its own name, `utcMicroseconds`, so that neither reading is
mistaken for the other.

```smalltalk
Time utcMicroseconds > 1767225600000000   "=> true"
```

### 12.16 Identifiers: the `uuid` module

Since protoST 0.10.0. `Import from: 'uuid'` binds the global `UUID`: a
universally unique identifier as RFC 4122 defines it, 16 bytes in RFC 4122
(big-endian) order. The meaning is Pharo's, an identifier whose `UUID new` is
a fresh random one; the protocol and the text are those of Python's
`uuid.UUID`, which makes `UUID` the value of ProtoBase's `@uuid`. It is
written in protoST over `ByteArray` (`lib/uuid.st`).

| Message | Meaning |
|---------|---------|
| `UUID new` | a version-4 UUID (RFC 4122 §4.4): `ByteArray randomBytes: 16` (the operating system's secure generator, §12.12.1) with the version nibble (high four bits of byte 7) set to 4 and the variant (two high bits of byte 9) set to `2r10` |
| `UUID fromBytes: aByteArray` | the UUID of exactly 16 bytes; anything else signals `Error` naming it |
| `UUID fromString: aString` | 32 hexadecimal digits, or the 36-character form (8-4-4-4-12 digits joined by hyphens), in either case; anything else (another length, a misplaced hyphen, a non-hex character, braces, a `urn:uuid:` prefix, surrounding whitespace, a non-String) signals `Error` naming it |
| `bytes` | the 16 bytes, a `ByteArray` (immutable) |
| `hex` | the 32 lowercase hexadecimal digits (Python's `uuid.hex`) |
| `printString`, `displayString` | the 36-character lowercase form (Python's `str(uuid)`) |
| `asInteger` | the unsigned big-endian value, 0 to 2^128 - 1 (Python's `uuid.int`) |
| `=`, `hash` | equal bytes, with any `UUID`, an instance of a subclass included (as Python's `isinstance`); never `=` to a non-UUID (its own `bytes`, `hex` or `asInteger` included). `hash` is `asInteger hash`, so it equals Python's `hash(uuid)` |
| `<`, `<=`, `>`, `>=` | compare `asInteger`; against a non-UUID they signal `Error` |

`UUID` is a value class (§4.14.9, since 0.20.2): a `UUID` is born complete
from its generated constructor `bytes:`, a reflective write into it signals
`ModificationForbidden`, and its bytes are a `ByteArray`, itself immutable.

```smalltalk
Import from: 'uuid'.
u := UUID fromString: '12345678123456781234567812345678'.
u printString        "=> '12345678-1234-5678-1234-567812345678'"
u asInteger          "=> 24197857161011715162171839636988778104"
((UUID new bytes at: 9) bitShift: -6)   "=> 2"
```

---

## 13. The CLI

The runtime executable is `protost`.

| Invocation | Effect |
|------------|--------|
| `protost script.st [args...]` | Run `script.st`; only what the program prints is shown. The words after the script path are the program's own arguments (`Smalltalk arguments`, §12.11.3); the process exits with the status the program sets (`Smalltalk exit:`), 1 after an unhandled error, 0 otherwise. |
| `protost --print-last script.st [args...]` | Run `script.st`, then print the value of its last top-level statement. Options go before the script path; everything after it is passed to the program. |
| `protost - [args...]` | Read the script from standard input (also with `--print-last`); diagnostics call it `<stdin>`. |
| `./script.st [args...]` | Run an executable script whose first line is `#!/usr/bin/env protost` ([§13.3](#133-scripts-as-commands)). |
| `protost -e '<expr>'` | Evaluate the expression and print the result. |
| `protost -i` | Start the interactive REPL. |
| `protost -d script.st` | Run the script under the CLI debugger. |
| `protost --dap` | Run the Debug Adapter Protocol server over stdin/stdout. |
| `protost --dump-ast script.st` | Parse and print the AST (development aid). |
| `protost venv create [path]` | Create a venv (default `.venv`). |
| `protost venv activate [path]` | Print the command that activates the venv: `. <venv>/bin/activate` (POSIX shells), `call <venv>\bin\activate.bat` on Windows. `venv create` writes `activate` (sh, bash, zsh), `activate.fish`, `Activate.ps1` (PowerShell), and `activate.bat` / `deactivate.bat` (cmd.exe) on every platform. |
| `protost venv info` | Show the active venv. |
| `protost --help` / `--version` | Usage / version. |

### 13.1 The REPL

`protost -i` starts a read-eval-print loop. It auto-detects incomplete input
(unbalanced brackets, an unfinished multi-line method) and keeps reading at a
continuation prompt. Each result is printed. The session is persistent:
variables, classes and methods defined at one prompt remain available at the
next. A variable assigned at the prompt is a global ([§4.9](#49-globals)), and a
block evaluated at the prompt reads and assigns it as that global
(`s := 0.` then `#(1 2) do: [ :x | s := s + x ]` leaves `s` at 3), unless the
block declares a temporary or argument of the same name.

Ctrl-C at the prompt cancels the line being typed, and a multi-line form being
entered; during an evaluation it interrupts the evaluation, which reports
`Interrupted`, and the REPL prompts again. A second Ctrl-C while the first is
still pending (an evaluation blocked where it cannot be interrupted, such as a
network wait) ends the process as the platform's own Ctrl-C does.

Meta-commands begin with `:` and are recognised only at the primary prompt
(never mid multi-line input). An unrecognised `:foo` reports `unknown command`.

| Command | Effect |
|---------|--------|
| `:help`, `:h` | List the meta-commands. |
| `:quit`, `:q` | Exit the REPL (`Ctrl-D` also exits). |
| `:load <path>` | Read a `.st` file and execute it in the current session. Its definitions and variables persist exactly as if the text had been typed. A clean run is confirmed; a parse / compile / runtime error is reported and the session continues. |
| `:reset` | Discard all session state — every user variable, class and method — and start a fresh runtime. |
| `:vars`, `:env` | List the user-defined globals in the session (variables and classes), each with a short rendering of its value. Built-in names (`Object`, `Array`, …) are not shown. |
| `:time <expr>` | Evaluate `<expr>`, print its result, then report the wall-clock time it took. |
| `:history` | Show the most recent input lines. |

Meta-commands are a REPL feature only — they have no effect on
`protost script.st` or `protost -e`.

> Bytecode compilation (`protost compile`) is not implemented and is no longer
> advertised in the usage text. `main:` selector auto-invocation is not
> implemented. See [§14](#14-known-deviations).

### 13.2 Single runtime per process

A protoST runtime must be the **only** `STRuntime` in its process: a second
`STRuntime` in the same process can mis-resolve module imports, because
protoCore's module provider and module cache are process-wide (D2, see
[§14](#14-known-deviations)). The CLI always constructs exactly one, so this
matters only to a program that embeds protoST.

### 13.3 Scripts as commands

When the first two bytes of a source file are `#!`, its first line is a Unix
interpreter line and protoST skips it. A script that starts with

```console no-run
#!/usr/bin/env protost
```

and has execute permission (`chmod +x`) runs as a command, takes its
arguments from `Smalltalk arguments`, and reports its result through its exit
status (`Smalltalk exit:`, §12.11.3). Such scripts read `Stdio stdin` and
write `Stdio stdout` (§12.11.1), so they chain in pipelines with each other
and with the Unix tools. The line is skipped wherever source is read
(`protost script.st`, `protost -`, `-d`, `--dump-ast`, imported modules), and
the lines after it keep their numbers in diagnostics. `#!` anywhere other
than the first two bytes is not special.

On Linux the interpreter line passes at most one argument to `env`, so an
interpreter option needs `env -S`: `#!/usr/bin/env -S protost --print-last`.
Windows has no interpreter lines; there the script runs as
`protost script.st`, and its first line is still skipped.
`examples/unix/` holds two such filters.

---

## 14. Known deviations

Where protoST differs from Smalltalk-80 (and from Pharo, the dialect most
readers know), on purpose or not yet implemented. The catalogue for a
Smalltalk programmer, with what to write instead, is
[Tutorial chapter 14](tutorial/14-for-the-smalltalk-programmer.md#144-deviations-from-smalltalk-80);
[`docs/STATUS.md`](STATUS.md) is the live tracker with repros, ids and fixing
commits. Summary as of 0.4.0, updated for changes merged since:

- **Deliberate:** programs are files, not an image; a blank line ends a
  method body (D33); a script is its top-level forms, run in order (D12);
  strings are immutable (D34); short symbols are represented as the equal
  strings (D35); a few printed forms differ (D36); an actor that waits
  is not re-entrant (D37); recursion depth is bounded with a catchable error
  (D38); one runtime per process (D2); `addBehavior:` reaches future
  instances only (D21).
- **Not implemented:** `thisContext` is reserved: using it is a compile error (D17); the
  metaclass protocol is partial (`Behavior`, `Class` and `Metaclass` exist,
  §4.7, D52; there is no `ClassDescription` and no method objects, so
  `lookupSelector:` answers a class, not a CompiledMethod).
- **Explicit state (0.17.0):** instance-variable modifiers, with constants
  checked at the end of construction and a write-once assignment silent for
  an equal value (D60); waits refused inside `update:with:` (D61); the checked
  constant read, `UnsetConstantError` and `instVarIsSet:` (D62);
  `setInstVar:from:to:` deprecated (D63, removed in 0.20.0); kernel constructors other than `new`
  do not send `initialize`, so a subclass with constants writes its own
  constructor (D72). The other gaps found while building it are D64 and
  D67-D70; `deepCopy` does not send `shallowCopy`, as in Pharo (§4.13.5).
- **Explicit state II (0.20.0):** value classes, fixed at birth, with a
  pre-birth `initialize` and no freeze (D74, §4.14); the value collections
  `ValueSequence`, `ValueMap` and `ValueSet`, protoST's own names, whose
  mutators are refused (D75, §9.11); literal arrays are read-only, as in
  Pharo, not the Blue Book (D76, §2.9); every `Association` the kernel makes
  is a value, unlike Pharo's (D77, §9.9); the value literal `#{ ... }`, which
  no dialect has (D78, §2.9); `setInstVar:from:to:` removed (D63). A closure
  environment whose captured variables are never assigned after capture,
  and an integer `Interval`, are born immutable; a program cannot tell,
  except that `instVarNamed:put:` on such an `Interval` is refused (§6.3,
  §9.5). Since 0.20.1 a `NumericInterval` is born immutable too (§9.5).
- **Bytes and timers (0.9.0):** a `ByteArray` is immutable and has no
  `asString`, it is not a collection (D41); a `BinaryFile` has no position
  (D46); MessagePack encodes a Symbol as `str` (D47); `Future` deadlines are
  protoST's own (D48).
- **Decimals (0.10.0):** `Decimal` (the `decimal` module) is a value
  without arithmetic: parse, print, compare, `asExactFraction`; no context,
  no rounding (D49).
- **Calendar values (0.10.0):** the `calendar` module's `CalendarDate`,
  `TimeOfDay`, `DateTime`, `TimeSpan`, `ZoneOffset` and `ZoneName` are
  protoST's own classes, counting microseconds, beside the kernel's `Date`,
  `Time` and `Duration`; there is no IANA database, so a wall clock in a named
  zone signals `TimeZoneUnavailable` (D50, §12.14).
- **Input and output (0.5.0):** blocking calls only, with no multiplexing of
  several sockets on one thread; no HTTP/2, WebSockets, keep-alive or TLS
  server (§12.11). Native Windows since 0.6.0 (`docs/INSTALLATION.md`,
  *Windows (MSVC)*).
- **Open bugs:** two low-severity reflection bugs that predate 0.17.0:
  `superclass` can answer a mixin, or a class `addBehavior:` rebuilt (D65),
  and a metaclass's `allInstVarNames` can miss a second mixin's variables
  (D66) (see `STATUS.md`); S19 was closed in 0.4.0, S3 in 0.10.0.

Closed before 0.4.0 and now as in Smalltalk-80: `new` sends `initialize`
(D4), `Transcript` (D10), class variables assigned from instance methods (D19),
per-activation block variables (D30), `Character`, exact `Fraction` division,
`doesNotUnderstand:` overrides.

---

*End of the protoST Language Reference.*
