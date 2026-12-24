"EXPECT: #(42 nil)"
"§8.8: a binding is visible to every method the block calls synchronously, and to nothing after the block"
Object subclass: #Reader.
Reader >> read
  ^ (Smalltalk at: #Depth) value.
Reader >> deeper
  ^ #(1) collect: [:x | self read].
Smalltalk at: #Depth put: ScopedValue new.
| r |
r := Depth value: 42 during: [ Reader new deeper first ].
{ r. Reader new read }
