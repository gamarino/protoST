"EXPECT: 0 20000"
"Dictionary>>at:put: publishes the new map and the new size in ONE version
 (#40). One actor adds the keys 1..20000 in order while another probes: it
 reads the size s, asks the map whether it already holds key s + 1, and then
 reads the size again. The dictionary only grows, so if the map holds s + 1
 the size read afterwards is at least s + 1. When __data__ and __size__ were
 two separate setAttribute calls, a reader between them found key s + 1 with
 the size still s."
d := Dictionary new.
Object subclass: #Filler.
Filler >> fill: aDictionary
  1 to: 20000 do: [:k | aDictionary at: k put: k].
  ^ self.
Object subclass: #Prober.
Prober >> probe: aDictionary
  | bad s has n |
  bad := 0. n := 0.
  "The cap keeps a single worker from spinning here forever."
  [aDictionary size < 20000 and: [n < 2000000]] whileTrue: [
    n := n + 1.
    s := aDictionary size.
    has := aDictionary includesKey: s + 1.
    (has and: [aDictionary size <= s]) ifTrue: [bad := bad + 1]].
  ^ bad.
p := Prober new asActor.
f := Filler new asActor.
fp := p probe: d.
ff := f fill: d.
ff wait.
(fp wait) printString , ' ' , d size printString.
