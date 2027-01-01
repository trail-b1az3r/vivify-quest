#!/usr/bin/env python3
"""Host audit of already-produced R131 native geometry donor profiles and Flux.
Usage: python tools/r131-runtime/test_real_bundles.py CONV ASSET_ROOT
ASSET_ROOT/{sweet,tempt}/donor-{0,1,-1}.vivify and flux/native-{repacked,scene-repaired}.vivify
The headset's Unity driver selection and visual output are NOT tested here.
"""
from pathlib import Path
import sys,struct,subprocess,re,tempfile
conv=Path(sys.argv[1]).resolve(); assets=Path(sys.argv[2]).resolve();root=Path(__file__).resolve().parents[2]
helper=(root/'tools/wireframe-mono/test_donors.py').read_text();exec(helper[helper.index('def cab('):helper.index('\ndef extract(')])
gles=(root/'tools/depth-contract/test_gles_probe.py').read_text();exec(gles[:gles.index('gen_tex=')])
def entries(path, wanted):
    out={}; name=None
    with tempfile.NamedTemporaryFile() as f:
        f.write(cab(path));f.flush()
        p=subprocess.Popen([str(conv),'--inspect',f.name],stdout=subprocess.PIPE,text=True)
        for line in p.stdout:
            if line.startswith('shader='):
                name=line[7:].split(' platforms=')[0];name=name if wanted(name) else None
                if name:out.setdefault(name,[]).append(line)
            elif name:out[name].append(line)
        assert p.wait()==0
    return out
count=0; linked=set()
for folder,expected in [('sweet',3),('tempt',1)]:
    for eye in [0,1,-1]:
        prefix='__VivifyMono__/' if eye==-1 else f'__VivifyEye{eye}__/'
        e=entries(assets/folder/f'donor-{eye}.vivify',lambda n:n.startswith(prefix))
        assert len(e)==expected,(folder,eye,e.keys())
        for n,lines in e.items():
            programs=0
            for line in lines:
                if not line.startswith('entry ') or ' type=2 ' not in line or '#ifdef GEOMETRY' not in line:continue
                code=line.split(' code=',1)[1].rstrip('\n').replace('\\n','\n')
                programs+=1;count+=1
                if code in linked:continue
                stages=dict(re.findall(r'#ifdef (VERTEX|FRAGMENT|GEOMETRY)\n(.*?)\n#endif',code,re.S));assert len(stages)==3,(n,eye)
                pr=create_program();ids=[]
                for name,t in [('VERTEX',0x8B31),('FRAGMENT',0x8B30),('GEOMETRY',0x8DD9)]:
                    sh=shader(t,stages[name]);ids.append(sh);attach(pr,sh)
                link(pr);ok=I();program_iv(pr,0x8B82,C.byref(ok));buf=C.create_string_buffer(8192);program_log(pr,len(buf),None,buf);assert ok.value,(n,eye,buf.value)
                linked.add(code);gl('glDeleteProgram',None,U)(pr)
                for sh in ids:gl('glDeleteShader',None,U)(sh)
            assert programs>0,(n,eye)
        print(folder,eye,len(e),'selected geometry shaders, all host programs linked')
print(count,'serialized geometry programs;',len(linked),'unique GLES programs linked')
note=lambda n:n in {'Vilar/GeometryDissolve','Vilar/GeometryDissolveOutline'}
a=entries(assets/'flux/native-repacked.vivify',note);b=entries(assets/'flux/native-scene-repaired.vivify',note)
assert len(a)==2 and a==b
print('Flux: both original note shader program records identical before/after scenery-only repair')
