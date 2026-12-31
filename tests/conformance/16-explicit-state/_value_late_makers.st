"-- used by value-late-module-refusal.st: class-side and instance-side
 methods that reach the generic allocators and the generic shallowCopy
 through super sends, installed after the value class was declared."
Pt class >> lateMake
  ^ super basicNew
Base class >> lateBaseMake
  ^ super basicNew
Base class >> lateBaseChild
  ^ super newChild
Base >> lateCopy
  ^ super shallowCopy
