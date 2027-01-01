import sys, importlib.util, re
from pathlib import Path
# Usage: python test_donors.py /path/to/host-converter /path/to/converted-donors
root=Path(__file__).resolve().parents[2]; source=Path(sys.argv[2]).resolve()
sys.argv=['', str(Path(sys.argv[1]).resolve())]
spec=importlib.util.spec_from_file_location('wire',root/'tools/wireframe-mono/test_donors.py'); wire=importlib.util.module_from_spec(spec);spec.loader.exec_module(wire)
left=wire.extract(source/'left.vivify');right=wire.extract(source/'right.vivify');full=wire.extract(source/'full-left.vivify')
assert left==right==full and len(left)==3
helper=(root/'tools/depth-contract/test_gles_probe.py').read_text();exec(helper[:helper.index('gen_tex=')])
for name,v in left.items():
 refs=[r for r in v['refs'] if r['type']=='2'];assert {r['stage'] for r in refs}=={'0','1','2'}
 assert v['programs']
 for tail,code in v['programs'].values():
  assert 'EmitVertex()' in code and 'StereoMatrixVP' not in code and 'gl_Layer' not in code
  stages=dict(re.findall(r'#ifdef (VERTEX|FRAGMENT|GEOMETRY)\n(.*?)\n#endif',code,re.S));assert len(stages)==3
  pr=create_program()
  for n,t in [('VERTEX',0x8B31),('FRAGMENT',0x8B30),('GEOMETRY',0x8DD9)]:attach(pr,shader(t,stages[n]))
  link(pr);ok=I();program_iv(pr,0x8B82,C.byref(ok));buf=C.create_string_buffer(8192);program_log(pr,len(buf),None,buf);assert ok.value,(name,buf.value)
  gl('glDeleteProgram',None,U)(pr)
 print('PASS',name,'actual Windows geometry program identical to full conversion, linked on host')
for name in ['left','right','mono','full-left']:(source/f'{name}.cab').write_bytes(wire.cab(source/f'{name}.vivify'))
