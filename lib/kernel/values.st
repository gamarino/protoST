"Kernel: the value collections (explicit state II, LANGUAGE.md §9.11).

 A ValueSequence is an immutable sequence: the receiver never changes, and
 every update (with:, withAt:put:, withoutAt:, withAll: ...) answers a new
 ValueSequence, or the receiver itself when the update changes nothing. The
 reads, the updates and the conversions are primitives
 (src/primitives/value_collection_prims.cpp); = and hash are
 SequenceableCollection's; the iteration protocol is Collection's, answering
 ValueSequences from collect:, select:, reject: and ,.

 A ValueMap (key -> value, keys compared by =) and a ValueSet (distinct
 elements) follow the same rule over protoCore's hashed map: withAt:put:,
 withoutKey:, with:, without: and withAll: answer new values; their reads,
 updates, conversions, = and hash are primitives. A ValueMap's derived
 results (collect:, select:) are a ValueSequence of its values, as a
 Dictionary's are an Array; a ValueSet's are ValueSets.

 This file holds what is written in protoST: species, the copies, and the
 refusals. Every in-place mutator a kernel collection defines is refused on
 a value collection with ModificationForbidden (VC1), whose text names the
 update that answers a new value (plan decision D-h). The refusals are
 defined on the value class itself, so a mutator inherited from Collection
 or SequenceableCollection cannot slip through as a silent no-op."

"--- the refusal text (VC1) -------------------------------------------------"

Collection >> __refuseValueMutation: aSelectorName with: anAlternative
  "Signal VC1 for the mutator aSelectorName (a String), naming the update
   anAlternative that answers a new value."
  ^ ModificationForbidden new signal: 'a ' , self class name , ' is a value: ' , aSelectorName
      , ' cannot change it; answer a new one with ' , anAlternative.

Collection >> __refuseValueMutation: aSelectorName
  "Signal VC1 for a mutator without a direct alternative."
  ^ ModificationForbidden new signal: 'a ' , self class name , ' is a value: ' , aSelectorName
      , ' cannot change it; build a new one with the with… messages'.

"--- ValueSequence ------------------------------------------------------------"

ValueSequence >> species
  ^ ValueSequence.

"A value never changes, so a copy is indistinguishable from it."
ValueSequence >> copy
  ^ self.

ValueSequence >> shallowCopy
  ^ self.

ValueSequence >> deepCopy
  ^ self collect: [:each | each deepCopy].

ValueSequence >> copyWith: anObject
  ^ self with: anObject.

