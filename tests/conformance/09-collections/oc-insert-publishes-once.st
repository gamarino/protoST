"EXPECT: 0 2600"
"add:beforeIndex: and removeAt: publish ONE version each (#39). One actor
 inserts at the front of a 2000-element OrderedCollection while another
 watches its size: the size never goes down. When add:beforeIndex: shifted
 the tail through removeLast / addLast:, every insertion published about
 2 * size intermediate versions and a reader saw the collection shrink to
 one element in the middle of an insertion."
oc := OrderedCollection new.
1 to: 2000 do: [:k | oc add: k].
Object subclass: #Inserter.
Inserter >> insertInto: c
  1 to: 300 do: [:k | c add: 0 beforeIndex: 2. c add: 1 beforeIndex: 1000].
  ^ self.
Object subclass: #Watcher.
Watcher >> watch: c
  | last bad s |
  last := c size. bad := 0.
  1 to: 30000 do: [:k | s := c size. s < last ifTrue: [bad := bad + 1]. last := s].
  ^ bad.
w := Watcher new asActor.
i := Inserter new asActor.
fw := w watch: oc.
fi := i insertInto: oc.
fi wait.
(fw wait) printString , ' ' , oc size printString.
