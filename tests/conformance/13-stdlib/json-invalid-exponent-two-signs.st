"EXPECT-ERROR: JSON parse error"
"§13 stdlib: an exponent takes at most one sign (RFC 8259 'exp = e [ minus / plus ] 1*DIGIT'): 1e+-5 is not a
 JSON number."
m := Import from: 'json'.
m JSON parse: '1e+-5'.
