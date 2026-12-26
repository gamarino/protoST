"EXPECT: true"
"§13 stdlib: JSON parse: answers the correctly rounded Float of a number literal, the same Float the literal
 reads as in source and String >> asNumber answers (a large or small exponent, many fraction digits, a
 subnormal, the overflow to infinity and the underflow to zero, as Python's json.loads)."
m := Import from: 'json'.
((m JSON parse: '1.5e300') = 1.5e300)
  & ((m JSON parse: '-1.5e300') = -1.5e300)
  & ((m JSON parse: '1e-300') = 1e-300)
  & ((m JSON parse: '0.1') = 0.1)
  & ((m JSON parse: '0.30000000000000004') = 0.30000000000000004)
  & ((m JSON parse: '123456789.123456789e10') = '123456789.123456789e10' asNumber)
  & ((m JSON parse: '2.2250738585072014E-308') = 2.2250738585072014e-308)
  & ((m JSON parse: '5e-324') = '5e-324' asNumber)
  & ((m JSON parse: '1e400') = '1e400' asNumber)
  & ((m JSON parse: '1e-400') = 0.0)
  & ((m JSON parse: '[1.5e300, 2]') = { 1.5e300. 2 }).
