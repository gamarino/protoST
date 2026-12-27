"EXPECT: a=1 b=* c=x"
"ENV: PROTOST_CONF_ENV_A=1 PROTOST_CONF_ENV_B=*  PROTOST_CONF_ENV_C=x"   
"Runner self-check (tests/conformance/README.md, Environment): the ENV: line
 sets each variable for this program only. This line ends in trailing
 whitespace after its closing quote, entries are separated by more than one
 space, and one value is a glob character: each value must arrive exactly
 as written, with no quote left over and no file names expanded."
'a=' , (Smalltalk getenv: 'PROTOST_CONF_ENV_A') ,
  ' b=' , (Smalltalk getenv: 'PROTOST_CONF_ENV_B') ,
  ' c=' , (Smalltalk getenv: 'PROTOST_CONF_ENV_C').
