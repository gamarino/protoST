"EXPECT: #(true true 'deepCopy cannot write the copy of a Pt: the copy is immutable; nothing was written' 'deepCopy cannot write the copy of a Pt: the copy is immutable; nothing was written' true 1)"
"0.20.1 review focus 2, V5 and §5.6 (S56): a value has no mutable copy. The
 generated shallowCopy answers the value itself; an instance-side super send
 from a method of the value class's ordinary superclass skips it and reaches
 Object's shallowCopy primitive, which made a writable copy of the value in
 0.20.0. It now answers the receiver too. Object's deepCopy (reached the same
 way) and the private copy-with-values primitive write into that copy, so
 they are refused as on any immutable receiver, and the value keeps its
 fields."
Object subclass: #Base.
Base >> rawCopy
  ^ super shallowCopy
Base >> rawDeep
  ^ super deepCopy
Base valueSubclass: #Pt instanceVariableNames: 'x y'.
| p |
p := Pt x: 1 y: 2.
{ p rawCopy == p.
  p shallowCopy == p.
  [p rawDeep] on: ModificationForbidden do: [:e | e messageText].
  [p __copyWithInstVarValues: #(7 8)] on: ModificationForbidden do: [:e | e messageText].
  (p __copyWithInstVarValues: #(nil nil)) == p.
  p x }
