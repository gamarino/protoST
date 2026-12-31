"EXPECT: #('MessagePack cannot encode an instance of Array class' 'MessagePack cannot encode an instance of OrderedCollection class' 'MessagePack cannot encode an instance of Array class')"
"STATUS S53: a collection class object is not an array, and MessagePack
 encode: refuses it, at the top or nested, instead of encoding it as empty."
{ [MessagePack encode: Array] on: Error do: [:e | e messageText].
  [MessagePack encode: OrderedCollection] on: Error do: [:e | e messageText].
  [MessagePack encode: (Array with: Array)] on: Error do: [:e | e messageText] }
