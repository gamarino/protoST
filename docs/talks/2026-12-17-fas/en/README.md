# Inside protoST — FAST, December 17, 2026

A two-hour talk and workshop for the Argentine Smalltalk Foundation
(Fundación Argentina de Smalltalk), with 90 % of the time on protoST:

- **The object.** How protoCore stores an object, with diagrams of the cell,
  the word, identity and value, the shared shape, the value tree and the
  write path.
- **The collections.** What structure sits under each Smalltalk class: the
  RRB list, ropes, dictionaries and what is perennial.
- **The collector.** Concurrent and with no write barrier.
- **The VM and the actors.**
- **The direction of the language.** Explicit state.

protoBaseST takes one slide at the end; it will have its own talk. There are
30 slides plus an appendix for questions, in a technical and neutral
register. The diagrams come from the protoCore 3.6.2 code, not from the
documentation. Comparing the code with the diagrams found three defects,
fixed in 0.17.3; slide 16 describes them.

This is the English version. The Spanish version is the primary one and lives
at the talk root, one level up ([`../README.md`](../README.md)).

| File | What it is |
| --- | --- |
| `deck.html` | The slides (source): one `<section>` per slide, speaker notes in `<aside>`, diagrams in SVG. The Spanish deck is [`../deck.html`](../deck.html) |
| [`../slides/protoST-inside-FAST-2026-12-17-en.pdf`](../slides/protoST-inside-FAST-2026-12-17-en.pdf) | The slides as a PDF (the Spanish version is [`../slides/protoST-por-dentro-FAST-2026-12-17-es.pdf`](../slides/protoST-por-dentro-FAST-2026-12-17-es.pdf)) |
| [`../render_pdf.py`](../render_pdf.py) | Regenerates the PDFs from `../deck.html` and `deck.html` with headless Chrome, Chromium or Edge (`python3 render_pdf.py [es\|en\|all]`, run from the talk root) |
| `workbook.md` | The workbook: the two-hour and 90-minute agendas, preparation, eleven exercises with their discussion, the structures, explicit state, the protoBaseST preview and open lines (Spanish original: [`../guia-de-trabajo.md`](../guia-de-trabajo.md)) |
| `script.md` | What to say in each block and how long it takes (Spanish original: [`../guion.md`](../guion.md)) |
| `hard-questions.md` | Honest answers to the predictable questions (Spanish original: [`../preguntas-dificiles.md`](../preguntas-dificiles.md)) |
| `exercises/` | The programs, their expected output (`expected/`) and `verify.sh` (Spanish originals: [`../ejercicios/`](../ejercicios/)) |
| [`../combinada-2026-12-03/`](../combinada-2026-12-03/) | The previous version, archived (Spanish only): the combined protoST + protoBaseST workshop prepared for December 3 |

`exercises/verify.sh` runs the eleven programs and compares their output with
the expected one, except for lines that start with `~` (times and counts that
depend on the machine). It passes with protoST 0.17.5 (verified on December 4,
2026), the version to install for the workshop, on protoCore 3.6.2 or 3.7.0:
on 2026-12-12, in a clean `ubuntu:24.04` container, the protoCore 3.7.0 and
protoST 0.17.5 `.deb` packages installed together and the eleven exercises
gave the expected output (the diagrams still hold: 3.7.0 only reorganised the
headers). The first ten are the ones from the December 3 workshop. Number 11,
`11-structures.st`, is new: it measures what part II draws.

The protoBaseST talk and its material (the combined version, the exercises,
the volunteer projects and the registry talk) are at
<https://github.com/gamarino/protoBaseST/tree/main/docs/talks>. The previous
protoST talk, from October 15, is in `../../2026-10-15-fas/`.
