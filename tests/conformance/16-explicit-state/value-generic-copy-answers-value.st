"EXPECT: #(true true true false true 7 8 true 1 true false 9 9)"
"0.20.1 review focus 2, V5 and §5.8 (S56): a value has no mutable copy. An
 instance-side super send from a method of the value class's ordinary
 superclass skips the generated copies and reaches Object's. In 0.20.0
 Object's shallowCopy made a writable copy of the value, and Object's deepCopy
 and the private copy-with-values primitive wrote other fields into it. Now
 Object's shallowCopy answers the value itself, as the generated one does;
 Object's deepCopy answers a new value built through the constructor from the
 deepCopy of each field, as the generated one does (= but not ==, its
 initializers run); the copy-with-values primitive builds a value through the
 constructor from the values it is given (nil keeps the receiver's field; a
 derived field is recomputed by initialize). The receiver keeps its fields."
Object subclass: #Base.
Base >> rawCopy
  ^ super shallowCopy
Base >> rawDeep
  ^ super deepCopy
Base valueSubclass: #Pt instanceVariableNames: 'x y'.
Base valueSubclass: #Sq instanceVariableNames: 'n' derivedNames: 'sq'.
Sq >> initialize
  sq := n * n
| p d c k s |
p := Pt x: 1 y: 2.
d := p rawDeep.
c := p __copyWithInstVarValues: #(7 8).
k := p __copyWithInstVarValues: #(nil nil).
s := (Sq n: 2) __copyWithInstVarValues: #(3 100).
{ p rawCopy == p.
  p shallowCopy == p.
  (d = p) & (d class == Pt).
  d == p.
  ([d instVarNamed: 'x' put: 9. #written] on: ModificationForbidden do: [:e | #ro]) == #ro.
  c x. c y.
  ([c instVarNamed: 'x' put: 9. #written] on: ModificationForbidden do: [:e | #ro]) == #ro.
  p x.
  k = p. k == p.
  s sq. (Sq n: 2) rawDeep sq + 5 }
