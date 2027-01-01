#!/usr/bin/env python3
"""Validate emitted standard procedural particle shader contracts and compile/link real GLES programs.
Usage: python tools/r128-runtime/test_particle_contract.py CONVERTER CONVERTED_BUNDLE [...]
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
# Use an actual compiled mono terrain vertex shader, not a stand-in. Capture
# gl_Position with transform feedback to verify particle stride and base ID.
def test_transforms(v,f):
    pr=create_program();vs=shader(0x8B31,v);fs=shader(0x8B30,f)
    attach(pr,vs);attach(pr,fs)
    vary=(B*1)(b'gl_Position');gl('glTransformFeedbackVaryings',None,U,I,P,U)(pr,1,vary,0x8C8C)
    link(pr);ok=I();program_iv(pr,0x8B82,C.byref(ok));buf=C.create_string_buffer(8192);program_log(pr,len(buf),None,buf);assert ok.value,buf.value
    use(pr)
    def loc(n):return get_uniform(pr,n.encode())
    base=loc('unity_BaseInstanceID');assert base>=0
    m=loc('hlslcc_mtx4x4unity_MatrixVP[0]');assert m>=0
    ident=(F*16)(1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1)
    gl('glUniform4fv',None,I,I,P)(m,4,ident)
    uniform1f(loc('_FogFar'),100.)
    vao=U();gl('glGenVertexArrays',None,I,P)(1,C.byref(vao));gl('glBindVertexArray',None,U)(vao)
    for attr,val in [('in_POSITION0',(.25,.125,.5,1.)),('in_NORMAL0',(0.,1.,0.,0.))]:
        a=get_attrib(pr,attr.encode())
        if a>=0:gl('glVertexAttrib4f',None,U,F,F,F,F)(a,*val)
    translations=[(-.5,0.,0.),(.25,.5,0.),(0.,-.25,.25),(.5,.25,-.25)]
    data=b''.join(struct.pack('<12fIf',1,0,0,0,1,0,0,0,1,*t,0xffffffff,0.) for t in translations)
    assert len(data)==56*4
    raw=C.create_string_buffer(data);buffers=(U*2)();gl('glGenBuffers',None,I,P)(2,buffers)
    bindbuffer=gl('glBindBuffer',None,U,U);bufferdata=gl('glBufferData',None,U,C.c_ssize_t,P,U);bindbase=gl('glBindBufferBase',None,U,U,U)
    bindbuffer(0x90D2,buffers[0]);bufferdata(0x90D2,len(data),raw,0x88E4);bindbase(0x90D2,0,buffers[0])
    bindbuffer(0x8C8E,buffers[1]);bufferdata(0x8C8E,3*16,None,0x88E1);bindbase(0x8C8E,0,buffers[1])
    gl('glEnable',None,U)(0x8C89)
    for baseid in (0,1):
        uniform1i(base,baseid);gl('glBeginTransformFeedback',None,U)(0);gl('glDrawArraysInstanced',None,U,I,I,I)(0,0,1,3);gl('glEndTransformFeedback',None)()
        p=gl('glMapBufferRange',P,U,C.c_ssize_t,C.c_ssize_t,U)(0x8C8E,0,48,1);assert p
        values=struct.unpack('<12f',C.string_at(p,48));assert gl('glUnmapBuffer',U,U)(0x8C8E)
        expected=[x for t in translations[baseid:baseid+3] for x in (.25+t[0],.125+t[1],.5+t[2],1.)]
        assert all(abs(a-b)<1e-5 for a,b in zip(values,expected)),(baseid,values,expected)
    gl('glDisable',None,U)(0x8C89);assert gl('glGetError',U)()==0
    gl('glDeleteBuffers',None,I,P)(2,buffers);gl('glDeleteVertexArrays',None,I,P)(1,C.byref(vao));gl('glDeleteProgram',None,U)(pr);gl('glDeleteShader',None,U)(vs);gl('glDeleteShader',None,U)(fs)
    print('Actual mono terrain shader: six GPU-transformed positions match, including nonzero base instance ID')

for bundle in bundles:
    scan=subprocess.check_output([str(conv),'--scan',str(bundle)],text=True)
    names={line.split('=',1)[1] for line in scan.splitlines() if line.startswith('particleInstanceCandidate=')}
    assert any(n.endswith('/SimpleTerrainFog') for n in names),bundle
    with tempfile.NamedTemporaryFile() as tmp:
        tmp.write(cab(bundle));tmp.flush()
        report=subprocess.check_output([str(conv),'--inspect',tmp.name],text=True)
    name=None;count=0;compiled=set();testedTransforms=False
    for line in report.splitlines():
        if line.startswith('shader='):name=line.split(' platforms=')[0][7:]
        if name not in names or not line.startswith('entry ') or 'vivify:r128-standard-particle-contract' not in line:continue
        code=line.split(' code=',1)[1].replace('\\n','\n')
        assert 'vivify:incomplete-particle-coverage' not in code
        assert 'uint value[14]' in code and 'readonly buffer unity_ParticleInstanceData {' in code
        assert 'gl_InstanceID' in code and 'unity_ParticleInstanceData_buf[' in code
        if code not in compiled:
            v,f=code.split('#ifdef FRAGMENT\n',1)
            v=v.split('#ifdef VERTEX\n',1)[1].rsplit('#endif',1)[0];f=f.rsplit('#endif',1)[0]
            # Host Mesa may lack OVR_multiview. For a syntax-only check use a
            # fixed view index; unmodified explicit-eye/mono code is tested too.
            if '--mono-shim' in __import__('os').environ.get('VIVIFY_HOST_FLAGS',''):
                v=v.replace('#extension GL_OVR_multiview2 : require','').replace('layout(num_views = 2) in;','').replace('gl_ViewID_OVR','0')
                f=f.replace('#extension GL_OVR_multiview2 : require','').replace('gl_ViewID_OVR','0')
            if not testedTransforms and name.startswith("__VivifyMono__/") and name.endswith("/SimpleTerrainFog") and "hlslcc_mtx4x4unity_MatrixVP[4]" in v and "uniform int unity_BaseInstanceID;" in v:
                test_transforms(v,f);testedTransforms=True
            pr=create_program();vs=shader(0x8B31,v);fs=shader(0x8B30,f)
            attach(pr,vs);attach(pr,fs);link(pr);ok=I();buf=C.create_string_buffer(8192);program_iv(pr,0x8B82,C.byref(ok));program_log(pr,len(buf),None,buf);assert ok.value,(bundle,name,buf.value)
            gl('glDeleteProgram',None,U)(pr);gl('glDeleteShader',None,U)(vs);gl('glDeleteShader',None,U)(fs);compiled.add(code)
        count+=1
    assert count>0,bundle
    if any(n.startswith("__VivifyMono__/") for n in names):assert testedTransforms,bundle
    print(f'{bundle.name}: {len(names)} shader names, {count} procedural entries, {len(compiled)} unique GLES links')
