# protoST por dentro — guion (FAST, 17/12/2026)

Duración: dos horas, en una sola sesión; hay una versión de 90 minutos en la
guía. El 90 % del tiempo es protoST; protoBaseST ocupa los últimos seis
minutos, como adelanto de su propia charla. Las slides son `deck.html` (PDF en
`slides/`); las notas del orador están en el `<aside>` de cada slide. Este
guion dice qué decir en cada bloque, cuánto dura y qué no hay que prometer.

Reglas para todo el guion:

- Una cifra se dice solo si está en una slide con su fuente, en la guía o en
  el CHANGELOG. Las mediciones son de una notebook Ryzen 5 5500U, a veces
  cargada: son órdenes de magnitud.
- Los diagramas de la parte I y la parte II salen del código de protoCore
  3.6.2 (`headers/proto_internal.h`, `core/ProtoObject.cpp`), no de la
  documentación. Donde la documentación dice otra cosa, tiene razón el
  código (slide "Lo que encontramos").
- Lo que está publicado y lo que es propuesta se nombran distinto: los
  modificadores de estado salieron en 0.17.0; las clases valor son una
  propuesta para 0.18.0.

Antes de empezar: `protost --version` debe decir `protoST 0.17.3`; terminal
con fuente grande en `docs/talks/2026-12-17-fas/ejercicios`; `./verificar.sh`
corrido una vez esa mañana.

---

## 0:00 — Apertura (10 min · slides 1 a 6)

- **La apuesta (slide 3).** Si todo valor es inmutable, el estado compartido
  deja de romperse y el paralelismo real se vuelve barato de razonar. Es una
  apuesta, no una conclusión: vengo a que la critiquen.
- **Qué es y qué no (4).** Su código Smalltalk donde Smalltalk hoy no llega.
  No es un Smalltalk mejor, no compite con la imagen ni se vende por
  velocidad. La última fila de la tabla es la honesta: la interoperación no
  funciona desde los binarios instalados.
- **Por qué con ustedes (5).** Ellos saben de contextos, `become:` y entornos
  vivos más que yo. Cada parte termina con preguntas abiertas.
- **Lo nuevo (6).** Cinco semanas desde noviembre: `outer` y la metaclase,
  formas compartidas, `fsum:`, dos arreglos del planificador (S48 y S51) y
  el estado explícito. Todo empujado por un programa real, protoBaseST.

## 0:10 — Parte I: el objeto (20 min · slides 7 a 13)

El hilo: bajar de la palabra de 64 bits a un objeto entero y ver qué cuesta
escribir una variable.

- **La celda (8).** 64 bytes alineados a 64: 16 de encabezado (vtable y la
  palabra con el bit de marca) y 48 de carga útil, seis palabras. La palabra
  de 64 bits: 6 bits de tag, 4 de tipo inmediato, 54 de valor. Decir el
  número correcto: SmallInteger de 54 bits con signo, ±2^53 (VM.md dice 56;
  está mal).
- **Identidad y valor (9).** Recorrer el diagrama de izquierda a derecha:
  el handle con su `mutable_ref`, el shard `ref % 256`, el AVL del shard, el
  estado inmutable, la forma y la clase. La identidad nunca cambia; el valor
  sí. `identityHash` es la dirección del handle porque el GC no mueve.
- **La forma (10).** Todas las instancias de una clase comparten una
  ProtoShape, porque `new` clona una plantilla. Desde protoCore 3.6.2,
  quien agrega los mismos nombres en el mismo orden también la comparte, por
  la tabla de transiciones. La caché por hilo es por (forma, nombre).
- **El árbol de valores (11).** Hasta 4 variables, en la celda; después, 4
  raíces de un árbol de hojas de 6. Capacidad 4·6^d. Preguntar a la sala
  cuántas variables de instancia tienen sus clases.
- **Escribir (12).** Estado nuevo, camino del shard, CAS; si falla,
  reintentar. El diagrama: lo naranja es nuevo, lo gris se comparte o es
  basura.
- **Garantías (13).** Ninguna escritura se rompe, pero `n := n + 1` pierde
  incrementos. El ejercicio 2 lo mide en el laboratorio.

## 0:30 — Parte II: las colecciones (15 min · slides 14 a 22)

El hilo: si sé qué estructura hay debajo, ¿puedo predecir el costo de cada
mensaje?

- **El mapa (15).** Cada colección es un objeto mutable que guarda un valor
  persistente (el patrón holder). String y Symbol no: son el valor mismo.
- **RRB (16) y lo medido (17).** Ancho 6, cola abierta, hasta 5 elementos
  inline. Leer no asigna; `at:put:` copia un camino. La línea naranja
  de la tabla es el antes: con 0.17.2 una inserción tardaba 75 ms; con 0.17.3,
  10 000 tardan 8 ms. Contarlo rápido: vuelve en la slide 22.
