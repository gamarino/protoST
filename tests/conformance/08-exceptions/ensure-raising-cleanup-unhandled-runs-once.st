"EXPECT-ERROR: cleanup-ran-1"
"§8.5: an ensure: cleanup that raises an unhandled Error after the receiver
 block exits normally runs once; the error aborts the program. The cleanup
 appends to the error text so that a second run would show as
 cleanup-ran-2."
Object subclass: #Probe.
Probe class >> runs ^ (Smalltalk at: #ProbeRuns ifAbsent: [0]).
Smalltalk at: #ProbeRuns put: 0.
[1] ensure: [
  Smalltalk at: #ProbeRuns put: Probe runs + 1.
  Error signal: 'cleanup-ran-' , Probe runs printString].
