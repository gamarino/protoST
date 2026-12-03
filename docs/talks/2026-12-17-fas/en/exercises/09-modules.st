"Exercise 9 — Modules without an image.

 Run it from this folder (Import looks in the current directory, then in
 $STPATH, in the active venv and in the standard library).
 Before running it, write down:
   a) how many times does '(loading geometry.st)' appear?
   b) do the two Imports return the same object?
   c) is the private class _Helper visible from outside?
   d) what class is the area of a circle of radius 2?"

| g g2 c json |
g := Import from: 'geometry'.
g2 := Import from: 'geometry'.
Transcript showCr: 'same module: ', (g == g2) printString.
c := g Circle radius: 2.
Transcript showCr: 'area: ', c area printString, ' (', c area class name, ')'.
Transcript showCr: 'private: ', ([ g _Helper. 'visible' ] on: Error do: [:e | 'not visible' ]).

"The standard library is imported the same way."
json := Import from: 'json'.
Transcript showCr: (json JSON stringify: (Dictionary new at: 'area' put: c area asFloat; yourself)).
