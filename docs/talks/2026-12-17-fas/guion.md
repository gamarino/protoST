# protoST por dentro — guion (FAST, 17/12/2026)

Duración: dos horas, en una sola sesión; hay una versión de 90 minutos en la
guía. Son 30 slides y un apéndice. El 90 % del tiempo es protoST; protoBaseST
ocupa una slide al final. Las slides son `deck.html` (PDF en `slides/`); las
notas del orador están en el `<aside>` de cada slide. Este guion dice qué
decir en cada bloque y cuánto dura.

El registro es técnico y neutro: cada slide afirma algo sobre una estructura,
un algoritmo o una medición, con su fuente. Los límites se dicen como datos
(qué está excluido por el modelo, qué falta, qué no se midió), no como
confesión ni como invitación.

Reglas para todo el guion:

- Una cifra se dice solo si está en una slide con su fuente, en la guía o en
  el CHANGELOG. Las mediciones son de una notebook Ryzen 5 5500U, a veces
  cargada: son órdenes de magnitud.
- Los diagramas de la parte I y la parte II salen del código de protoCore
  3.6.2 (`headers/proto_internal.h`, `core/ProtoObject.cpp`), no de la
  documentación. Donde la documentación dice otra cosa, tiene razón el
  código (slide 16, "Defectos corregidos en 0.17.3").
- Lo que está publicado y lo que es propuesta se nombran distinto: los
  modificadores de estado salieron en 0.17.0; las clases valor son una
  propuesta para 0.18.0.

Antes de empezar: `protost --version` debe decir `protoST 0.17.5`; terminal
con fuente grande en `docs/talks/2026-12-17-fas/ejercicios`; `./verificar.sh`
corrido una vez esa mañana.

---

## 0:00 — Premisa (5 min · slides 1 a 3)

- **Agenda (2).** Cuatro partes técnicas y dos laboratorios.
- **Premisa de diseño (3).** La tabla es el índice de la charla: seis
  decisiones de protoCore y su consecuencia en protoST. Subrayar la primera
  fila: cada escritura asigna, y la parte II mide cuánto. protoST no
  reproduce la imagen ni el entorno vivo; compila archivos a bytecode.

## 0:05 — Parte I: el objeto (20 min · slides 4 a 9)

El hilo: bajar de la palabra de 64 bits a un objeto entero y ver qué cuesta
escribir una variable.

- **La celda (4).** 64 bytes alineados a 64: 16 de encabezado (vtable y la
  palabra con el bit de marca) y 48 de carga útil, seis palabras. La palabra
  de 64 bits: 6 bits de tag, 4 de tipo inmediato, 54 de valor. SmallInteger
  de 54 bits con signo, ±2^53.
- **Identidad y valor (5).** Recorrer el diagrama de izquierda a derecha:
  el handle con su `mutable_ref`, el shard `ref % 256`, el AVL del shard, el
  estado inmutable, la forma y la clase. La identidad nunca cambia; el valor
  sí. `identityHash` es la dirección del handle porque el GC no mueve.
- **La forma (6).** Todas las instancias de una clase comparten una
  ProtoShape, porque `new` clona una plantilla. Desde protoCore 3.6.2,
  quien agrega los mismos nombres en el mismo orden también la comparte, por
  la tabla de transiciones. La caché por hilo es por (forma, nombre).
- **El árbol de valores (7).** Hasta 4 variables, en la celda; después, 4
  raíces de un árbol de hojas de 6. Capacidad 4·6^d.
- **Escribir (8).** Estado nuevo, camino del shard, CAS; si falla,
  reintentar. En el diagrama, lo naranja es nuevo y lo gris se comparte o es
  basura.
- **Garantías (9).** Ninguna escritura se rompe, pero `n := n + 1` pierde
  incrementos. El ejercicio 2 lo mide en el laboratorio.

Para la discusión, si hay tiempo: ¿qué idioms de Smalltalk dependen de una
identidad mutable que este modelo rompe?

## 0:25 — Parte II: las colecciones (15 min · slides 10 a 16)

El hilo: si se sabe qué estructura hay debajo, se puede predecir el costo de
cada mensaje.

- **El mapeo (10).** Cada colección es un objeto mutable que guarda un valor
  persistente (el patrón holder). String y Symbol no: son el valor mismo.
- **RRB (11) y lo medido (12).** Ancho 6, cola abierta, hasta 5 elementos
  inline. Leer no asigna; `at:put:` copia un camino. La última línea de la
  tabla es 0.17.2: una inserción tardaba 75 ms; con 0.17.3, 10 000 tardan
  8 ms. El porqué está en la slide 16. Que `at:put:` copia dos caminos (el de
  la lista y el del objeto) está en el apéndice.
- **Cuerdas (13).** Hasta 6 bytes, el string es la palabra: `#foo == 'foo'`.
  Más largo, una cuerda AVL con hojas de 36 bytes; `,` es una unión AVL:
  crea pocos nodos, no copia.
- **Diccionarios (14).** Un AVL indexado por hash, con baldes de pares; hash
  e `=` corren en Smalltalk antes de entrar al núcleo.
