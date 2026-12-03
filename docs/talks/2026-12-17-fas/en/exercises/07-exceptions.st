"Exercise 7 — Exceptions: finding the handler without unwinding.

 signal walks a thread-local handler stack and runs the handler ON TOP of the
 frames that signalled; only return:, retry or falling off the end of the
 handler unwind (with C++ exceptions as the transport).
 Before running it, write down the exact order of the printed lines."

Error subclass: #InsufficientFunds

| log attempts r |
log := OrderedCollection new.

"resume: the protected block continues at the point of the signal."
r := [ log add: 'before'. log add: (Warning signal: 'w'). log add: 'after'. #end ]
  on: Warning do: [:e | log add: 'handler'. e resume: 'resumed' ].
log add: r.

"retry: runs the whole protected block again."
attempts := 0.
r := [ attempts := attempts + 1.
       attempts < 3 ifTrue: [ InsufficientFunds signal: 'missing' ].
       attempts ]
  on: InsufficientFunds do: [:e | log add: 'retry ', attempts printString. e retry ].
log add: r.

"ensure: and ifCurtailed: while unwinding towards the handler."
r := [ [ [ 1 / 0 ] ifCurtailed: [ log add: 'curtailed' ] ]
         ensure: [ log add: 'ensure' ] ]
  on: ZeroDivide do: [:e | log add: 'handler ZeroDivide'. -1 ].
log add: r.

"ZeroDivide is resumable."
log add: ([ (1 / 0) + 1 ] on: ZeroDivide do: [:e | e resume: 41 ]).

"outer: the outer handler runs on top of the inner one; if it resumes, outer
 returns that value INSIDE the inner handler, which continues. Up to 0.9.x
 protoST treated it as pass (D7, closed in 0.10.0). What does it print?"
r := [[ Warning signal: 'w'. 'body' ]
        on: Warning do: [:e |
          log add: 'outer returned ', e outer printString.
          'inner continued' ]]
      on: Warning do: [:e | e resume: 5 ].
log add: r.

log do: [:each | Transcript showCr: each printString ].
