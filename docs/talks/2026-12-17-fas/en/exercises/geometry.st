"Module for exercise 9. A .st file is a module: importing it runs its
 top-level forms once and exports its classes, except those that start
 with _."

Transcript showCr: '   (loading geometry.st)'.

Object subclass: #_Helper

_Helper class >> square: x
  ^ x * x

Object subclass: #Circle
  instanceVariableNames: 'radius'

Circle class >> radius: r
  ^ self new setRadius: r

Circle >> setRadius: r
  radius := r

Circle >> area
  ^ (_Helper square: radius) * 355 / 113
