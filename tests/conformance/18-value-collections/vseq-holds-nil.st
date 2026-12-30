"EXPECT: #(nil nil)"
"A ValueSequence holds nil as an element like any other value."
((ValueSequence with: nil with: 1) withAt: 2 put: nil) asArray
