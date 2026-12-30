"EXPECT: #(true true true '#(1 #(2 3))')"
"Addendum §5.3 (C2, D76): a read-only literal is still an Array; class,
 equality, hash and printing are unchanged."
{ #(1 2) class == Array. #(1 2) = {1. 2}. #(1 2) hash = {1. 2} hash. #(1 #(2 3)) printString }
