"EXPECT: #(#('tag' 'third') 'hi' 7 true)"
"STATUS D78: a uses: clause may be a #{...} literal. The mixins are installed
 in order, as with a brace; the compiler does not read the class names out of
 it and takes the path of a clause that is not a literal list (names in the
 class's methods are resolved when the method is installed), so a mixin's
 instance variable is still read and written."
Object subclass: #Tagged instanceVariableNames: 'tag'.
Object subclass: #Third instanceVariableNames: 'third'.
Tagged >> hi  ^ 'hi'.
Object subclass: #Both uses: #{ Tagged. Third }.
Object subclass: #Pair instanceVariableNames: 'own' uses: #{ Tagged }.
Pair >> setTag  tag := 7. ^ tag.
{ Both allInstVarNames. Both new hi. Pair new setTag. Both new isKindOf: Third }
