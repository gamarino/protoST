# Chapter 5 — Classes, objects, methods

[Tutorial index](../TUTORIAL.md) · Previous: [Chapter 4](04-blocks.md) · Next: [Chapter 6 — Non-local return](06-non-local-return.md)

---

So far you have sent messages to objects the language gave you — integers,
strings, arrays, booleans. This chapter shows you how to define your *own*
objects: how to declare a class, give it state, give it behaviour, and weave
classes into a hierarchy.

## 5.1 Declaring a class

A class is declared by sending the message `subclass:instanceVariableNames:` to
an existing class — almost always `Object`, the root of the hierarchy:

```smalltalk
Object subclass: #Account
  instanceVariableNames: 'balance owner'.
```

Read it as the message send it is: receiver `Object`, selector
`subclass:instanceVariableNames:`, first argument the symbol `#Account` (the
new class's name), second argument the string `'balance owner'` (its instance
variables, space-separated). Executing this statement *creates* the class — a
class declaration is a runtime form, not a compile-time directive — and binds
the new class as a global named `Account`.

A class with no instance variables can omit the second keyword entirely:

```smalltalk
Object subclass: #Animal.
```

> **In Python** a class is `class Account: …`, a block of code under a header.
> **In JavaScript** it is `class Account { … }`. **In protoST** there is no
> class *block* — the declaration is a single message send, and the methods are
> added afterwards, one statement at a time (§5.3). The class is not a lexical
> container; it is an object you keep sending messages to.

