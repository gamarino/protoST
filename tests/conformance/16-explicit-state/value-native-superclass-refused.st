"EXPECT-ERROR: the value class Ids cannot inherit from Array: its instances have a native representation; hold one in a field instead"
"Addendum A9, V18: a kernel class whose instances have a native representation
 declares no instance variables, yet cannot be the superclass of a value class."
Array valueSubclass: #Ids instanceVariableNames: 'n'.
'not reached' printNl.
