#!/usr/bin/env python3
"""Validate emitted terrain shader contracts and compile/link real GLES programs.
Usage: python tools/r126-runtime/test_aether_contract.py CONVERTER CONVERTED_BUNDLE [...]
Requires uncompressed converter output and a Mesa EGL GLES context. No Unity GPU batching claim.
"""
from pathlib import Path
import sys,struct,subprocess,re,tempfile
conv=Path(sys.argv[1]).resolve()
bundles=[Path(x).resolve() for x in sys.argv[2:]]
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

helper=(Path(__file__).resolve().parents[1]/'depth-contract/test_gles_probe.py').read_text()
exec(helper[:helper.index('gen_tex=')])
for bundle in bundles:
    scan=subprocess.check_output([str(conv),'--scan',str(bundle)],text=True)
    assert any(line.startswith('ordinaryInstanceCandidate=') and line.endswith('/SimpleTerrainFog') for line in scan.splitlines()), bundle
    with tempfile.NamedTemporaryFile() as tmp:
        tmp.write(cab(bundle));tmp.flush()
        report=subprocess.check_output([str(conv),'--inspect',tmp.name],text=True)
    in_terrain=False;count=0
    for line in report.splitlines():
        if line.startswith('shader='):
            in_terrain=line.split(' platforms=')[0].endswith('/SimpleTerrainFog')
        if not in_terrain or not line.startswith('entry ') or 'vivify:r126-native-instance-contract' not in line:continue
        code=line.split(' code=',1)[1].replace('\\n','\n')
        assert 'vivify:incomplete-instancing-coverage' not in code
        assert '#define UNITY_RUNTIME_INSTANCING_ARRAY_SIZE 2' in code
        assert 'gl_InstanceID' in code
        v,f=code.split('#ifdef FRAGMENT\n',1)
        v=v.split('#ifdef VERTEX\n',1)[1].rsplit('#endif',1)[0];f=f.rsplit('#endif',1)[0]
        pr=create_program();vs=shader(0x8B31,v);fs=shader(0x8B30,f)
        attach(pr,vs);attach(pr,fs);link(pr);ok=I();program_iv(pr,0x8B82,C.byref(ok));buf=C.create_string_buffer(8192);program_log(pr,len(buf),None,buf);assert ok.value,(bundle,buf.value)
        gl('glDeleteProgram',None,U)(pr);gl('glDeleteShader',None,U)(vs);gl('glDeleteShader',None,U)(fs);count+=1
    assert count>0,bundle
    print(f'{bundle.name}: {count} terrain program entries linked; scanner admitted terrain')
