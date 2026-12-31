# protoST conformance suite

> Track 6, slice 2 of the roadmap.

This is the **defensible** conformance suite for protoST. Every test here is
derived from the language reference (`docs/LANGUAGE.md`) — *not* from the
implementation. Each test answers one question: **"the language reference says
X — does protoST do X?"**

A test is a small, self-contained `.st` program. The runner executes it through
the `protost` binary as a black box (`protost <file>` in its own process),
captures the printed value and the exit code, and compares against a directive
embedded as the file's first line.

## Layout

Tests are organised by language-reference section:

```
02-lexical/           §2  lexical structure
03-grammar/           §3  grammar, precedence, cascades
04-object-model/      §4  prototypes, classes, instances, self/super
05-messages/          §5  dispatch
06-blocks/            §6  blocks and closures
07-non-local-return/  §7  non-local return
08-exceptions/        §8  the exception protocol
09-collections/       §9  the collection hierarchy
10-actors/            §10 actors and futures
11-modules/           §11 modules (each .st here; modules/ holds importable libs)
12-builtins/          §12 built-in classes and selectors
13-stdlib/            the standard-library modules (lib/*.st)
14-io/                §12.11 input and output
15-binary/            §12.12 bytes, binary files and encodings
16-explicit-state/    §4.13 instance-variable modifiers (0.17.0): constants,
                      write-once and atomic variables, the generated
                      constructor, UnsetConstantError, instVarIsSet:;
                      §4.14 value classes (0.20.0, the value-* programs)
17-scoped-values/     §8.8 ScopedValue: the extent of a binding, every exit
                      path, handler blocks, actors and Future callbacks
18-value-collections/ explicit state II (0.20.0), §9.11 and §2.9: the value
                      collections ValueSequence, ValueMap and ValueSet (vseq-,
                      vmap-, vset-, vcoll-), the #{ ... } value literal
                      (value-literal-*), and the counters the "no mutable"
                      acceptance uses (handle-counter,
                      values-no-mutable-entries)
```

`16-explicit-state/` follows the numbering of the explicit-state spec's
conformance list (`docs/superpowers/specs/2026-11-23-explicit-state-design.md`
§14.2, 0.17.0 rows, and the value-class rows of 0.20.0): each program cites, in its header comment, the spec
section it checks and, for a program of that list, its number; the others
pin review findings and rulings. Files whose name starts with `_` are helper modules that
the programs import, not tests. The `t1-` ... `t5-` programs are the
concurrency cases of spec §14.3; together with the other programs that start
actors or Futures they are in the `tsan` label, so CI also runs them under
ThreadSanitizer.

The rest of explicit state II (0.20.0, addendum Part C) sits in the section
each program checks: `06-blocks/sealed-capture-*` (closure environments of
read-only captures, §6.3), and in `09-collections/` the `literal-array-*`
and `nested-literal-read-only` programs (read-only literals, §2.9), the
`association-*` programs added in 0.20.0 (`Association`s as values, §9.9),
`interval-no-mutable`, `interval-copy-is-value` and
`interval-instvar-write-refused` (§9.5), and the `replace-from-to-with-*` /
`copy-replace-from-to-with*` programs (§9.4.1).

## The directive format

The directive **must be the first line** of the `.st` file, written as a
protoST comment (double-quoted). The runner reads it and strips the quotes.
In an executable script whose first line is a `#!` interpreter line, the
directive is the second line. The program runs with an empty standard input.

| Directive | Meaning |
|-----------|---------|
| `"EXPECT: <text>"` | The program must succeed (exit 0) and the last non-empty line of stdout — the printed value of its final top-level expression — must equal `<text>` exactly. |
| `"EXPECT-ERROR"` | The program must fail (non-zero exit): it raises an uncaught error. |
| `"EXPECT-ERROR: <text>"` | As above, and the error output must contain `<text>`. |
| `"XFAIL: <inner-directive>"` | A test **expected to fail today**. The text after `XFAIL:` is itself an `EXPECT:`/`EXPECT-ERROR` directive describing the **spec-correct** behaviour. The runner inverts the verdict: the test "passes" when the program does **not** match the spec-correct expectation, and **fails loudly** if it unexpectedly matches (a signal the deviation was fixed — remove the `XFAIL:` marker). |

**Environment.** The line right after the directive may be
`"ENV: NAME=VALUE [NAME=VALUE ...]"`: the runner sets those variables for
that program only. It is for a test that needs the runtime configured, such as
a low heap limit that makes collections run while the program holds values
the collector must not free
(`08-exceptions/ensure-keeps-result-alive-across-cleanup.st` sets
`PROTOCORE_HEAP_LIMIT_CELLS=100000`). Entries are separated by whitespace
and taken literally (no globbing, no expansion); a value cannot hold
whitespace or a double quote. A malformed entry, or a line without its closing
quote, fails the test. `14-io/runner-env-line-taken-literally.st` checks the
runner itself.

**Visible skips.** A test that cannot verify its subject on the current
platform (for example, a handshake that needs Linux's `/proc/locks`) ends
with a value whose text starts with `SKIP: ` and gives the reason. When the
program succeeds and its last line is such a value, the runner prints it and
exits 77, which CTest reports as *Skipped*: a skip is never a silent pass.

protoST prints the value of a script's last top-level statement: integers as
digits, `nil`/`true`/`false` literally, strings as their text, and any other
object as its `printString` (e.g. `a Counter`, `an Array`).

Example — a conforming test:

```smalltalk
"EXPECT: 7"
3 + 4.
```

Example — an XFAIL pinning a known deviation (§14 of `docs/LANGUAGE.md`):

```smalltalk
"XFAIL: EXPECT: true"
"§6.4 + D9: isNil is not bound. Spec-correct: nil isNil yields true."
nil isNil.
```

## XFAIL discipline

`docs/LANGUAGE.md` §14 lists the implementation's known deviations from the
spec. For each, a conformance test asserts the **spec-correct** behaviour and is
marked `XFAIL:`. These tests pin the known gaps: if an `XFAIL` test ever starts
matching the spec, the runner reports `XPASS` and fails — the marker should then
be removed.

Tests marked `XFAIL: ... NEW ...` pin discrepancies the suite discovered that
are **not** in §14 — undocumented bugs or spec imprecisions. They are listed in
the slice's delivery report.

## Running

The suite is integrated with CTest. From the project root:

```bash
ctest --test-dir build -R conformance/ --output-on-failure
```

Each `.st` file is registered as one CTest case named `conformance/<rel-path>`,
so a single failure pins a single non-conforming program. To run one file
directly:

```bash
tests/conformance/run_conformance.sh build/protost tests/conformance/03-grammar/binary-message.st
```

## Adding a test

1. Pick the section directory matching the behaviour.
2. Write a small `.st` program whose final top-level expression yields the
   value being checked.
3. Put the directive on the first line.
4. Re-run CMake configure (so the new file is discovered) and `ctest`.
