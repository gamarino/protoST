"EXPECT: #('(1 to: 10 by: 4)' true 'refused' 'refused' 'refused' 'MessageNotUnderstood' 'the step of an Interval must not be zero' 'the step of an Interval must not be zero' 'the step of an Interval must not be zero' 3 'tag')"
"0.20.1 (Task 3 review I1): the private class-side primitive
 __immutableIntervalFrom:to:by:, which builds the kernel's NumericInterval by
 one write, refuses every receiver but that class: Interval, a program's
 subclass of Interval and a program's subclass of NumericInterval (whose
 instances stay mutable) are refused with an Error naming the class, and an
 unrelated class does not understand it. A zero step (SmallInteger or Float)
 is refused with the error from:to:by: and to:by: signal for it. A
 NumericInterval subclass built with from:to:by: is still mutable."
Interval subclass: #MyIv instanceVariableNames: ''.
NumericInterval subclass: #Mine instanceVariableNames: 'tag'.
Object subclass: #Unrelated instanceVariableNames: ''.
| refused text m |
refused := [:cls | [cls __immutableIntervalFrom: 1 to: 10 by: 4. 'answered']
  on: Error do: [:e |
    (e messageText = ('__immutableIntervalFrom:to:by: builds only the kernel''s NumericInterval, not ' , cls name , '; send from:to:by:'))
      ifTrue: ['refused'] ifFalse: [e messageText]]].
text := [:block | [block value. 'answered'] on: Error do: [:e | e messageText]].
m := Mine from: 1 to: 10 by: 4.
m instVarNamed: 'tag' put: 'tag'.
{ (NumericInterval __immutableIntervalFrom: 1 to: 10 by: 4) printString.
  (NumericInterval __immutableIntervalFrom: 1 to: 10 by: 4) class == NumericInterval.
  refused value: Interval.
  refused value: MyIv.
  refused value: Mine.
  [Unrelated __immutableIntervalFrom: 1 to: 10 by: 4. 'answered'] on: MessageNotUnderstood do: [:e | e class name].
  text value: [NumericInterval __immutableIntervalFrom: 1 to: 10 by: 0].
  text value: [NumericInterval __immutableIntervalFrom: 0.0 to: 1.0 by: 0.0].
  text value: [1 to: 10 by: 0].
  m size.
  m instVarNamed: 'tag' }
