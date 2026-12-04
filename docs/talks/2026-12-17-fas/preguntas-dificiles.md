# Preguntas difíciles — respuestas honestas (FAST, 17/12/2026)

Cada respuesta dice qué está verificado y dónde. Si la respuesta es "no
sabemos" o "no funciona todavía", se dice así. Las referencias a protoCore
son de la versión 3.6.2; las de protoST, de 0.17.5.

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
lo de CPython (CHANGELOG 0.10.0, no re-medido).

**¿Y `thisContext`? ¿`become:`?**
No hay. Los frames son rangos de slots, no objetos; el yield de los actores
ya serializa frames a objetos (`snapshotFrames`), que es un precedente. El
`become:` de un valor es imposible por el modelo; el de una identidad mutable
podría hacerse cambiando la entrada de la tabla, y nadie lo intentó.

**¿Cuánto escala?**
Primos hasta 120 000 en 12 actores: de 3,7 a 3,8 veces un hilo con 8
workers, en una máquina cargada de 6 núcleos (ejercicio 10, 23/11). Es un
orden de magnitud, no una curva, y no medimos más allá de 8 núcleos.

**¿Es más rápido que Pharo, Cuis o VAST?**
No lo medimos. En un hilo es más lento que CPython y no tiene JIT. La
propuesta no es la velocidad: es que el mismo código use varios núcleos sin
locks.

**¿Las clases valor ya existen?**
No. Son una propuesta para 0.18.0. Lo que salió en 0.17.0 son los
modificadores `constant`, `writeOnce` y `atomic`, con `update:with:` y
`compareAndSet:from:to:`.

## protoBaseST

**¿protoBaseST es un producto?**
No: es un prototipo para discutir. Lee y escribe los mismos bytes en disco
que `proto_db` (formato 4, verificado con sus vectores de conformidad y con
viajes de ida y vuelta) y es de 3,5 a 35 veces más lento que `proto_db` en
cada operación medida (`docs/deviations.md` de protoBaseST). El cluster se
probó en un simulador y con procesos reales matados con `kill -9`, en una
sola máquina: es evidencia, no una prueba.

**¿Es un GemStone?**
No. Está en la tradición que abrió GemStone (objetos perennes, transacciones
optimistas), pero no es un sucesor ni un clon, y no tiene su madurez. El
resto es tema de la próxima charla.
