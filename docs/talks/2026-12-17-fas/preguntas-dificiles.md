# Preguntas difíciles — respuestas honestas (FAST, 17/12/2026)

Cada respuesta dice qué está verificado y dónde. Si la respuesta es "no
sabemos" o "no funciona todavía", se dice así. Las referencias a protoCore
son de la versión 3.6.2; las de protoST, de 0.17.5. En protoCore 3.7.0 las estructuras internas se movieron: `headers/proto_internal.h` ya no existe y su contenido está en `core/*/…Internal.h` (`core/base/BaseInternal.h` para la celda y la palabra, `core/object/ObjectInternal.h`, `core/list/ListInternal.h`, `core/string/StringInternal.h`, `core/keyed/KeyedInternal.h`); `core/ProtoObject.cpp` pasó a `core/object/` (el camino de escritura está en `core/object/ObjectAttributes.cpp`).

## Las estructuras

**¿16 bytes de encabezado en cada celda de 64? Es un 25 % perdido.**
Sí. La vtable (8 bytes) y la palabra con el bit de marca y el enlace a la
celda siguiente (8 bytes) están en cada celda
(`headers/proto_internal.h`, `class Cell`). Lo que compra: un despacho
virtual por tipo de celda sin tablas aparte y un barrido que recorre cadenas
de celdas sin un mapa de bits externo. No medimos un diseño alternativo con
encabezado más chico, y no vamos a decir que este sea óptimo.

**¿Por qué un Float es una celda entera? ¿No hay NaN-boxing?**
No hay. Un `Float` ocupa una celda de 64 bytes, de la que usa 8, y cada
resultado `Float` asigna una (`ProtoContext::fromDouble`). La palabra usa sus
bits bajos para el tag y no le queda lugar a un double sin recortarlo. Para
programas numéricos es un costo real; las sumas `fsum:` existen porque
protoBaseST las necesita, no porque protoST sea rápido en punto flotante.

**¿Cuántos bits tiene un SmallInteger?**
54 con signo: de −2^53 a 2^53 − 1 (`PROTO_SMALL_INT_MAX` en
`headers/protoCore.h`). `docs/VM.md` dice "56 bits": está mal, y es uno de
los hallazgos de preparar esta charla.

**Si cada escritura publica una versión nueva, ¿cuánta basura genera un
bucle que asigna una variable de instancia?**
Por cada escritura: una celda de estado, más el camino del árbol de valores
si el objeto tiene más de 4 atributos, más el camino del AVL del shard
(O(log n) celdas, con n la cantidad de mutables vivos en ese shard). Las
versiones superadas son basura. IVAR_GROUP agrupa de 2 a 16 asignaciones
seguidas en una sola publicación. No tenemos una medición publicada de bytes
asignados por escritura en un programa real.

