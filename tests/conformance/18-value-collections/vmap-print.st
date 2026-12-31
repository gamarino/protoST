"EXPECT: a ValueMap('a'->1)"
"Addendum §4.9: a ValueMap prints as a Dictionary does (a short Symbol prints
 as the equal String, STATUS D35; the runner shows a String result without
 its quotes)."
(ValueMap new withAt: #a put: 1) printString
