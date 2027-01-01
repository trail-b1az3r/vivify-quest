#!/usr/bin/env python3
"""Compile/link actual converted terrain programs on Mesa, not Unity draw submissions.
Input: conv --inspect on the converted Aether CAB."""
from pathlib import Path
import sys,re
p=(Path(__file__).resolve().parents[1]/'depth-contract/test_gles_probe.py').read_text()
exec(p[:p.index('gen_tex=')])
s=Path(sys.argv[1]).read_text();i=s.index('shader=Swifter/SimpleTerrainFog ');end=s.find('\nshader=',i+1);s=s[i:end if end>=0 else None]
count=0
for line in s.splitlines():
 if not line.startswith('entry ') or 'vivify:r123-explicit-instance-bindings' not in line:continue
 code=line.split('code=',1)[1].replace('\\n','\n');v,f=code.split('#ifdef FRAGMENT\n',1);v=v.split('#ifdef VERTEX\n',1)[1].rsplit('#endif',1)[0];f=f.rsplit('#endif',1)[0]
 pr=create_program();vs=shader(0x8B31,v);fs=shader(0x8B30,f);attach(pr,vs);attach(pr,fs);link(pr);ok=I();program_iv(pr,0x8B82,C.byref(ok));buf=C.create_string_buffer(8192);program_log(pr,len(buf),None,buf);assert ok.value,buf.value
 gl('glDeleteProgram',None,U)(pr);gl('glDeleteShader',None,U)(vs);gl('glDeleteShader',None,U)(fs);count+=1
assert count>0
print(f'{count} real Aether terrain program entries compiled and linked on host GLES')