**¿Por qué `OrderedCollection add:beforeIndex:` es O(n) si la lista es un
árbol?**
En 0.17.2, porque está escrito en Smalltalk (`lib/kernel/collection.st`) y desplaza la
cola con `removeLast` y `addLast:`. protoCore tiene `insertAt` en O(log n)
(23 celdas, 584 ns a 100 000 elementos, `docs/LIST_RRB_DESIGN.md`). Lo
encontramos el 3/12 preparando esta charla y está arreglado en 0.17.3
(issue #39): ahora es una primitiva sobre `insertAt`. El ejercicio 11 lo mide:
75 ms por inserción con 0.17.2; 10 000 inserciones en 8 ms con 0.17.3. Peor
que el tiempo: cada paso publica una versión, así que otro hilo podía ver la
colección a medio armar durante la inserción.

**¿Un `Dictionary` es seguro entre hilos?**
No como unidad. Cada `at:put:` publica una versión entera del mapa, así que
nadie ve un mapa roto. Pero dos `at:put:` concurrentes pueden perder uno (es
el `n := n + 1` de la parte I). En 0.17.2, además, el mapa y el contador de
tamaño se publicaban con dos escrituras separadas (`setHashedData` en
`collection_prims.cpp`): otro hilo podía ver el mapa nuevo con el tamaño
viejo. Está arreglado en 0.17.3 (issue #40) con un solo `setAttributes`. Para compartir un diccionario:
que lo tenga un actor, o un `Atom`, o una variable `atomic`.

**¿Por qué `#foo == 'foo'` es true? En Pharo es false.**
Porque un string de hasta 6 bytes UTF-8 es la palabra misma: no queda lugar
para distinguir un símbolo de un string igual. Es la desviación D35, un
accidente de la codificación, no una decisión de lenguaje. `#foo class` es
`String`. Los símbolos de más de 6 bytes sí son objetos aparte, en una tabla
perenne.

**¿Los símbolos nunca se liberan? ¿Y las tuplas?**
Nunca. Los símbolos viven en una tabla de proceso sin locks, con celdas fuera
del GC. Las tuplas internadas son perennes y su tabla es raíz del GC, así que
sus elementos también viven para siempre. Por eso son para constantes y
claves. Es una decisión con un costo de memoria que no medimos en programas
largos.

**¿Hay algo mutable en protoCore?**
Sí, a propósito y acotado: el `ProtoByteBuffer` (`ByteArray`) escribe en el
lugar, la cola MPSC de los buzones de actores y los objetos lazy. Las dos
últimas tienen un argumento de corrección escrito frente al GC sin write
barrier (`docs/GarbageCollector.md`). Compartir un `ByteArray` entre actores
sin coordinarlos es una carrera de datos como en cualquier lenguaje.

## El modelo y el GC

**¿Sin write barrier, cómo no se pierde un objeto durante el marcado
concurrente?**
Porque ningún campo de una celda cambia después de construirla, y toda la
mutabilidad del proceso son las 256 raíces de la tabla de mutables. La pausa
copia esas raíces (es el snapshot-at-the-beginning) y lo que se asigna
después es joven y no se recolecta en ese ciclo. Las excepciones
sancionadas (cola MPSC y objetos lazy) están argumentadas una por una.

**¿Cuánto dura una pausa?**
Hasta 0,23 ms por ciclo en 41 corridas de otros runtimes sobre protoCore;
en protoST, ejercicio 4, de 0,02 a 0,13 ms y una de 2,7 ms que no sabemos
explicar. Pero la pausa no es el costo: la espera del quórum antes de la
pausa llegó a 21–270 ms. No publicamos percentiles (p99, p999).

**¿Por qué no hay generaciones?**
Hay una generación joven implícita por contexto, pero no hay generación
vieja: cada ciclo vuelve a marcar todo lo vivo. Una generación vieja
normalmente necesita una barrera de escritura; hacerla sin barrera es una de
las líneas abiertas.

## La VM, los actores y el lenguaje

**¿Hay JIT? ¿Inline caches?**
No hay JIT ni inline caches en el sitio de envío. La caché es la de
protoCore, por hilo y por (forma, nombre). Un envío cuesta unas tres veces
lo de CPython (CHANGELOG 0.10.0). En programas completos, la medición del
12/12/2026 da un geomean 2,56× más lento que CPython 3.14, y 1,8–3,9× sin
el arranque (README, Performance).

**¿Y `thisContext`? ¿`become:`?**
No hay. Los frames son rangos de slots, no objetos; el yield de los actores
ya serializa frames a objetos (`snapshotFrames`), que es un precedente. El
`become:` de un valor es imposible por el modelo; el de una identidad mutable
podría hacerse cambiando la entrada de la tabla, y nadie lo intentó.

**¿Cuánto escala?**
Primos hasta 120 000 en 12 actores: de 3,7 a 3,8 veces un hilo con 8
workers, en una máquina cargada de 6 núcleos (ejercicio 10, 23/11). Es un
orden de magnitud, no una curva, y no medimos más allá de 8 núcleos. El
benchmark `parallel_speedup` del README (otra carga, 12 actores) da 2,07×
con el pool por omisión (12/12/2026): la cifra depende del programa.

**¿Es más rápido que Pharo, Cuis o VAST?**
No lo medimos. En un hilo es más lento que CPython y no tiene JIT. La
propuesta no es la velocidad: es que el mismo código use varios núcleos sin
locks.

**¿Las clases valor ya existen?**
No. Son una propuesta para 0.18.0. Lo que salió en 0.17.0 son los
modificadores `constant`, `writeOnce` y `atomic`, con `update:with:` y
`compareAndSet:from:to:`.

## protoBaseST

Respuestas cortas para la ronda de preguntas. Los archivos citados son del
repositorio de protoBaseST (`main` en `af49692`, release 0.4.1) salvo que se
diga otro. Cifras de una máquina, indicativas; ninguna re-medida sobre
protoST 0.17.

**¿protoBaseST es un producto?**
No: es un prototipo para discutir, lento, incompleto y sin revisión externa.
Es un checkout con `STPATH=src` sobre protoST 0.17.0 o posterior; un
subconjunto de sus tests pasó el 12/12 sobre protoST 0.17.5 y protoCore
3.7.0. (`README.md` Status y Requirements; `docs/not-done.md` "The slide")

**¿Es un GemStone, o su sucesor?**
No. Está en la tradición que abrió GemStone (objetos perennes alcanzables
desde raíces, transacciones optimistas), pero no es un sucesor ni un clon.
GemStone es más fino en conflictos, más rico en índices y migración de
clases, y opera a otra escala. (`docs/tutorial/gemstone.md:5-7, 29, 46-59`)

**¿Conflictos por objeto, como GemStone?**
No: por raíz con nombre y por celda mutable. Dos transacciones que leen la
misma raíz y la reescriben chocan aunque cambien claves distintas. Lo que lo
alivia: merges de escrituras ciegas, `PBCountedSet`, una celda por entidad,
reintento. (`gemstone.md:46-47`; `docs/tutorial/05-transactions-and-conflicts.md:56`)

**¿Clases Rc, locks de objeto?**
No hay locks de objeto ni modo pesimista. El único lock es el `flock` de
`space.lock`, tomado solo mientras se publica una versión.
(`gemstone.md:47-48`; `README.md:81-83`)

**¿Qué aislamiento da?**
Snapshot isolation, con el conjunto de lectura (raíces y celdas) verificado al
commit. No se afirma serializabilidad para 0.4.1. El modelo de precondiciones
de `proto_db` 2.0.0rc5 sí la da; en protoBaseST es una propuesta sin código.
(`README.md:11`; `docs/proposals/2026-11-24-precondition-concurrency-model.md` §1-2)

**¿Qué pasa en un conflicto?**
`commit` señala `PBConflictError` y la transacción termina; `run:` la corre
de nuevo con una transacción nueva (10 reintentos y backoff por omisión, como
`proto_db`). (`README.md:245-246`; `gemstone.md:42-44`)

**¿Y frente a Soil?**
Los dos son bibliotecas en el proceso, con snapshot isolation, un lock global
de commit y archivos append-only. Soil detecta write-write por objeto y tiene
journal/WAL; protoBaseST detecta por raíz, no tiene journal y siempre hace
`fsync`; su formato lo comparte con Python. (`docs/tutorial/soil.md:36-57`)

**¿Qué tan lento es, y por qué?**
De 3,5 a 35 veces más lento que `proto_db` en índices y consultas (0.3.0,
protoST 0.12.0); en vectores (protoST 0.16.0), de 1,8 a 12 veces contra su
modo Python puro y de 443 a 1206 veces contra su modo numpy en búsqueda
exacta. Es CPU, no E/S: un commit chico costaba 53 M de instrucciones contra
3,6 M de `proto_db` (protoST 0.10.0). Intérprete, construcción de nodos,
codificación. **No medido sobre protoST 0.17.**
(`docs/deviations.md:1080-1084, 1323-1325, 2796-2803`)

**¿Cuántos commits por segundo?**
Unos 22 a 33 commits chicos por segundo en una máquina cargada; 42 por
segundo sin índices sobre 600 registros, 6,3 con tres. Un cluster de tres
miembros hace la mitad que un proceso solo, un tercio sobre una clave
caliente. (`gemstone.md:59`; `deviations.md:1326-1328`; `README.md:37-39`)

**¿Es seguro el cluster?**
Lease de mayoría con términos numerados (la fase 1 de Paxos) y punto de
commit aceptado por una mayoría; el fencing es el término, más un CAS en el
almacenamiento; margen de deriva de 2/3 del lease; los timers solo deciden la
vivacidad. Probado con un simulador con semillas y defectos plantados, una
auditoría de timers (81 partes, 0 violaciones) y procesos reales matados con
`kill -9`. **Evidencia, no prueba**: una máquina, hasta cinco miembros, nunca
horas; el test de pausa (`kill -STOP`) **no está hecho**.
(`docs/tutorial/13-cluster-concepts.md:47-64, 161-189, 413`; `not-done.md:107-124, 145`)

**¿Corre en varias máquinas?**
No: un solo directorio compartido; la Fase D (almacenamiento por niveles)
**no está hecha** y nunca se probó sobre un sistema de archivos de red.
(`not-done.md:13-17, 123, 138`)

**¿Seguridad de red?**
Sin TLS; un HMAC opcional autentica, no cifra. Solo redes de confianza.
(`not-done.md:15, 141, 158`)

**¿Interopera con Python?**
Sí, con `proto_db` hasta 2.0.0rc4: el mismo directorio, dumps idénticos, 27
escenarios de commits concurrentes entre los dos lenguajes. Con rc5 no:
`proto_db` 2.0.0rc5 publica raíces de versión 7 y protoBaseST rechaza abrir
ese espacio (verificado el 12/12). No hay clusters mixtos.
(`README.md:21-25`; `not-done.md:52-59, 140`; propuesta §6)

**¿Cómo persiste?**
Formato 4 de `proto_db`: segmentos append-only y un `space.root` que se
reemplaza con un rename atómico; siempre `fsync`, sin journal (un crash deja
bytes que nadie lee). Cada versión queda legible para siempre.
(`soil.md:48-50`; `README.md:79`; `not-done.md:101`)

**¿Recolección de basura, compactación, backups?**
**No hechos**: todas las versiones se guardan para siempre, por diseño; no hay
compactación ni herramienta de backup. (`gemstone.md:55`; `soil.md:57`)

**¿Migración de clases?**
**No hecha**: no hay versiones de clase ni migración; los registros se
reconocen por el nombre de tipo registrado. (`gemstone.md:50`; `README.md:75`)

**¿Sorpresas para quien viene de Pharo?**
`add:`, `remove:` y `removeAt:` responden una colección nueva y no cambian el
receptor; `PBList` empieza en 0. Es el precio de compartir nombres y formato
con `proto_db`. (`README.md:85-116`)

**¿Qué falta?**
La búsqueda hnsw (rechazada), los formatos 5 a 7 de `proto_db`, las zonas
horarias IANA, escribir `RepeatedKeysDictionary`, tokens de página portables,
GroupBy y Join, Windows, y revisión externa. (`not-done.md:10-43, 125-126`)

**¿Le sirvió a protoST?**
Sí: encontró S48 (el actor enterrado, apéndice) y la carrera al cerrar un
stream desde dos hilos (protoST#24, protoIO#4). (`not-done.md:160, 165-201`)
