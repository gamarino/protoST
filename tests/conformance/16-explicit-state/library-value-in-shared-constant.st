"EXPECT: #(true true true true '500.5' false false false true)"
"0.20.2 (STATUS S65): protoBaseST finding R3-1 in miniature. An invariant
 block holds a Decimal limit in a shared Array (the constant of its check,
 credit_limit <= 500.5). A reflective write into that Decimal, by
 instVarAt:put:, instVarNamed:put: or perform:, used to make it 5000.0, so a
 check elsewhere (here, another actor) then accepted 900, which it refused
 before. Each write is refused, the constant prints as before, and the check
 still refuses 900, on this thread and on an actor, and still accepts 500."
Object subclass: #Checker instanceVariableNames: ''.
Checker >> check: aBlock with: aValue
  ^ aBlock value: aValue

| m D shared check refused |
m := Import from: 'decimal'.
D := m Decimal.
shared := Array with: (D fromString: '500.5').
check := [:amount | amount <= (shared at: 1)].
refused := [:block | [block value. false] on: ModificationForbidden do: [:e | true]].
{ refused value: [(shared at: 1) instVarAt: 3 put: 0].
  refused value: [(shared at: 1) instVarNamed: 'coefficient' put: 50000].
  refused value: [(shared at: 1) perform: #instVarAt:put: with: 3 with: 1].
  refused value: [(shared at: 1) shallowCopy instVarAt: 2 put: 50000].
  (shared at: 1) printString.
  check value: (D fromString: '900').
  check value: 900.
  (Checker new asActor check: check with: 900) wait.
  (Checker new asActor check: check with: 500) wait }
