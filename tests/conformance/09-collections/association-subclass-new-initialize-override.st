"EXPECT: #(1 1 #inherited 1 #leafOwn nil 1)"
"Addendum §5.4 (D77), Task 18 fix round 2: new on a user subclass of
 Association sends initialize exactly once, and runs the initialize found
 by lookup wherever it is defined: on the class itself, inherited from an
 intermediate user subclass, or overridden again below it. An override
 whose body is `^ self` changes nothing; when it is redefined later, the
 next new runs the new definition."
Association subclass: #Base instanceVariableNames: 'count origin'.
Base >> initialize  count := (count ifNil: [0]) + 1. origin := #inherited.
Base >> count ^ count.
Base >> origin ^ origin.
Base subclass: #Mid instanceVariableNames: ''.
Mid subclass: #Leaf instanceVariableNames: ''.
Leaf >> initialize  super initialize. origin := #leafOwn.
Base subclass: #Quiet instanceVariableNames: ''.
Quiet >> initialize  ^ self.
| before |
before := Quiet new count.
Quiet >> initialize  super initialize.
{ Base new count. Mid new count. Mid new origin. Leaf new count. Leaf new origin. before. Quiet new count }
