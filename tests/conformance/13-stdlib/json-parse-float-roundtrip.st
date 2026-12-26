"EXPECT: true"
"§13 stdlib: a Float survives JSON stringify: then parse: unchanged (stringify: writes the shortest decimal
 that reads back as the same Float; parse: must read it back correctly rounded)."
m := Import from: 'json'.
floats := { 1.5e300. 1.0e-300. 0.1. 1.0 / 3.0. 2.0 sqrt * 1.0e200. 123.456e-150. 9007199254740993.0 }.
floats inject: true into: [:ok :f | ok & ((m JSON parse: (m JSON stringify: f)) = f)].
