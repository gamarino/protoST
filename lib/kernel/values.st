"Kernel: the value collections (explicit state II, LANGUAGE.md §9.11).

 A ValueSequence is an immutable sequence: the receiver never changes, and
 every update (with:, withAt:put:, withoutAt:, withAll: ...) answers a new
 ValueSequence, or the receiver itself when the update changes nothing. The
 reads, the updates and the conversions are primitives
 (src/primitives/value_collection_prims.cpp); = and hash are
 SequenceableCollection's; the iteration protocol is Collection's, answering
 ValueSequences from collect:, select:, reject: and ,.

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
