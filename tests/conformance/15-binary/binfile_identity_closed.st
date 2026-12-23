"EXPECT: true true true"
"BinaryFile: stat, realPath and isSameFileAs: after close signal Error 'BinaryFile is closed', as every use but close does."
| dir f closed |
dir := FileSystem temp / ('protost-binfile-identity-closed-' , Smalltalk pid printString).
dir ensureCreateDirectory.
[f := BinaryFile open: dir / 'seg' options: #(#read #write #create).
 f close] ensure: [dir deleteAll].
closed := [:block | [block value. false] on: Error do: [:e | e messageText includesSubstring: 'BinaryFile is closed']].
((Array with: (closed value: [f stat]) with: (closed value: [f realPath]) with: (closed value: [f isSameFileAs: dir / 'seg']))
  collect: [:each | each printString]) inject: '' into: [:acc :each | acc isEmpty ifTrue: [each] ifFalse: [acc , ' ' , each]].
