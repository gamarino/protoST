"EXPECT: #(true nil)"
"Addendum §4.5: a key stored with a nil value is present, as in a
 Dictionary."
{ (ValueMap new withAt: #k put: nil) includesKey: #k.
  (ValueMap new withAt: #k put: nil) at: #k }