- **Dos caminos (18).** `at:put:` copia el camino de la lista y el del
  objeto. Por eso `copy` es O(1) y por eso dos `at:put:` concurrentes pueden
  perder uno.
- **Cuerdas (19).** Hasta 6 bytes, el string es la palabra: `#foo == 'foo'`.
  Más largo, una cuerda AVL con hojas de 36 bytes; `,` crea un nodo.
- **Diccionarios (20).** Un AVL indexado por hash, con baldes de pares; hash
  e `=` corren en Smalltalk antes de entrar al núcleo.
- **Lo perenne (21).** Símbolos, tuplas internadas, formas internadas: para
  siempre, a propósito. `ByteArray`: la única estructura que escribe en el
  lugar.
- **Lo que encontramos (22).** Tres hallazgos de preparar la charla:
  inserción O(n) en el kernel, `Dictionary` que publica dos veces y
  documentación atrasada. Ya están arreglados en 0.17.3 (#39 a #41); el
  mensaje es que seguro hay más y que encontrar el próximo es el mejor
  primer aporte.

## 0:45 — Parte III: el recolector (10 min · slides 23 a 28)

- Mark-sweep que no mueve; la pausa solo toma raíces (24).
- Sin write barrier (25): con las estructuras a la vista se entiende solo. Si
  cada campo se fija al construir la celda, el marcador nunca ve un objeto
  cambiar por debajo, y toda la mutabilidad son 256 raíces.
- Lo medido (26): la pausa es corta, la espera del quórum no.
- Las decisiones (27) y las preguntas (28). Dejar correr la discusión; si se
  alarga, se recorta el laboratorio.

## 0:55 — Laboratorio 1 (15 min · slide 29)

Ejercicios 1, 11 y 2, en ese orden. Antes del 11, pedir la predicción de
cuánto tarda **una** inserción al medio. Con 0.17.3, menos de un
microsegundo; si alguien trajo 0.17.2, que lo corra: 75 ms.

## 1:10 — Parte IV: la VM y los actores (20 min · slides 30 a 42)

Es el material del taller de noviembre, puesto al día. Si el tiempo aprieta,
pasar rápido por excepciones (35) y faltantes (36) y llegar con tiempo a
actores (37), wait (38) y el actor enterrado (39).

- Un archivo es una unidad de compilación; declarar es enviar (31).
- El mismo bucle, inlineado y como bloque (32): el segundo publica una
  versión por vuelta, que es la parte I vista desde el bytecode.
- Sin inline caches (33): la caché es de protoCore, por forma.
- IVAR_GROUP (34): una racha de asignaciones se publica de una vez.
- Actores, wait, el actor enterrado, las tres herramientas y cuánto escala
  (37 a 41). En la 41, decir que es un orden de magnitud, no una curva.

## 1:30 — Laboratorio 2 (10 min · slide 43)

Ejercicios 8 y 10. El 10 con `PROTOST_WORKERS` = 1, 2, 4 y por omisión.

## 1:40 — Dirección: estado explícito (8 min · slides 44 a 48)

- Lo publicado en 0.17.0: `constant`, `writeOnce`, `atomic`, `update:with:`
  y `compareAndSet:from:to:` (45).
- Lo propuesto para 0.18.0: clases valor, que nacen completas (46).
- Un solo patrón (47): instantánea, cálculo sin efectos, publicación
  condicional, reintento. Es el puente con protoBaseST.
- Las preguntas (48): si hay poco tiempo, solo la 1, la de los nombres.

## 1:48 — Lo que no sé y dónde meterse (4 min · slides 49 y 50)

Leer la lista de lo que no sé sin suavizarla. La tabla de líneas abiertas
empieza por las colecciones: es la puerta más fácil.

## 1:52 — Un adelanto: protoBaseST (6 min · slides 51 a 53)

- Es un adelanto, no un resumen. Tres datos (52): los mismos bytes en disco
  que `proto_db`, el commit es el patrón de hoy, y un cluster, índices y
  búsqueda vectorial. Decir la cifra honesta: de 3,5 a 35 veces más lento
  que `proto_db`.
- Cerrar con la pregunta del título (53) y dejarla abierta. Si preguntan
  detalles, anotarlos: son el guion de la próxima charla.

## 1:58 — Preguntas (slide 54)

El apéndice (55 en adelante) es para contestar con el detalle a mano:
interoperación, el costo de las formas, el heap, hilos, UMD, la codificación,
el frame, las capturas, super, el retorno no local, el deadlock, el
rendimiento en un hilo y la parte de estado explícito que no entró.
