"EXPECT: #(nil false 1 2 1 false 'done' false nil)"
"§8.8: value answers the innermost binding or the default; value:during: answers the block's value; bindings nest and end with the block"
| plain flag inner shadowed restored outside answer |
plain := ScopedValue new.
flag := ScopedValue default: false.
plain value: 1 during: [
    inner := plain value.
    plain value: 2 during: [ shadowed := plain value ].
    restored := plain value ].
answer := flag value: true during: [ #done ].
{ plain value. flag value. inner. shadowed. restored. flag default. answer. flag value. plain default }
