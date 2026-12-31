"EXPECT: #(1 'uno')"
"Addendum §4.7, LANGUAGE.md §9.6: keys are compared by =, numbers across the
 tower, so 1.0 replaces the value at 1. (#uno is a short Symbol, which is the
 equal String, STATUS D35, so it prints as 'uno'.)"
| m |
m := (ValueMap new withAt: 1 put: #one) withAt: 1.0 put: #uno.
{ m size. m at: 1 }
