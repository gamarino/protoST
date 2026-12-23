"EXPECT: true true true false"
"copyFrom: 1 to: self size answers the receiver itself (protoCore's slice of the whole range): Strings are immutable, so sharing is safe, as String >> copy already shares. A part is a new String, equal and not identical; the receiver cannot be changed through either."
| s whole part |
s := 'héllo' , ' world'.
whole := s copyFrom: 1 to: s size.
part := s copyFrom: 1 to: 5.
{ whole == s. whole = s. part = 'héllo'. ([s at: 1 put: $x. true] on: Error do: [:e | false]) }
  inject: '' into: [:acc :each | acc isEmpty ifTrue: [each printString] ifFalse: [acc , ' ' , each printString]]
