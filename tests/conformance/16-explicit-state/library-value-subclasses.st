"EXPECT: #('Decimal is a value class: subclass it with valueSubclass:' 'CalendarDate is a value class: subclass it with valueSubclass:' 'UUID is a value class: subclass it with valueSubclass:' true '1.5' true 'EUR' true 'Price is made with sign:coefficient:exponent:kind:currency:, not sign:coefficient:exponent:kind:' true '2026-12-25' true true 1 2 true)"
"0.20.2 (STATUS S65): a program subclass of a library value follows the
 value-class rules (LANGUAGE.md 4.14.1). subclass: on Decimal, CalendarDate
 or UUID is refused (V3). A value subclass without fields is made by the
 library's constructors and parsers and is immutable; one with fields is
 made by its own generated constructor, and the library's constructors,
 which reach the superclass's, are refused (V6). Equal values stay equal
 with equal hashes across the subclass and as Set elements and Dictionary
 keys."
| md mc mu refused |
md := Import from: 'decimal'.
mc := Import from: 'calendar'.
mu := Import from: 'uuid'.
refused := [:block | [block value. false] on: ModificationForbidden do: [:e | true]].
{ [md Decimal subclass: #Money] on: Error do: [:e | e messageText].
  [mc CalendarDate subclass: #Holiday] on: Error do: [:e | e messageText].
  [mu UUID subclass: #TaggedUUID] on: Error do: [:e | e messageText] } , (
[ md Decimal valueSubclass: #Amount.
  md Decimal valueSubclass: #Price instanceVariableNames: 'currency'.
  mc CalendarDate valueSubclass: #Holiday.
  { (Amount fromString: '1.5') class == Amount.
    (Amount fromString: '1.5') printString.
    refused value: [(Amount fromString: '1.5') instVarAt: 2 put: 9].
    (Price sign: 0 coefficient: 15 exponent: -1 kind: #finite currency: 'EUR') currency.
    (Price sign: 0 coefficient: 15 exponent: -1 kind: #finite currency: 'EUR') = (md Decimal fromString: '1.5').
    [Price fromString: '1.5'] on: Error do: [:e | e messageText].
    (Holiday year: 2026 month: 12 day: 25) class == Holiday.
    (Holiday year: 2026 month: 12 day: 25) printString.
    (Holiday year: 2026 month: 12 day: 25) = (mc CalendarDate year: 2026 month: 12 day: 25).
    (Holiday year: 2026 month: 12 day: 25) hash = (mc CalendarDate year: 2026 month: 12 day: 25) hash.
    (Set new add: (md Decimal fromString: '1.5'); add: (md Decimal fromString: '1.50'); yourself) size.
    (Set new add: (mc CalendarDate fromOrdinal: 1); add: (mc CalendarDate fromOrdinal: 2); add: (mc CalendarDate year: 1 month: 1 day: 1); yourself) size.
    ((Dictionary new at: (mu UUID fromBytes: (ByteArray new: 16)) put: #zero; yourself)
      at: (mu UUID fromString: '00000000000000000000000000000000')) == #zero } ] value)
