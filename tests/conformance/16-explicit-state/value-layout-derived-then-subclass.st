"EXPECT: #(1 2 3 nil)"
"Addendum A2: the layout is per class, root first, each class's non-derived
 fields then its derived ones. The constructor's arguments are the non-derived
 fields only, so a subclass's own argument goes to its own field, past the
 superclass's derived field (which stays nil until initialize computes it)."
Object valueSubclass: #Rect instanceVariableNames: 'width height' derivedNames: 'area'.
Rect valueSubclass: #Box instanceVariableNames: 'depth'.
| b |
b := Box width: 1 height: 2 depth: 3.
{ b width. b height. b depth. b area }
