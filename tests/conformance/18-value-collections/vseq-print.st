"EXPECT: a ValueSequence(1 2 3)"
"Addendum §4.9: a ValueSequence prints in the style of OrderedCollection.
 (The runner shows a String result without its quotes.)"
(ValueSequence withAll: #(1 2 3)) printString
