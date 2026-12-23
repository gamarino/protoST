"EXPECT: true true true true true true true true true true true true true true true"
"BinaryFile: the identity of an open file (the request protoBaseST filed, 2026-12-19). #nonBlocking opens; stat answers FileReference>>stat's Array, read from the descriptor (readable and writable are the descriptor's access mode); realPath is the path the system gives for the descriptor (Linux and macOS; nil allowed elsewhere); isSameFileAs: compares the file a path names with the file opened. The path moves, the descriptor does not; another file under the old name is not the same file. POSIX rows: a FIFO with no writer opens at once (a timer releases a waiting open after 5 s, so a regression fails instead of waiting for the runner's timeout) and is not a regular file; a directory opens and stat says so (on Windows those rows answer true without asking)."
| dir f r rows posix linuxOrMac st guard opened waited writer |
opened := false.
waited := false.
posix := Smalltalk platform ~= 'windows'.
linuxOrMac := Smalltalk platform = 'linux' or: [Smalltalk platform = 'macos'].
dir := FileSystem temp / ('protost-binfile-identity-' , Smalltalk pid printString).
dir ensureCreateDirectory.
rows := OrderedCollection new.
[(dir / 'a.txt') contents: 'alpha'.
 f := BinaryFile open: dir / 'a.txt' options: #(#read #nonBlocking).
 st := f stat.
 rows add: (st at: 1).                                                    "a regular file"
 rows add: ((st at: 2) not and: [(st at: 3) = 5 and: [(st at: 7) = 1]]).
 rows add: ((st at: 4) = ((dir / 'a.txt') stat at: 4) and: [(st at: 5) and: [(st at: 6) not]]).  "opened for reading only"
 rows add: (linuxOrMac ifTrue: [f realPath = (dir / 'a.txt') realPath]
                       ifFalse: [f realPath isNil or: [f realPath = (dir / 'a.txt') realPath]]).
 rows add: (f isSameFileAs: dir / 'a.txt').
 rows add: (f isSameFileAs: (dir / 'a.txt') pathString).               "a String path"
 (dir / 'a.txt') renameTo: 'b.txt'.                                        "the path moves; the descriptor does not"
 rows add: (linuxOrMac ifTrue: [f realPath = (dir / 'b.txt') realPath]
                       ifFalse: [f realPath isNil or: [f realPath = (dir / 'b.txt') realPath]]).
 rows add: (f isSameFileAs: dir / 'b.txt').
 (dir / 'a.txt') contents: 'other'.                                       "another file now has the old name"
 rows add: (f isSameFileAs: dir / 'a.txt') not.
 rows add: (f isSameFileAs: dir / 'missing') not.
 rows add: (f readAt: 0 size: f size) utf8Decoded = 'alpha'.
 f close.
 posix
   ifTrue: [
     OSProcess run: 'mkfifo' arguments: { (dir / 'p') pathString }.
     "Hang guard: if the open waits for a writer (a regression), a timer opens
      the writer end after 5 s to release it, and the row reports false."
     guard := (Future after: 5000) thenDo: [:x |
       opened ifFalse: [waited := true. writer := BinaryFile open: dir / 'p' options: #(#write #nonBlocking)]].
     r := BinaryFile open: dir / 'p' options: #(#read #nonBlocking).     "answers at once: no writer needed"
     opened := true.
     writer notNil ifTrue: [writer close].
     rows add: ((r stat at: 1) not and: [waited not]).                   "at once, and not a regular file"
     rows add: (r stat at: 2) not.
     r close.
     r := BinaryFile open: dir options: #(#read #nonBlocking).           "POSIX: a directory opens"
     rows add: ((r stat at: 2) and: [(r stat at: 1) not]).
     r close]
   ifFalse: [rows add: true; add: true; add: true].
 r := BinaryFile open: dir / 'b.txt' options: #(#read).
 rows add: (r isSameFileAs: dir / 'missing') not.
 r close]
  ensure: [dir deleteAll].
(rows collect: [:each | each printString]) inject: '' into: [:acc :each |
  acc isEmpty ifTrue: [each] ifFalse: [acc , ' ' , each]].
