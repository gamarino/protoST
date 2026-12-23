"EXPECT: true true true"
"BinaryFile>>isSameFileAs: takes a String or a FileReference: anything else signals Error naming the selector; a path with a NUL byte names no file (false). #nonBlocking is one of BinaryFile options."
| dir f msg rows |
dir := FileSystem temp / ('protost-binfile-identity-args-' , Smalltalk pid printString).
dir ensureCreateDirectory.
[f := BinaryFile open: dir / 'seg' options: #(#read #write #create).
 msg := [:block | [block value. 'no error'] on: Error do: [:e | e messageText]].
 rows := {
   (msg value: [f isSameFileAs: 42]) includesSubstring: 'BinaryFile>>isSameFileAs:'.
   (f isSameFileAs: 'se' , (String with: (Character value: 0)) , 'g') not.
   BinaryFile options includes: #nonBlocking}.
 f close] ensure: [dir deleteAll].
(rows collect: [:each | each printString]) inject: '' into: [:acc :each | acc isEmpty ifTrue: [each] ifFalse: [acc , ' ' , each]].
