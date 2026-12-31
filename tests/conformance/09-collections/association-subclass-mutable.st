"EXPECT: 2"
"Addendum §5.4 (D77): the refusal is by representation, not by class. An
 instance of a user subclass of Association made with new is an ordinary
 mutable instance, and key:, value: and key:value: write it."
| s |
Association subclass: #Slot instanceVariableNames: ''.
s := Slot new.
s key: #a value: 1.
s value: 2.
s value
