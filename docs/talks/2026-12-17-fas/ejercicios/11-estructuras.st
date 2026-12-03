"Ejercicio 11 — Las estructuras de protoCore, vistas desde Smalltalk.

 Un Array y una OrderedCollection guardan su contenido en una ProtoList de
 protoCore (un árbol RRB); un String es una cuerda; los strings de hasta seis
 bytes van dentro de la palabra misma. Antes de correrlo, anoten:
   a) ¿cuál es más caro: 100 000 add: o 100 000 addFirst:?
   b) ¿cuánto tarda insertar UN elemento en el medio de 100 000? ¿Y 10 000?
   c) ¿cuánto tarda armar un String de 10 000 caracteres con , en un bucle?
   d) ¿qué imprimen las tres comparaciones con ==?
 Las líneas que empiezan con ~ son mediciones: varían de una máquina a otra."

| n a oc t s |
n := 100000.

"a) Agregar al final y al principio."
t := Time millisecondsToRun: [ oc := OrderedCollection new. 1 to: n do: [:i | oc add: i] ].
('~ 100 000 add: ', t printString, ' ms') displayNl.
t := Time millisecondsToRun: [ oc := OrderedCollection new. 1 to: n do: [:i | oc addFirst: i] ].
('~ 100 000 addFirst: ', t printString, ' ms') displayNl.
('primero y último después de addFirst: ', oc first printString, ' ', oc last printString) displayNl.

"Leer y escribir por índice: escribir copia un camino del árbol."
a := (1 to: n) asArray.
t := Time millisecondsToRun: [ 1 to: n do: [:i | a at: i] ].
('~ 100 000 at: ', t printString, ' ms') displayNl.
t := Time millisecondsToRun: [ 1 to: n do: [:i | a at: i put: 0] ].
('~ 100 000 at:put: ', t printString, ' ms') displayNl.

"b) Insertar en el medio. protoCore inserta en O(log n), y desde 0.17.3
 add:beforeIndex: es esa operación. Hasta 0.17.2 el kernel desplazaba la
 cola elemento por elemento: 75 ms por inserción (issue #39)."
t := Time millisecondsToRun: [ oc add: 0 beforeIndex: 50000 ].
('~ una inserción en el medio: ', t printString, ' ms') displayNl.
t := Time millisecondsToRun: [ 1 to: 10000 do: [:i | oc add: i beforeIndex: 50000] ].
('~ 10 000 inserciones en el medio: ', t printString, ' ms') displayNl.
('tamaño después de insertar: ', oc size printString) displayNl.

"c) Concatenar en un bucle: cada , arma un nodo de cuerda, no copia."
t := Time millisecondsToRun: [ s := ''. 1 to: 10000 do: [:i | s := s , 'x'] ].
('~ 10 000 concatenaciones: ', t printString, ' ms') displayNl.
('largo: ', s size printString) displayNl.

"d) Hasta seis bytes, el string es la palabra: igualdad es identidad."
('''abcdef'' == ''abcdef'': ', ('abcdef' == 'abcdef') printString) displayNl.
('''abcdefg'' == ''abcdefg'': ', ('abcdefg' == 'abcdefg') printString) displayNl.
('#foo == ''foo'': ', (#foo == 'foo') printString) displayNl.
