"EXPECT: #('a' '' 'b' 'c') #('a' 'b') #('a' 'b') #('a' 'b') #('' '') #('' 'x') #() #('x') #('ñandú' 'ü' 'Ωμέγα') #('a' '' 'b') 4 a"
"String >> lines: CR, LF and CRLF each end a line, empty lines are kept, a final terminator adds no empty line, LF CR is two terminators, non-ASCII text is kept, the empty string has no lines, and linesDo: visits the same lines."
| lf cr rows seen |
lf := String lf.
cr := String cr.
rows := OrderedCollection new.
rows add: ('a' , lf , lf , 'b' , cr , lf , 'c' , lf) lines printString.
rows add: ('a' , cr , 'b') lines printString.
rows add: ('a' , cr , lf , 'b' , cr , lf) lines printString.
rows add: ('a' , lf , 'b' , cr) lines printString.
rows add: (lf , lf) lines printString.
rows add: (cr , lf , 'x') lines printString.
rows add: '' lines printString.
rows add: 'x' lines printString.
rows add: ('ñandú' , lf , 'ü' , cr , lf , 'Ωμέγα') lines printString.
rows add: ('a' , lf , cr , 'b') lines printString.
seen := OrderedCollection new.
('a' , lf , 'b' , lf , lf , 'cd') linesDo: [:each | seen add: each].
rows add: seen size printString , ' ' , seen first.
rows inject: '' into: [:acc :each | acc isEmpty ifTrue: [each] ifFalse: [acc , ' ' , each]]
