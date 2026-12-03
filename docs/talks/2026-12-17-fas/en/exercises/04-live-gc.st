"Exercise 4 — Watching the collector while it works.

 Run it like this, to see one line per GC cycle on stderr:
   PROTOCORE_HEAP_TRACE=1 protost 04-live-gc.st 2> trace.txt
 and then:
   grep -c 'protoCore heap' trace.txt          (how many cycles)
   grep -o 'stw=[0-9.]*ms' trace.txt | sort -t '=' -k2 -n | tail -3   (the longest pauses)
 In each line: L = live cells at the end of the cycle (64 bytes each),
 S = soft limit, H = budget, C = duration of the concurrent cycle,
 stw = the stop-the-world pause.

 Before running it, write down:
   a) how many live cells do you expect at the end? (2 000 retained Arrays of 8)
   b) does the pause grow with the heap size or with something else?
 Then repeat with 4 actors allocating in parallel (second half)
 and compare C and stw."

Object subclass: #Allocator

Allocator >> allocate: n retainEvery: every
  | kept |
  kept := OrderedCollection new.
  1 to: n do: [:i | | tmp |
    tmp := Array new: 8.
    (i \\ every) = 0 ifTrue: [ kept add: tmp ] ].
  ^ kept size

| t fs |
t := Time millisecondsToRun: [
  (Allocator new allocate: 500000 retainEvery: 250) printNl ].
('~ one thread: ', t printString, ' ms') displayNl.

t := Time millisecondsToRun: [
  fs := (1 to: 4) collect: [:i | Allocator new asActor allocate: 500000 retainEvery: 250 ].
  ((Future whenAll: fs) wait inject: 0 into: [:a :b | a + b ]) printNl ].
('~ four actors: ', t printString, ' ms') displayNl.