> **Smalltalker note.** This is the familiar `subclass:instanceVariableNames:`
> message (with an optional `classVariableNames:`), and the file-out style of
> one declaration plus separate method definitions will be second nature.
> There are no `category:`, `package:` or `poolDictionaries:` keywords: a
> declaration that uses them is a parse error ("unknown keyword in class
> declaration"), so drop them when you bring code over from Pharo.
> [Chapter 14](14-for-the-smalltalk-programmer.md) catalogues the object-model
> differences in full.

## 5.2 Creating instances

An instance is made by sending `new` to the class:

```smalltalk
a := Account new.
```

`new` makes a fresh object whose instance variables all start as `nil`, then
sends it `initialize` and answers it. A class that needs starting values
defines `initialize`; a class that does not inherits an empty one.

> **In Python** this is `__init__`, called for you by `Account()`. **In
> JavaScript** it is the `constructor`. **In protoST**, as in Pharo, it is the
> `initialize` method, called for you by `new`. (`basicNew` makes an instance
> without sending `initialize`, for the rare case that needs it.)

## 5.3 Defining methods with `>>`

A method is defined with the `>>` marker: the class name, `>>`, the selector
pattern, then the body. Method definitions are top-level forms, written after
the class declaration:

```smalltalk
Account >> balance
  ^ balance.
```

`Account >> balance` says "install on class `Account` a method whose selector
is `balance`". The body `^ balance` returns the instance variable `balance`.

The selector pattern follows the three message forms from
[Chapter 2](02-objects-and-messages.md):

```smalltalk
"-- a unary method: selector is `balance`, no arguments --"
Account >> balance
  ^ balance.

"-- a keyword method: selector is `deposit:`, one argument named `amount` --"
Account >> deposit: amount
  balance := balance + amount.

"-- a binary method: selector is `+`, one argument named `other` --"
Account >> + other
  ^ balance + other balance.

"-- a multi-keyword method: selector is `from:to:`, two arguments --"
Account >> transfer: amount to: other
  self withdraw: amount.
  other deposit: amount.
```

The argument *names* in the pattern become the method's parameters, visible
throughout the body.

> **In Python** a method is `def deposit(self, amount): …` — `self` is an
> explicit first parameter. **In protoST** `self` is *implicit*: you never
> declare it, it is always the receiver. And the method name is not a plain
> identifier — for `deposit:` the selector literally *is* `deposit:`, colon
> included, and for `transfer:to:` the selector is the two keyword parts woven
> through the argument list.

### Where a method body ends

A file has no browser to tell the compiler where one method stops, so protoST
uses the layout. A method body ends, whether or not the last statement has
a period, at the first of:

- a **blank line**;
- the next method declaration (`Account >> …`, `Account class >> …`);
- an unindented line after the body's first statement: indent method bodies,
  and start top-level statements at column 1.

Blank lines and indentation inside parentheses, brackets and braces do not
count, and neither do they in the middle of an unfinished statement (after a
binary operator, a keyword or `:=`). A `^` does not end the body: statements
indented under it stay in the method as unreachable code.

So write each method without blank lines between its statements, and start
the top-level code that follows at column 1 (a blank line before it reads
best). A statement written directly under a method and indented like the
body becomes part of that method's body and does not run at load time.

A method with no `^` answers `self`. Many methods in this tutorial end with
`^ self` anyway, to make the intent visible:

```smalltalk
Account >> deposit: amount
  balance := balance + amount.
  ^ self.
```

## 5.4 Instance variables, `self`

An instance variable named in the class declaration is private storage that
each instance carries. Inside an instance-side method, the variable's name used
as an expression *reads* it, and used as an assignment target *writes* it:

```smalltalk
Account >> deposit: amount
  balance := balance + amount.    "read balance, then write it"
  ^ self.
```

Instance variables are not visible from outside the object — there is no
`account.balance` access. The only way in is a message. To expose `balance`,
write an accessor method (`Account >> balance ^ balance.`); to allow updates,
write a setter (`Account >> balance: n  balance := n. ^ self.`).

`self` is the receiver of the currently running method. A *self-send*,
`self someMessage`, sends a message to the very object the method is running
on — dispatched normally, starting the method lookup at the receiver:

```smalltalk
Account >> transfer: amount to: other
  self withdraw: amount.       "self-send: re-enter this object via `withdraw:`"
  other deposit: amount.
  ^ self.
```

> **In Python/JS** `self`/`this` is the receiver too — but Python writes it as
> an explicit parameter and JavaScript's `this` is notoriously
> context-dependent. **In protoST** `self` is simple and unambiguous: it is
> always the object the method was sent to, never anything else, and you never
> declare it.

A complete, runnable class:

```smalltalk
"-- account.st --"
Object subclass: #Account
  instanceVariableNames: 'balance'.

Account >> initialize
  balance := 0.
  ^ self.

Account >> deposit: amount
  balance := balance + amount.
  ^ self.

Account >> withdraw: amount
  balance := balance - amount.
  ^ self.

Account >> balance
  ^ balance.

a := Account new.
a deposit: 100.
a deposit: 50.
a withdraw: 30.
a balance displayNl.
```

```bash
$ ./build/protost account.st
120
```

## 5.5 Inheritance and `super`

A class declared as a subclass of another *inherits* its methods. An instance
of the subclass understands every message the superclass defines, plus any the
subclass adds, plus any it overrides.

```smalltalk
"-- inherit.st --"
Object subclass: #Animal
  instanceVariableNames: ''.

Animal >> describe
  ^ 'an animal'.

Animal >> legs
  ^ 4.

Animal subclass: #Dog
  instanceVariableNames: ''.

Dog >> describe
  ^ 'a dog'.

d := Dog new.
{ d describe. d legs } displayNl.
```

```bash
$ ./build/protost inherit.st
#('a dog' 4)
```

`d describe` answers `'a dog'` — `Dog` *overrides* `describe`. `d legs` answers
`4` — `Dog` inherits `legs` unchanged from `Animal`. (The script's last
statement builds a two-element dynamic array, and `displayNl` prints it as a
literal array.)

When an override needs to *extend* rather than replace the inherited behaviour,
`super` is the tool. A `super`-send is sent to the same receiver as `self`, but
the method lookup starts at the **superclass of the class that defines the
running method** — skipping the override:

```smalltalk
"-- super.st --"
Object subclass: #Animal
  instanceVariableNames: ''.

Animal >> describe
  ^ 'an animal'.

Animal subclass: #Dog
  instanceVariableNames: ''.

Dog >> describe
  ^ (super describe) , ' that barks'.

(Dog new) describe displayNl.
```

```bash
$ ./build/protost super.st
an animal that barks
```

`Dog>>describe` calls `super describe`, which runs `Animal`'s version
(`'an animal'`), then appends `' that barks'`. Without `super`, writing
`self describe` here would call `Dog>>describe` again — infinite recursion.

> **In Python** this is `super().describe()`; in **JavaScript**,
> `super.describe()`. **In protoST** it is `super describe` — the same idea,
> "run the inherited version of this method". One subtlety worth knowing:
> protoST resolves the defining class by walking the receiver's actual
> prototype chain *by object identity*, not by re-looking-up the class name.
> This makes `super` correct even when the defining class is not a top-level
> global — for instance a class imported from a module and subclassed locally
> ([Chapter 9](09-standard-library.md)).

## 5.6 Defining operators

Because a binary operator is just a message ([Chapter 2](02-objects-and-messages.md)),
you define `+`, `<`, `=`, `,` and the rest on your own class exactly the way you
define any other method — there is no separate "operator overloading" feature,
because there were never any operators to overload:

```smalltalk
"-- vector.st --"
Object subclass: #Vec2
  instanceVariableNames: 'x y'.

Vec2 >> setX: ax y: ay
  x := ax.
  y := ay.
  ^ self.

Vec2 >> x  ^ x.
Vec2 >> y  ^ y.

Vec2 >> + other
  ^ Vec2 new setX: x + other x y: y + other y.

Vec2 >> printString
  ^ '(' , x printString , ', ' , y printString , ')'.

v := (Vec2 new setX: 1 y: 2) + (Vec2 new setX: 3 y: 4).
v printString displayNl.
```

```bash
$ ./build/protost vector.st
(4, 6)
```

`Vec2 >> + other` defines the binary selector `+` on `Vec2`. Now `v1 + v2` —
an ordinary binary send — adds two vectors. The example also overrides
`printString`: every object answers `printString`, and a class is free to
replace the default (`'a Vec2'`) with something meaningful. The Smalltalk
convention is to override `printOn: aStream` instead
(`aStream nextPutAll: '('; print: x; …`), which `printString`, `printNl`,
`displayNl` and collection printing all use; overriding `printString` works
too.

> **In Python** you would define `__add__` and `__repr__`; in **JavaScript**
> there is no operator overloading at all and you would write a `.add()`
> method. **In protoST** `+` is *already* a method name, so `Vec2 >> + other`
> is not a special mechanism — it is the same `>>` you used for `deposit:`.

## 5.7 Class-side methods

Sometimes you want a method on the *class itself* rather than on its instances
— most often a constructor that builds an instance and sets it up from
arguments in one step. Such a method is defined with the `class` marker
between the class name and `>>`:

```smalltalk
"-- class-side.st --"
Object subclass: #Counter
  instanceVariableNames: 'value'.

Counter >> setValue: n
  value := n.
  ^ self.

Counter >> value
  ^ value.

Counter >> increment
  value := value + 1.
  ^ self.

"-- a class-side constructor: a method on the Counter class object --"
Counter class >> startingAt: n
  | c |
  c := self new.
  c setValue: n.
  ^ c.

c := Counter startingAt: 10.
c increment.
c value displayNl.
```

```bash
$ ./build/protost class-side.st
11
```

`Counter class >> startingAt: n` installs `startingAt:` on `Counter`'s
*metaclass*, `Counter class`, the object that holds the messages the class
object `Counter` answers. Inside it, `self` is the class (so `self new` makes a fresh
instance). Callers write `Counter startingAt: 10` and never see the `new` /
`setValue:` mechanics.

Class-side and instance-side protocols are kept disjoint: a class-side selector
is reachable from the class object but **not** from an instance — sending
`startingAt:` to a `Counter` *instance* is a `MessageNotUnderstood`. The
converse holds too: the class does not answer its instances' messages
(`Counter increment` is a `MessageNotUnderstood`). This is deliberate, as in
Pharo (it is how `new` itself stays a class-only message).

> **In Python** this is a `@classmethod` or `@staticmethod`. **In JavaScript**
> it is a `static` method. **In protoST** it is the `class` marker on the
> method definition. The use is the same — alternative constructors and
> class-level utilities. The kernel uses exactly this pattern
> (`ReadStream class >> on:`, `Random class >> seed:`).

## 5.8 Class variables — per-class shared storage

When several instances need to share a single value — a counter of all
instances ever created, a singleton cache, a class-wide configuration —
declare it via `classVariableNames:`:

<!-- snippet-group: class-variables -->
```smalltalk
Object subclass: #Counter
  instanceVariableNames: 'value'
  classVariableNames:    'tally'.

Counter class >> initTally  tally := 0.
Counter class >> bump       tally := tally + 1.
Counter >> total            ^ tally.
```

Each declared name is installed as `nil` on the class object at
class-decl time and is visible to every instance via the prototype
chain — including instances of subclasses (no re-declaration needed).
Reading and assigning work exactly like an instance variable, from class-side
and instance-side methods alike:

<!-- snippet-group: class-variables -->
```smalltalk
Counter initTally.
Counter bump. Counter bump. Counter bump.
Counter new total printNl.    "→ 3"
```

An instance-side method assigns the same shared variable — the typical use is
counting instances in `initialize`:

<!-- snippet-group: class-variables -->
```smalltalk
Counter >> initialize
  tally isNil ifTrue: [ tally := 0 ].
  tally := tally + 1.

Counter new. Counter new.
Counter new total printNl.    "→ 6"
```

(Three `bump`s, then three `new`s — the third is the one that answers
`total`.)

A **class-instance variable** is the other kind of class-level state: one slot
per class, not shared with subclasses. It is declared on the class side and
used from class-side methods:

```smalltalk
Object subclass: #Shape.
Shape class instanceVariableNames: 'made'.
Shape class >> make   made := (made ifNil: [ 0 ]) + 1. ^ self new.
Shape class >> made   ^ made.

Shape subclass: #Circle.
Shape make. Shape make. Circle make.
Shape made printNl.     "→ 2"
Circle made printNl.    "→ 1"
```

## 5.9 Explicit state: constant, write-once and atomic variables

Since 0.17.0 a class may say *how* each instance variable may change, and the
runtime enforces it on every write. Next to `instanceVariableNames:` (plain
variables, as above) a declaration takes three more clauses, each optional:

- **`constantNames:`** — assigned only in `initialize`, at most once, and set
  (not nil) by the end of construction. Reading one before it is set signals
  `UnsetConstantError`.
- **`writeOnceNames:`** — assigned anywhere, but only once: a later write of
  an equal value is silent, a different value signals `ModificationForbidden`.
- **`atomicNames:`** — never assigned with `:=` (a compile error); changed only
  by `update:with:` or `compareAndSet:from:to:`, a compare-and-swap that is
  safe from any thread ([Chapter 10](10-actors-and-futures.md), §10.10).

```smalltalk
"-- pump-state.st --"
Object subclass: #Pump
  instanceVariableNames: 'log'
  constantNames: 'serial'
  writeOnceNames: 'site'
  atomicNames: 'runs'.

Pump >> initialize
  serial := 'P-7'.
  self compareAndSet: #runs from: nil to: 0.

Pump >> serial
  ^ serial.

Pump >> site
  ^ site.

Pump >> site: aString
  site := aString.

Pump >> start
  ^ self update: #runs with: [ :n | n + 1 ].

p := Pump new.
p serial printNl.
p start; start.
(p instVarNamed: 'runs') printNl.
p site: 'north'.
p site: 'north'.
([ p site: 'south' ] on: ModificationForbidden do: [ :e | 'refused' ]) printNl.
p site printNl.
```

```bash
$ ./build/protost pump-state.st
'P-7'
2
'refused'
'north'
```

`serial := ...` in any method other than `initialize` would not compile, and a
class whose constants `initialize` does not set cannot be built with `new`. A
class with constants also answers a generated class-side constructor over them
(`Account number: 7 owner: 'ana'`). The full rules — inheritance, reflection,
the generated constructor, the error texts — are in
[`LANGUAGE.md`](../LANGUAGE.md) §4.13; [Chapter 14](14-for-the-smalltalk-programmer.md)
lists where they differ from Pharo.

> **In Python** the nearest things are a field of a `@dataclass(frozen=True)`
> (constant) and a counter guarded by a lock (atomic); **in JavaScript**, a
> property defined with `writable: false`. In protoST the rule is declared per
> variable, in the class declaration, and the atomic case takes no lock.

## 5.10 Prototypes under the hood

protoST's object model is, underneath, *prototype-based* — inherited from the
protoCore kernel. A "class" is an ordinary object acting as a prototype; an
"instance" is a *child* of that prototype that delegates any message it does
not define itself up the chain to its parent. "Inheritance" is prototype-chain
delegation; `subclass:` makes a new prototype whose parent is the receiver.

You do not need this to write protoST — everything in this chapter presents as
classic class-based OO and works that way. But it explains the powerful
extensions [Chapter 11](11-advanced-object-model.md) covers: multiple parents
via `uses:`, and composing behaviour into a class at runtime with
`addBehavior:`. Those are not bolted onto a class system — they are the
prototype kernel showing through.

## 5.11 Call-form methods — positional + named arguments

protoST also accepts a *call-form* method shape that mirrors the way
methods are written in protoPython, protoJS, and other protoCore-hosted
runtimes. Instead of a keyword selector, you declare a name followed by a
parenthesised parameter list, with optional defaults on named
parameters:

<!-- snippet-group: call-form -->
```smalltalk
Object subclass: #Counter instanceVariableNames: 'value'.
Counter >> reset                 "still a normal Smalltalk method"
    value := 0.
Counter >> incr(by, factor = 1)  "call-form: 1 positional, 1 named-with-default"
    value := value + (by * factor).
    ^ value.
```

Call sites use the same shape. Named arguments use `name = value`:

<!-- snippet-group: call-form -->
```smalltalk
c := Counter new.
c reset.
c incr(2, factor = 3) printNl.   "6 — explicit factor"
c incr(1) printNl.                "7 — factor defaults to 1"
```

A bare `name(args)` (no explicit receiver) inside a method is a
self-send — handy for the implicit-receiver style. A bare *identifier* is
not: `reset` alone would be read as a variable, so an ordinary unary
self-send still needs `self`:

<!-- snippet-group: call-form -->
```smalltalk
Counter >> resetAndBump
    self reset.      "an ordinary unary self-send"
    incr(5).         "call-form, implicit self"
    ^ value.

c resetAndBump printNl.           "5"
```

**When to use call-form versus keyword.** They coexist on the same class
as *distinct attributes* and you can pick per method:

- Keyword form (`>> at: i put: v`) reads better for code that flows like
  English prose and is the right default for native protoST APIs.
- Call form (`>> render(node, depth = 0)`) reads naturally for APIs with
  optional parameters with defaults, and matches how other protoCore runtimes
  name methods. It also calls a protoCore method exported by a module
  (verified with a C++ module; calling another *runtime's* method is not
  verified yet — see [`INTEROP.md`](../INTEROP.md) §0 and §3.5.)

One practical constraint: a single class cannot host *both* a unary
`>> bar` (a parameterless method whose attribute is `bar`) and a
call-form `>> bar(...)` — they would register under the same attribute
key. Pick one form per name.

Defaults are evaluated lazily at call time in the method's own scope, so
they can read earlier positional parameters and `self`:

<!-- snippet-group: call-form -->
```smalltalk
Counter >> incrBy(n, scaled = n * 2)  ^ value + scaled.

c incrBy(1) printNl.              "7 — 5 + 1 * 2"
```

## 5.12 Summary

- A class is declared by sending `subclass:instanceVariableNames:` to an
  existing class (usually `Object`). The declaration runs at load time and
  binds the class as a global.
- `new` makes an instance with `nil` fields and sends it `initialize`.
- Methods are defined with `ClassName >> selectorPattern`. A blank line ends
  a method body, so write methods without blank lines inside them and put a
  blank line before the top-level code that follows.
- Instance variables are private; expose them with accessor methods. `self` is
  the (implicit) receiver; a self-send re-dispatches on it.
- A subclass inherits, adds, and overrides. `super` runs the inherited version
  of an overridden method.
- Binary operators are ordinary methods — define `+`, `<`, `,` with `>>` like
  any other selector.
- Class-side methods (the `class` marker) live on the class object — the home
  of constructors and class utilities. Class variables are shared by the
  class, its subclasses and all instances; class-instance variables are per
  class.
- `constantNames:`, `writeOnceNames:` and `atomicNames:` declare variables
  that the runtime keeps constant, written once, or changed only by
  compare-and-swap (LANGUAGE.md §4.13).

---

Next: [Chapter 6 — Non-local return](06-non-local-return.md)
