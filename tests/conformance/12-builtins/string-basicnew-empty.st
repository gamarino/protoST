"EXPECT: #(true 0 true 'a' true true true 1 true true true #(true true) #(true true true true) #(true true true true) #(true true true true) #(false true) #(true true) 'K' 1 'SE' true false)"
"0.20.1, S60 (maintainer's decision of 2026-12-31: basicNew answers ''):
 String basicNew answers the empty String, as String new does, so it is = to
 '' and to every other empty String, and asSymbol and , work on it. Every
 route answers it: basicNew, perform: #basicNew, and a class-side super
 basicNew in an extension method of String's metaclass, sent to String, to
 Symbol or to a program's subclass of either, or of the subclass's own
 metaclass. A program's subclass of String or Symbol, and a class given
 one as a mixin, answers '' too, a
 String, not a Tag: a String's content lives in a protoCore string cell,
 whose class is always String (LANGUAGE.md §12.4). protoST has no empty
 Symbol ('' asSymbol answers '', and #'' is no literal), so Symbol basicNew
 answers '' as Symbol new does. STATUS D81 pins what keeps making an object
 that inherits from String without being a string cell: String newChild (a
 class declaration sends it to the superclass; such an object is = only to
 itself, S55), and the two allocators that write their own state on the
 instance, a generated constant constructor and an Exception class's
 signal:."
String class >> rawNew
  ^ super basicNew
String subclass: #Tag.
Tag >> shout  ^ #loud
Tag class >> ownRaw
  ^ super basicNew
Symbol subclass: #MySym.
String subclass: #K constantNames: 'a'.
String subclass: #SE uses: {Error}.
Object subclass: #Mx instanceVariableNames: 'a' uses: {String}.
Object subclass: #Gx instanceVariableNames: 'a'.
Gx addBehavior: String.
| set blank empty k |
set := Set new.
set add: String basicNew; add: String basicNew; add: ''.
blank := String newChild.
empty := [:o | o isString and: [o = '' and: [o class == String]]].
k := K a: 1.
{ String basicNew = ''.
  String basicNew size.
  String basicNew isEmpty.
  String basicNew , 'a'.
  (String basicNew , 'a') = 'a'.
  String basicNew asSymbol = '' asSymbol.
  '' = String basicNew.
  set size.
  String basicNew hash = '' hash.
  Tag basicNew = ''.
  Tag basicNew class == String.
  { Tag basicNew isString. Tag new = Tag basicNew }.
  { String rawNew. Symbol rawNew. Tag rawNew. MySym rawNew } collect: empty.
  { Symbol basicNew. MySym basicNew. Symbol new. Tag ownRaw } collect: empty.
  { String perform: #basicNew. Symbol perform: #basicNew. Tag perform: #basicNew. MySym perform: #basicNew } collect: empty.
  { k = ''. k = k }.
  { Mx basicNew. Gx basicNew } collect: empty.
  k class name.
  (k instVarNamed: 'a').
  ([SE signal: 'x'] on: Error do: [:e | e class name]).
  blank = blank.
  blank = '' }
