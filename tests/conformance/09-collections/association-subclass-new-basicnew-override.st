"EXPECT: #(#viaBasicNew #viaBasicNew #viaBasicNew 'nil->nil' 'A4')"
"Addendum §5.4 (D77), Task 18 fix round 2: new on a user subclass of
 Association is basicNew then initialize, as Object class >> new is, so a
 class-side basicNew the subclass overrides runs, exactly as for an Object
 subclass (0.19.3 answers the same). The review's probe, verbatim."
Association subclass: #A3 instanceVariableNames: 'tag'.
A3 class >> basicNew  ^ super basicNew setTag.
A3 >> setTag  tag := #viaBasicNew.
A3 >> tag ^ tag.
Object subclass: #O3 instanceVariableNames: 'tag'.
O3 class >> basicNew  ^ super basicNew setTag.
O3 >> setTag  tag := #viaBasicNew.
O3 >> tag ^ tag.
Association subclass: #A4 instanceVariableNames: ''.
A4 class >> initialize ^ self.
{ A3 new tag. O3 new tag. A3 basicNew tag. (Association new) printString. A4 new class name }
