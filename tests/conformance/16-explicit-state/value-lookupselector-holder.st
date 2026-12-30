"EXPECT: #(true true true true true false true true)"
"LANGUAGE.md §4.14.7, reflection of the generated protocol: the readers,
 = and hash live on the hidden protocol parent of the value class, so
 lookupSelector: answers the value class that declared them, and
 includesSelector: (the class's own methods) is false while canUnderstand:
 is true, as for any inherited method. The answer is the class object it
 is asked from, also when that object is the class before an addBehavior:
 rebuild (old instances keep it as their class), or a copy of the class:
 each shares the hidden parent of the class it came from. A value subclass
 answers the value superclass for an inherited reader."
Object subclass: #Tag instanceVariableNames: ''.
Tag >> tag ^ 7
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
| old p c |
old := Pt.
p := Pt x: 1 y: 2.
Pt addBehavior: Tag.
c := Pt copy.
Pt valueSubclass: #Pt3 instanceVariableNames: 'z'.
{ (old lookupSelector: #x) == old.
  (p class lookupSelector: #x) == p class.
  (Pt lookupSelector: #x) == Pt.
  (c lookupSelector: #x) == c.
  (Pt3 lookupSelector: #x) == Pt.
  Pt includesSelector: #x.
  Pt canUnderstand: #x.
  (Pt3 lookupSelector: #z) == Pt3 }
