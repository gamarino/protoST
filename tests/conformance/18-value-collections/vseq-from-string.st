"EXPECT: #(#($a $b $c) 3 #(1 $a $b) 7 0)"
"Addendum §4.8: a String (and a Symbol) is a receiver of asValueSequence and
 an argument of withAll:; its characters are read from the string itself,
 with no mutable."
{ 'abc' asValueSequence asArray.
  (ValueSequence withAll: 'abc') size.
  ((ValueSequence with: 1) withAll: 'ab') asArray.
  #abcdefg asValueSequence size.
  '' asValueSequence size }
