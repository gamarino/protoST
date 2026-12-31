"EXPECT: #(true 0 true 'a' true true true 1 true true true #(true true) 'Symbol basicNew: there is no empty Symbol; send asSymbol to a String' 'MySym basicNew: there is no empty Symbol; send asSymbol to a String' true false)"
"0.20.1, S60 (maintainer's decision of 2026-12-31): String basicNew answers
 the empty String, as String new does, so it is = to '' and to every other
 empty String, and asSymbol and , work on it. A program's subclass of String
 answers '' too: a String's content lives in a protoCore string cell, whose
 class is always String, so the instance is a String, not a Tag (LANGUAGE.md
 §12.4). protoST has no empty Symbol ('' asSymbol answers '', and #'' is no
 literal), so Symbol basicNew, and basicNew on a program's subclass of
 Symbol, signal an Error naming asSymbol. String newChild still answers an
 object without content, which is = only to itself (S55): a class
 declaration sends newChild to the superclass, so it cannot change."
String subclass: #Tag.
Tag >> shout  ^ #loud
Symbol subclass: #MySym.
| set blank |
set := Set new.
set add: String basicNew; add: String basicNew; add: ''.
blank := String newChild.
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
  [Symbol basicNew. #made] on: Error do: [:e | e messageText].
  [MySym basicNew. #made] on: Error do: [:e | e messageText].
  blank = blank.
  blank = '' }
