"EXPECT: #('a ScopedValue' true true)"
"§8.8: ScopedValue is a kernel class under Object"
{ ScopedValue new printString. ScopedValue superclass == Object. (ScopedValue default: 3) default = 3 }
