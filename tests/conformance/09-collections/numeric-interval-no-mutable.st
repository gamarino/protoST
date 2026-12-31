"EXPECT: #(true true true true true true true true #(false 'NumericInterval' #(1 5 9) #(1 5 9)) 7)"
"0.20.1, maintainer decision 3b (addendum §5.5, C4): a NumericInterval is
 born immutable, as the integer Interval is since 0.20.0. Ten thousand
 empty, single-element, inexact-stride and Float ranges, built in a method
 from non-literal bounds and read once by size, make no mutable (within the
 measurement slack of 16; benchmarks/reports/data/2026-12-30-0200/
 interval_births.st measured 10 000, 10 000, 20 000 and 10 000 on 0.20.0);
 so do ten thousand copy and shallowCopy of one and NumericInterval basicNew.
 A copy is still another object with the same elements. Control: a program's
 subclass of NumericInterval stays mutable, so its ten thousand ranges count
 at least 10 000 births and the counter is reading the loop."
NumericInterval subclass: #OwnRange instanceVariableNames: 'tag'.
OwnRange >> tag: t  tag := t.
OwnRange >> tag  ^ tag.
Object subclass: #RangeProbe instanceVariableNames: ''.
RangeProbe >> from: s to: a times: n | r | 1 to: n do: [:i | r := s to: a. r size]. ^ r.
RangeProbe >> from: s to: a by: k times: n | r | 1 to: n do: [:i | r := s to: a by: k. r size]. ^ r.
RangeProbe >> copies: r times: n  1 to: n do: [:i | r copy. r shallowCopy]. ^ r.
RangeProbe >> bare: n  1 to: n do: [:i | NumericInterval basicNew]. ^ nil.
RangeProbe >> own: s to: a by: k times: n | r | 1 to: n do: [:i | r := OwnRange from: s to: a by: k. r size]. ^ r.
| p count r |
p := RangeProbe new.
count := [:block | | b0 | b0 := Smalltalk __mutableBirthCount. block value. Smalltalk __mutableBirthCount - b0].
r := p from: 1 to: 10 by: 4 times: 1.
{ (count value: [p from: 1 to: 0 times: 10000]) <= 16.
  (count value: [p from: 1 to: 1 times: 10000]) <= 16.
  (count value: [p from: 1 to: 10 by: 4 times: 10000]) <= 16.
  (count value: [p from: 0.0 to: 1.0 by: 0.25 times: 10000]) <= 16.
  (count value: [p from: 5 to: 1 by: 2 times: 10000]) <= 16.
  (count value: [p copies: r times: 10000]) <= 16.
  (count value: [p bare: 10000]) <= 16.
  (count value: [p own: 1 to: 10 by: 4 times: 10000]) >= 10000.
  { r copy == r. r copy class name. r copy asArray. r shallowCopy asArray }.
  (OwnRange from: 1 to: 10 by: 4) tag: 7; tag }
