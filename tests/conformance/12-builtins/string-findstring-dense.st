"EXPECT: dense matches cost what a scan costs"
"findString:startingAt: costs what the distance to the match costs, so occurrencesOfString: and splitOn: with a String stay as cheap as a character scan when matches are dense: on 40 KB, occurrencesOfString: 'a' over a String of a's must take less than 8 times count: over it, and splitOn: ',' over 'abc,' repeated less than 3 times splitOn: $, (they took about 80 and 5 times while every search read 4096 characters). The minimum of three runs is compared, with a 5 ms floor on the baselines."
| best s c a occ count str chr |
best := [:block | | t |
  t := nil.
  3 timesRepeat: [| r | r := Time millisecondsToRun: block.
    (t isNil or: [r < t]) ifTrue: [t := r]].
  t].
a := $a.
s := String new: 40 * 1024 withAll: $a.
c := String streamContents: [:w | (40 * 256) timesRepeat: [w nextPutAll: 'abc,']].
occ := best value: [s occurrencesOfString: 'a'].
count := best value: [s count: [:x | x = a]].
str := best value: [c splitOn: ','].
chr := best value: [c splitOn: $,].
(occ < (8 * (count max: 5)) and: [str < (3 * (chr max: 5))])
  ifTrue: ['dense matches cost what a scan costs']
  ifFalse: ['dense matches cost more than a scan: occurrencesOfString: ' , occ printString , ' ms vs count: ' , count printString , ' ms; splitOn: String ' , str printString , ' ms vs Character ' , chr printString , ' ms']
