"Kernel: Object protocol written in protoST itself.

 Reflection that needs the runtime (class, superclass, respondsTo:,
 perform:withArguments:, shallowCopy, hash, identityHash) is primitive; the
 rest of the everyday protocol is defined here in terms of it."

Object >> yourself
  ^ self.

Object >> value
  ^ self.

"--- class membership -------------------------------------------------------"

"isKindOf: aClass is a primitive (object_prims.cpp): whether the receiver is
 an instance of aClass or of a class that has aClass among its ancestors,
 superclasses and mixins (`uses:`, addBehavior:) alike: a mixin is a parent
 class in protoST (LANGUAGE.md §4.11), the same ancestor set `on: aClass do:`
 selects an exception by."

Object >> isMemberOf: aClass
  ^ self class == aClass.

"Private: whether anObject is an instance of the receiver's value-class root
 (the topmost value class on the receiver's superclass chain) or of a class
 that inherits from it. The kernel's value types compare with it instead of
 isKindOf: against their global: a module may bind the global to a subclass
 (the time module binds Time and Duration, D64), and a comparison that read
 the global would then treat instances made before and after the import as
 different kinds (STATUS S67). The receiver's own class chain does not
 change, so the answer is symmetric between a kernel instance and an
 instance of a value subclass."
Object >> _isSameValueKind: anObject
  | root up |
  root := self class.
  [up := root superclass. up notNil and: [up isValueClass]] whileTrue: [root := up].
  ^ anObject isKindOf: root.

Object >> isString
  ^ false.

Object >> isSymbol
  ^ false.

Object >> isNumber
  ^ false.

Object >> isInteger
  ^ false.

Object >> isFloat
  ^ false.

Object >> isCollection
  ^ false.

Object >> isBlock
  ^ false.

Object >> isCharacter
  ^ false.

Object >> isClass
  ^ self isClassObject.

Object >> asString
  ^ self printString.

"--- sending messages by name ------------------------------------------------"

"perform:, perform:with:, perform:with:with: and perform:with:with:with: are
 primitives (0.10.0), like perform:withArguments:: they no longer build an
 Array of the arguments."

"--- errors -------------------------------------------------------------------"

Object >> error: aString
  ^ Error new signal: aString.

Object >> subclassResponsibility
  ^ self error: 'This method is a subclass responsibility'.

Object >> shouldNotImplement
  ^ self error: 'This message is not appropriate for this object'.

"--- copying ------------------------------------------------------------------"

Object >> copy
  ^ self shallowCopy postCopy.

Object >> postCopy
  ^ self.

"--- testing kinds of objects -------------------------------------------------"

Number >> isNumber
  ^ true.

Integer >> isInteger
  ^ true.

Float >> isFloat
  ^ true.

String >> isString
  ^ true.

Collection >> isCollection
  ^ true.

"--- instance creation ---------------------------------------------------------
 new sends initialize, as in Smalltalk-80 implementations since Pharo/Squeak;
 basicNew is the raw allocator. Object class >> new is the 0.16.1 method and
 checks nothing, so a class without constants pays nothing for the explicit
 state. A class that owns constants gets a generated class-side new
 (ConstantConstructor.cpp, explicit-state spec §6.2) that runs super new and
 then checks that initialize set every constant (M13); basicNew does not."

Object class >> new
  | instance |
  instance := self basicNew.
  instance initialize.
  ^ instance.

"The end of a class-side new that does not reach Object class >> new
 (SortedCollection, WriteStream, Random, UUID): it sends initialize once, as
 Object class >> new does, and answers anInstance. The kernel classes that use
 it define no initialize of their own, so for them the send runs
 Object >> initialize and changes nothing. For a user subclass with
 constants, the generated new runs this new as its super new and then makes
 the end-of-construction check.

 The other kernel and library class-side constructors (sortBlock:, on:,
 seed:, x:y:, ...) build with basicNew and a setter and, as in Pharo, do not
 send initialize, which belongs to new. They end with the primitive
 __checkConstructed:selector:, which answers the instance at once for a
 class without constants and otherwise runs the M13 check naming the
 constructor: a subclass with constants needs its own constructor."
Object class >> __checkedNew: anInstance
  anInstance initialize.
  ^ anInstance.

Object >> initialize
  ^ self.

"--- class-instance variables -----------------------------------------------------
 `Foo class instanceVariableNames: 'default'` declares slots of the class
 object itself; the compiler reads the declaration, and at run time the
 metaclass records the names, so `Foo class instVarNames` lists them, as in
 Pharo."

Behavior >> instanceVariableNames: aString
  self __setInstVarNames: aString.
  ^ self.