- **Lo perenne (15).** Símbolos, tuplas internadas, formas internadas: para
  siempre, a propósito. `ByteArray`: la única estructura que escribe en el
  lugar.
- **Defectos corregidos (16).** Tres defectos que aparecieron al comparar el
  código con estos diagramas: inserción O(n) y publicada por pasos,
  `Dictionary` que publicaba dos veces, y documentación atrasada. Corregidos
  en 0.17.3 (#39 a #41), cada uno con un test que falla en 0.17.2.

Para la discusión: sabiendo lo que hay debajo, ¿qué colección harían
distinta?

## 0:40 — Parte III: el recolector (10 min · slides 17 a 19)

- Mark-sweep que no mueve; la pausa solo toma raíces (17).
- Sin write barrier (18): si cada campo se fija al construir la celda, el
  marcador nunca ve un objeto cambiar por debajo, y toda la mutabilidad son
  256 raíces. La pausa las copia: ese es el snapshot-at-the-beginning.
- Lo medido (19): la pausa es corta (≤ 0,23 ms); la espera del quórum y el
  barrido son el costo. La pausa de 2,7 ms del ejercicio 4 no tiene
  explicación todavía; no hay distribución de pausas publicada.

Para la discusión: ¿cómo se hace una generación vieja sin barrera de
escritura?

## 0:50 — Laboratorio 1 (15 min)

Ejercicios 1, 11 y 2, en ese orden. Antes del 11, pedir la predicción de
cuánto tarda **una** inserción al medio. Desde 0.17.3, alrededor de un
microsegundo (10 000 en 8 a 11 ms en la Ryzen 5 5500U, corridas del 3/12 y
el 4/12; la slide cita la de 8 ms); con 0.17.2, 75 ms.

## 1:05 — Parte IV: la VM y los actores (25 min · slides 20 a 26)

Si el tiempo aprieta, pasar rápido por excepciones (23) y llegar con tiempo a
actores (24) y `wait` (25).

- Un archivo es una unidad de compilación; declarar es enviar (20). El bucle
  inlineado contra el bloque, en bytecode, está en el apéndice.
- Sin inline caches (21): la caché es de protoCore, por forma.
- IVAR_GROUP (22): una racha de asignaciones se publica de una vez; otro hilo
  ve las tres o ninguna.
- Excepciones (23): buscar el handler sin desenrollar, desenrollar con C++.
- Actores (24) y los tres caminos de `wait` (25). El caso S48, el actor
  enterrado, y las herramientas de concurrencia están en el apéndice.
- Escalado (26): primos hasta 120 000, de 1,0× a 3,8× con 8 workers, en una
  máquina cargada. Es un orden de magnitud, no una curva. El benchmark
  `parallel_speedup` del README (otra carga, 12 actores) da 2,07× con el pool
  por omisión (12/12/2026): la cifra depende del programa.

Para la discusión: ¿qué mínimo de `thisContext` necesita un depurador?
¿Dónde iría un inline cache si cada escritura publica una instantánea nueva?

## 1:30 — Laboratorio 2 (10 min)

Ejercicios 8 y 10. El 10 con `PROTOST_WORKERS` = 1, 2, 4 y por omisión.

## 1:40 — Parte V: estado explícito y límites (10 min · slides 27 y 28)

- **Estado explícito (27).** Las tres primeras filas están publicadas en
  0.17.0: `constant`, `writeOnce`, `atomic`, con `update:with:` y
  `compareAndSet:from:to:`. Las clases valor son una propuesta para 0.18.0,
  sin implementar. El mismo patrón en cada nivel: instantánea, cálculo sin
  efectos, publicación condicional, reintento.
- **Restricciones y faltantes (28).** Separar las tres clases de filas:
  excluido por el modelo, decidido por diseño, pendiente. Las preguntas
  abiertas (más de ocho núcleos, comparación con Cuis o VAST, programas
  grandes) están en las notas de la slide.

## 1:50 — protoBaseST y preguntas (10 min · slides 29 y 30)

- **protoBaseST (29).** Un programa grande sobre protoST: los mismos bytes en
  disco que `proto_db` hasta 2.0.0rc4 (rc5 marca sus raíces con la versión 7
  y protoBaseST las rechaza), el commit sigue el patrón del CAS, cluster,
  índices y búsqueda vectorial. Las cifras: de 3,5 a 35 veces más lento que
  `proto_db` en índices y consultas; en vectores, de 2 a 12 veces contra su
  modo Python puro y cientos de veces contra su modo numpy. Tiene su propia
  charla.
- **Preguntas (30).** El apéndice (31 en adelante) es para contestar con el
  detalle a mano: novedades desde noviembre, `Array at:put:`, el bucle en
  bytecode, S48, las herramientas de concurrencia, los modificadores y las
  clases valor, interoperación, el costo de las formas, el heap, hilos, UMD,
  la codificación, el frame, las capturas, super, el retorno no local, el
  deadlock y el rendimiento en un hilo.
