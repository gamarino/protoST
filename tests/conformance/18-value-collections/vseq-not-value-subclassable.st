"EXPECT-ERROR: ValueSequence cannot be subclassed; hold one in a field of a value class instead"
"Addendum §4.9, §7 VC2 (pre-flight ruling C25: VC2, not V18): valueSubclass:
 on ValueSequence is refused like subclass:."
ValueSequence valueSubclass: #Path instanceVariableNames: 'steps'.
