"EXPECT: #('ValueSequence' 'ValueSequence' 'ValueSequence' 'ValueSequence' 'ValueSequence' 'ValueSequence' true #refused 'collections must have the same size' 'Array' 'Array')"
"§9.11, final review of 0.20.0 (A I2): the derived results of a
 ValueSequence that SequenceableCollection and Collection define (reversed,
 reverse, with:collect:, withIndexCollect:, sorted, sorted:) answer a
 ValueSequence, as collect:, select: and , do; up to the review they answered
 a mutable Array. reverse answers a reversed copy, as reversed does, and the
 receiver is unchanged. with:collect: still refuses collections of different
 sizes. reversed on an Array and on an Interval still answers an Array."
| s results |
s := #{3. 1. 2}.
results := { s reversed. s reverse. s with: #(10 20 30) collect: [:a :b | a + b].
  s withIndexCollect: [:e :i | e * i]. s sorted. s sorted: [:a :b | a >= b] }.
{ (results at: 1) class name. (results at: 2) class name. (results at: 3) class name.
  (results at: 4) class name. (results at: 5) class name. (results at: 6) class name.
  results = { #{2. 1. 3}. #{2. 1. 3}. #{13. 21. 32}. #{3. 2. 6}. #{1. 2. 3}. #{3. 2. 1} }
    & (s = #{3. 1. 2}).
  [s reversed at: 1 put: 0. #written] on: ModificationForbidden do: [:e | #refused].
  [s with: #(1 2) collect: [:a :b | a]] on: Error do: [:e | e messageText].
  #(1 2 3) reversed class name. (1 to: 3) reversed class name }
