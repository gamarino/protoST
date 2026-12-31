"EXPECT: #(#(1 7 8 4 5) #(7 8 3 4 5) #(1 2 3 7 8) #(1 2 3) #(1 8 9 4 5) true true #(1 7 8 4) #(9 1 2 9) #(1 1 2 4))"
"replaceFrom:to:with: writes the replacement over start..stop of an Array or
 an OrderedCollection and answers the receiver itself: in the middle, at both
 ends, the empty range with an empty replacement, the startingAt: variant; the
 receiver stays the same object; an OrderedCollection; the replacement read
 from the receiver itself (the elements it held before the write)."
| mid head tail none from same oc ocSame bounds self1 |
mid := {1. 2. 3. 4. 5}.
mid replaceFrom: 2 to: 3 with: {7. 8}.
head := {1. 2. 3. 4. 5}.
head replaceFrom: 1 to: 2 with: {7. 8}.
tail := {1. 2. 3. 4. 5}.
tail replaceFrom: 4 to: 5 with: {7. 8}.
none := {1. 2. 3}.
none replaceFrom: 1 to: 0 with: #().
none replaceFrom: 4 to: 3 with: #().
from := {1. 2. 3. 4. 5}.
from replaceFrom: 2 to: 3 with: #(7 8 9 10) startingAt: 2.
same := {1. 2}.
oc := #(1 2 3 4) asOrderedCollection.
ocSame := (oc replaceFrom: 2 to: 3 with: {7. 8}) == oc.
bounds := {9. 9. 9. 9}.
bounds replaceFrom: 2 to: 3 with: #(1 2).
self1 := {1. 2. 3. 4}.
self1 replaceFrom: 2 to: 3 with: self1 startingAt: 1.
{ mid. head. tail. none. from.
  (same replaceFrom: 1 to: 1 with: #(3)) == same.
  ocSame.
  oc asArray. bounds. self1 }