"reversed, withIndexCollect:, sorted and sorted: are primitives answering a
 ValueSequence (reverse is SequenceableCollection's, ^ self reversed);
 with:collect: reads the other collection by index, as
 SequenceableCollection's does, and answers a ValueSequence too."
ValueSequence >> with: other collect: aBlock
  other size = self size ifFalse: [^ self error: 'collections must have the same size'].
  ^ self withIndexCollect: [:each :i | aBlock value: each value: (other at: i)].

"The refused mutators (VC1), the D-h table first."

ValueSequence >> at: anIndex put: anObject
  ^ self __refuseValueMutation: 'at:put:' with: 'withAt:put:'.

ValueSequence >> add: anObject
  ^ self __refuseValueMutation: 'add:' with: 'with:'.

ValueSequence >> addLast: anObject
  ^ self __refuseValueMutation: 'addLast:' with: 'with:'.

ValueSequence >> addFirst: anObject
  ^ self __refuseValueMutation: 'addFirst:' with: 'withFirst:'.

ValueSequence >> removeFirst
  ^ self __refuseValueMutation: 'removeFirst' with: 'withoutFirst'.

ValueSequence >> removeLast
  ^ self __refuseValueMutation: 'removeLast' with: 'withoutLast'.

ValueSequence >> remove: anObject
  ^ self __refuseValueMutation: 'remove:' with: 'without:'.

ValueSequence >> addAll: aCollection
  ^ self __refuseValueMutation: 'addAll:' with: 'withAll:'.

ValueSequence >> removeAt: anIndex
  ^ self __refuseValueMutation: 'removeAt:' with: 'withoutAt:'.

ValueSequence >> add: anObject beforeIndex: anIndex
  ^ self __refuseValueMutation: 'add:beforeIndex:' with: 'withAt:insert:'.

ValueSequence >> remove: anObject ifAbsent: aBlock
  ^ self __refuseValueMutation: 'remove:ifAbsent:'.

ValueSequence >> removeAll: aCollection
  ^ self __refuseValueMutation: 'removeAll:'.

ValueSequence >> removeAll
  ^ self __refuseValueMutation: 'removeAll'.

ValueSequence >> removeAllSuchThat: aBlock
  ^ self __refuseValueMutation: 'removeAllSuchThat:'.

ValueSequence >> sort
  ^ self __refuseValueMutation: 'sort'.

ValueSequence >> sort: aBlock
  ^ self __refuseValueMutation: 'sort:'.

ValueSequence >> replaceFrom: start to: stop with: replacement
  ^ self __refuseValueMutation: 'replaceFrom:to:with:' with: 'copyReplaceFrom:to:with:'.

ValueSequence >> replaceFrom: start to: stop with: replacement startingAt: repStart
  ^ self __refuseValueMutation: 'replaceFrom:to:with:startingAt:' with: 'copyReplaceFrom:to:with:'.

ValueSequence >> add: anObject afterIndex: anIndex
  ^ self __refuseValueMutation: 'add:afterIndex:'.

ValueSequence >> removeFirst: n
  ^ self __refuseValueMutation: 'removeFirst:'.

ValueSequence >> removeLast: n
  ^ self __refuseValueMutation: 'removeLast:'.

ValueSequence >> addAllFirst: aCollection
  ^ self __refuseValueMutation: 'addAllFirst:'.

ValueSequence >> addAllLast: aCollection
  ^ self __refuseValueMutation: 'addAllLast:' with: 'withAll:'.

"--- ValueMap -------------------------------------------------------------------"

"collect:, select: and reject: visit the values and lose the keys, as a
 Dictionary's derived results do: they answer a ValueSequence."
ValueMap >> species
  ^ ValueSequence.

ValueMap >> copy
  ^ self.

ValueMap >> shallowCopy
  ^ self.

ValueMap >> deepCopy
  | out |
  out := ValueMap new.
  self keysAndValuesDo: [:key :value | out := out withAt: key put: value deepCopy].
  ^ out.

ValueMap >> at: aKey ifPresent: aBlock
  (self includesKey: aKey) ifFalse: [^ nil].
  ^ aBlock cull: (self at: aKey).

ValueMap >> at: aKey ifPresent: presentBlock ifAbsent: absentBlock
  (self includesKey: aKey) ifFalse: [^ absentBlock value].
  ^ presentBlock cull: (self at: aKey).

"copyWith: an Association, as a Dictionary's copy add:s it: the map with
 that key -> value, a new ValueMap (or the receiver when nothing changes)."
ValueMap >> copyWith: anAssociation
  ^ self withAt: anAssociation key put: anAssociation value.

ValueMap >> keyAtValue: aValue
  ^ self keyAtValue: aValue ifAbsent: [nil].

ValueMap >> keyAtValue: aValue ifAbsent: aBlock
  self keysAndValuesDo: [:k :v | v = aValue ifTrue: [^ k]].
  ^ aBlock value.

"The refused mutators (VC1): the in-place protocol of Dictionary and
 Collection."

ValueMap >> at: aKey put: anObject
  ^ self __refuseValueMutation: 'at:put:' with: 'withAt:put:'.

ValueMap >> removeKey: aKey
  ^ self __refuseValueMutation: 'removeKey:' with: 'withoutKey:'.

ValueMap >> removeKey: aKey ifAbsent: aBlock
  ^ self __refuseValueMutation: 'removeKey:ifAbsent:' with: 'withoutKey:'.

ValueMap >> add: anAssociation
  ^ self __refuseValueMutation: 'add:' with: 'withAt:put:'.

ValueMap >> addAll: aCollection
  ^ self __refuseValueMutation: 'addAll:' with: 'withAll:'.

ValueMap >> at: aKey ifAbsentPut: aBlock
  ^ self __refuseValueMutation: 'at:ifAbsentPut:'.

ValueMap >> remove: anObject
  ^ self __refuseValueMutation: 'remove:'.

ValueMap >> remove: anObject ifAbsent: aBlock
  ^ self __refuseValueMutation: 'remove:ifAbsent:'.

ValueMap >> removeAll
  ^ self __refuseValueMutation: 'removeAll'.

ValueMap >> removeAll: aCollection
  ^ self __refuseValueMutation: 'removeAll:'.

ValueMap >> removeAllSuchThat: aBlock
  ^ self __refuseValueMutation: 'removeAllSuchThat:'.

"--- ValueSet -------------------------------------------------------------------"

ValueSet >> species
  ^ ValueSet.

ValueSet >> copy
  ^ self.

ValueSet >> shallowCopy
  ^ self.

ValueSet >> deepCopy
  ^ self collect: [:each | each deepCopy].

ValueSet >> copyWith: anObject
  ^ self with: anObject.

"union: is withAll: (a primitive of its own, so a refusal names union:);
 intersection: and difference: keep the receiver's species, ValueSet,
 through select: and reject:."
ValueSet >> intersection: aCollection
  ^ self select: [:each | aCollection includes: each].

ValueSet >> difference: aCollection
  ^ self reject: [:each | aCollection includes: each].

"The refused mutators (VC1)."

ValueSet >> add: anObject
  ^ self __refuseValueMutation: 'add:' with: 'with:'.

ValueSet >> addAll: aCollection
  ^ self __refuseValueMutation: 'addAll:' with: 'withAll:'.

ValueSet >> remove: anObject
  ^ self __refuseValueMutation: 'remove:' with: 'without:'.

ValueSet >> remove: anObject ifAbsent: aBlock
  ^ self __refuseValueMutation: 'remove:ifAbsent:' with: 'without:'.

ValueSet >> removeAll
  ^ self __refuseValueMutation: 'removeAll'.

ValueSet >> removeAll: aCollection
  ^ self __refuseValueMutation: 'removeAll:'.

ValueSet >> removeAllSuchThat: aBlock
  ^ self __refuseValueMutation: 'removeAllSuchThat:'.
