#!/usr/bin/env python3
"""Inspect emitted UnityFS eye donors, compare plain variants and link actual GLES programs.
Usage: test_donors.py CONVERTER SWEET_DIR TEMPT_DIR (r114-{2019,2021}-{left,right}.vivify).
The UnityFS converter's uncompressed output is required. Mesa syntax shims are host-only.
"""
from pathlib import Path
import sys,struct,subprocess,re,tempfile
conv=Path(sys.argv[1]); dirs=[Path(x) for x in sys.argv[2:]]

def cab(path):
    b=path.read_bytes();p=0
    def cstr():
        nonlocal p
        q=b.index(0,p);s=b[p:q];p=q+1;return s
    assert cstr()==b'UnityFS';version,=struct.unpack_from('>I',b,p);p+=4;cstr();cstr()
    size,c,u,flags=struct.unpack_from('>QIII',b,p);p+=20
    if version>=7:p=(p+15)&~15
    assert size==len(b) and c==u and not (flags&63) and not(flags&128)
    info=b[p:p+c];p+=c
    if flags&512:p=(p+15)&~15
    n,=struct.unpack_from('>I',info,16);q=20;data=[]
    for i in range(n):
        unpacked,packed,f=struct.unpack_from('>IIH',info,q);q+=10
        assert unpacked==packed and not(f&63);data.append(b[p:p+packed]);p+=packed
    data=b''.join(data);n,=struct.unpack_from('>I',info,q);q+=4
    for i in range(n):
        offset,length,flag=struct.unpack_from('>QQI',info,q);q+=20;end=info.index(0,q);name=info[q:end];q=end+1
        if name.startswith(b'CAB-') and not name.endswith(b'.resS'):return data[offset:offset+length]
    raise AssertionError('CAB missing')

def extract(path):
    with tempfile.NamedTemporaryFile() as f:
        f.write(cab(path));f.flush();p=subprocess.run([str(conv),'--inspect',f.name],stdout=subprocess.PIPE,check=True,text=True)
    out={};name=None
    for line in p.stdout.splitlines():
        if line.startswith('shader='):
            name=re.sub(r'^__VivifyEye[01]__/', '', line[7:].split(' platforms=')[0])
            if name not in {'Wireframe (Geometry Shader)','VR/SpatialMapping/Wireframe','Custom/SpatialMapping/Wireframe'}:name=None
        if not name:continue
        v=out.setdefault(name,{'refs':[],'programs':{}})
        if line.startswith('ref '):
            fields=dict(re.findall(r'(\w+)=([^ ]*)',line));v['refs'].append(fields)
        if line.startswith('entry '):
            meta,code=line.split(' code=',1);fields=dict(re.findall(r'(\w+)=([^ ]*)',meta))
            if fields['type']=='2' and '#ifdef GEOMETRY' in code:
                v['programs'][int(fields['blob'])]=(fields['trailing'],code.replace('\\n','\n'))
    return out

if __name__=='__main__':
    helper=(Path(__file__).resolve().parents[1]/'depth-contract/test_gles_probe.py').read_text()
    exec(helper[:helper.index('gen_tex=')])
    linked=set();total=0
    for d,count in zip(dirs,(3,1),strict=True):
        for fmt in (2019,2021):
            left=extract(d/f'r114-{fmt}-left.vivify');right=extract(d/f'r114-{fmt}-right.vivify')
            assert left==right and len(left)==count,(d,fmt,left.keys(),right.keys())
            for name,v in left.items():
                refs=[r for r in v['refs'] if r['type']=='2']
                assert {r['stage'] for r in refs}=={'0','1','2'},(d,fmt,name)
                for r in refs:assert int(r['blob']) in v['programs']
                for tail,code in v['programs'].values():
                    assert 'hlslcc_mtx4x4unity_MatrixVP[4]' in code and 'StereoMatrixVP' not in code and 'gl_Layer' not in code
                    assert 'EmitVertex()' in code
                    total+=2
                    if code in linked:continue
                    stages=dict(re.findall(r'#ifdef (VERTEX|FRAGMENT|GEOMETRY)\n(.*?)\n#endif',code,re.S))
                    assert len(stages)==3
                    pr=create_program()
                    for n,t in [('VERTEX',0x8B31),('FRAGMENT',0x8B30),('GEOMETRY',0x8DD9)]:attach(pr,shader(t,stages[n]))
                    link(pr);ok=I();program_iv(pr,0x8B82,C.byref(ok));buf=C.create_string_buffer(8192);program_log(pr,len(buf),None,buf);assert ok.value,(name,buf.value)
                    linked.add(code)
                    gl('glDeleteProgram',None,U)(pr)
            print(d.name,fmt,len(left),'wireframe shaders, matching mono records for both eyes')
    print(total,'serialized GLES entries;',len(linked),'unique linked VS/GS/FS programs')
