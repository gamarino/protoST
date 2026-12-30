Object subclass: #Scaler.

Scaler >> scale: aColl by: factor
  | offset |
  offset := factor * 10.
  ^ aColl collect: [ :x | x * factor + offset ]

(Scaler new scale: #(1 2 3) by: 2) printNl.
