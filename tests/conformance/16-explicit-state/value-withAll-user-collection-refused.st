"EXPECT: #('withAll: expects field -> value Associations, not a Pairs')"
"Explicit-state spec §5.4, V17 (fix round 1 ruling): a user Collection
 subclass without a native store can be walked only through its do:, which
 gathers into a mutable collection, so withAll: refuses it with V17 rather
 than make a mutable on an update path."
Object valueSubclass: #Pt instanceVariableNames: 'x y'.
Collection subclass: #Pairs instanceVariableNames: 'items'.
Pairs >> items: c
  items := c
Pairs >> do: aBlock
  items do: aBlock
Pairs >> printOn: aStream
  aStream nextPutAll: 'a Pairs'

{ [(Pt x: 1 y: 2) withAll: (Pairs new items: { #x -> 7 })] on: InvalidArgument do: [:e | e messageText] }
