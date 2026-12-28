"EXPECT: 915499 314795 434"
"The exact sum 1 + 1/2 + ... + 1/1000. Each addition reduces by the gcd of integers of up to 1,400 bits; a division whose cost per quotient bit is several big-integer operations (protoST up to 0.19.1) needs minutes here, so the test's time limit guards it."
| sum |
sum := 0.
1 to: 1000 do: [:n | sum := sum + (1 / n)].
(sum numerator \\ 1000007) printString , ' ' , (sum denominator \\ 1000007) printString , ' ' , sum numerator printString size printString.
