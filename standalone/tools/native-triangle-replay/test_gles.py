#!/usr/bin/env python3
"""Compile/link actual rewritten linked GLES stages on Mesa. Not a Quest test."""
from pathlib import Path
import sys
p=(Path(__file__).resolve().parents[1]/'depth-contract/test_gles_probe.py').read_text()
exec(p[:p.index('gen_tex=')])
shim="--mesa-es310" in sys.argv[1:]
files=[x for x in sys.argv[1:] if x!="--mesa-es310"]
for file in files:
    v,f=Path(file).read_text().split('#ifdef FRAGMENT\n',1)
    v=v.split('#ifdef VERTEX\n',1)[1].rsplit('#endif',1)[0];f=f.rsplit('#endif',1)[0]
    if shim:
        # Original Unity GLES3.0 source uses explicit uniform locations and
        # an implicit ViewID-to-uint assignment accepted by Adreno. Mesa
        # needs these two syntax adaptations, only for this host test.
        v=v.replace("#version 300 es","#version 310 es").replace("= gl_ViewID_OVR;","= uint(gl_ViewID_OVR);");f=f.replace("#version 300 es","#version 310 es")
    pr=create_program();attach(pr,shader(0x8B31,v));attach(pr,shader(0x8B30,f));link(pr)
    ok=I();program_iv(pr,0x8B82,C.byref(ok));buf=C.create_string_buffer(8192);program_log(pr,len(buf),None,buf);assert ok.value,(file,buf.value)
    gl('glDeleteProgram',None,U)(pr)
    print(Path(file).name,'linked')
print(len(files),'linked programs passed')
