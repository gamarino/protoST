"EXPECT: #(3 1)"
"Addendum §4.4: a ValueSet holds distinct elements, compared by = across the
 numeric tower."
{ (ValueSet withAll: #(1 2 2 3)) size. (ValueSet with: 1 with: 1.0) size }
