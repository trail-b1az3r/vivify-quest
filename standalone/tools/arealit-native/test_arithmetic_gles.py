#!/usr/bin/env python3
"""Compile/link actual optimized combined GLSL. Host logical-eye shim only."""
from pathlib import Path
import sys,ctypes as C,hashlib
p=(Path(__file__).resolve().parents[1]/'depth-contract/test_gles_probe.py').read_text();exec(p[:p.index('gen_tex=')])
seen=set(); passed=0; failed=[]; baseline=Path(sys.argv[1]); files=sys.argv[2:]
for file in files:
 code=Path(file).read_text()
 if '#ifdef VERTEX\n' not in code or '#ifdef FRAGMENT\n' not in code:continue
 h=hashlib.sha256(code.encode()).digest()
 if h in seen:continue
 seen.add(h)
 def compile_link(code):
  v,f=code.split('#ifdef FRAGMENT\n',1);v=v.split('#ifdef VERTEX\n',1)[1].rsplit('#endif',1)[0];f=f.rsplit('#endif',1)[0]
  def shim(s):
   s=s.replace('#extension GL_OVR_multiview2 : require\n','').replace('layout(num_views = 2) in;\n','').replace('gl_ViewID_OVR','vivifyHostEye')
   if 'vivifyHostEye' in s:s=s.replace('precision highp int;','precision highp int;\nuniform int vivifyHostEye;',1)
   return s
  pr=create_program();attach(pr,shader(0x8B31,shim(v)));attach(pr,shader(0x8B30,shim(f)));link(pr)
  ok=I();program_iv(pr,0x8B82,C.byref(ok));buf=C.create_string_buffer(8192);program_log(pr,len(buf),None,buf);assert ok.value,(file,buf.value);gl('glDeleteProgram',None,U)(pr)
 try:
  compile_link(code);passed+=1
 except AssertionError as error:
  try:compile_link((baseline/Path(file).name).read_text())
  except AssertionError:failed.append(Path(file).name)
  else:raise AssertionError((file,"new compile/link failure",error))
assert seen
print(passed,"distinct optimized programs linked;",len(failed),"baseline also fails host shim:",failed)
