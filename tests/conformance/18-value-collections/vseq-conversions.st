"EXPECT: #(ValueSequence #(1 2) #(1 2 3) Array OrderedCollection true)"
"Addendum §4.8: asValueSequence from an Array, an OrderedCollection and an
 Interval; asArray and asOrderedCollection answer mutable collections; a
 ValueSequence converted to one answers itself."
| s |
s := ValueSequence withAll: #(1 2 3).
{ #(1 2) asValueSequence class.
  (OrderedCollection withAll: #(1 2)) asValueSequence asArray.
  (1 to: 3) asValueSequence asArray.
  s asArray class.
  s asOrderedCollection class.
  s asValueSequence == s }
