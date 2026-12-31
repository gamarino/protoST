"EXPECT-ERROR: derivedNames: is a clause of valueSubclass: only; Q is declared with subclass:"
"Addendum A10, V19, final review of 0.20.0 (ledger 29): V19 refuses the
 derivedNames: clause itself on subclass:, so a clause that names nothing is
 refused too; up to the review an empty derivedNames: '' was accepted."
Object subclass: #Q instanceVariableNames: 'a' derivedNames: ''.
'not reached' printNl.
