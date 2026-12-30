"EXPECT: #(true true)"
"Addendum §4.9: MessagePack encode: writes a ValueSequence as an array and a
 ValueMap as a map, byte for byte as it writes the Array and the Dictionary
 holding the same elements. Decoding is unchanged (it answers Array and
 Dictionary)."
| d |
d := Dictionary new.
d at: 'k' put: 1.
{ (MessagePack encode: (ValueSequence withAll: #(1 2))) = (MessagePack encode: #(1 2)).
  (MessagePack encode: (ValueMap new withAt: 'k' put: 1)) = (MessagePack encode: d) }
