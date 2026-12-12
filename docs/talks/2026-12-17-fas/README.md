# protoST por dentro — FAST, 17/12/2026

Charla-taller de dos horas para la Fundación Argentina de Smalltalk, con el
90 % del tiempo en protoST:

- **El objeto.** Cómo guarda protoCore un objeto, con diagramas de la celda,
  la palabra, la identidad y el valor, la forma compartida, el árbol de
  valores y el camino de escritura.
- **Las colecciones.** Qué estructura hay debajo de cada clase de Smalltalk:
  la lista RRB, las cuerdas, los diccionarios y lo perenne.
- **El recolector.** Concurrente y sin write barrier.
- **La VM y los actores.**
- **La dirección del lenguaje.** El estado explícito.

protoBaseST ocupa una slide al final; tendrá su propia charla. Son 30 slides
más un apéndice para las preguntas, en un registro técnico y neutro. Los
diagramas salen del código de protoCore 3.6.2, no de la documentación.
Comparar el código con los diagramas encontró tres defectos, corregidos en
0.17.3; la slide 16 los describe.

English version: [`en/`](en/).

| Archivo | Qué es |
| --- | --- |
| `deck.html` | Las slides (fuente): una `<section>` por slide, notas del orador en `<aside>`, diagramas en SVG |
| `slides/protoST-por-dentro-FAST-2026-12-17-es.pdf` | Las slides en PDF (y `…-en.pdf`, la versión en inglés) |
| `render_pdf.py` | Regenera los PDF desde `deck.html` y `en/deck.html` con Chrome, Chromium o Edge headless (`python3 render_pdf.py [es\|en\|all]`) |
| `guia-de-trabajo.md` | La guía: agenda de dos horas y de 90 minutos, preparación, once ejercicios con su discusión, las estructuras, el estado explícito, el adelanto de protoBaseST y líneas abiertas |
| `guion.md` | Qué decir en cada bloque y cuánto dura |
| `preguntas-dificiles.md` | Respuestas honestas a las preguntas previsibles |
| `ejercicios/` | Los programas, su salida esperada (`esperado/`) y `verificar.sh` |
| `combinada-2026-12-03/` | La versión anterior, archivada: el taller combinado protoST + protoBaseST preparado para el 3/12 |

`ejercicios/verificar.sh` corre los once programas y compara su salida con la
esperada, salvo las líneas que empiezan con `~` (tiempos y conteos que
dependen de la máquina). Pasa con protoST 0.17.5 (verificado el 4/12/2026), la versión
que hay que instalar para el taller, sobre protoCore 3.6.2 o 3.7.0: el
12/12/2026, en un contenedor `ubuntu:24.04` limpio, los `.deb` de
protoCore 3.7.0 y protoST 0.17.5 se instalaron juntos y los once ejercicios
dieron lo esperado (los diagramas siguen valiendo: 3.7.0 solo reorganizó los
headers).
Los diez primeros son los del taller del 3/12. El 11, `11-estructuras.st`, es
nuevo: mide lo que dibuja la parte II.

La charla de protoBaseST y su material (la versión combinada, los ejercicios,
los proyectos voluntarios y la charla del registro) están en
<https://github.com/gamarino/protoBaseST/tree/main/docs/talks>. La charla
anterior de protoST, del 15/10, está en `../2026-10-15-fas/`.
